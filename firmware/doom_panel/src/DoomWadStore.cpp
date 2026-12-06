#include "DoomWadStore.h"
#include "panel_config.h"

#include <Arduino.h>
#include <string.h>
#include <esp_partition.h>
#include <esp_spi_flash.h>
#include <esp_heap_caps.h>

namespace {

#pragma pack(push, 1)
struct WadHeader {
    char     identification[4]; // "IWAD" nebo "PWAD"
    int32_t  numlumps;
    int32_t  infotableofs;
};

struct WadDirectoryEntry {
    int32_t  filepos;
    int32_t  size;
    char     name[8];
};
#pragma pack(pop)

DoomWadInfo                g_info       = {};
const uint8_t*             g_basePtr    = nullptr;
spi_flash_mmap_handle_t    g_mmapHandle = 0;
bool                       g_hasMmap    = false;
uint8_t*                   g_psramBuf   = nullptr;

static bool lumpNameEquals(const char name8[8], const char* target) {
    char norm[9];
    memcpy(norm, name8, 8);
    norm[8] = '\0';
    return strcasecmp(norm, target) == 0;
}

static void inspectWadDirectory(const uint8_t* base, uint32_t numLumps, uint32_t dirOfs) {
    const WadDirectoryEntry* dir = reinterpret_cast<const WadDirectoryEntry*>(base + dirOfs);
    for (uint32_t i = 0; i < numLumps; i++) {
        if (lumpNameEquals(dir[i].name, "PLAYPAL"))  g_info.hasPlaypal  = true;
        if (lumpNameEquals(dir[i].name, "E1M1"))     g_info.hasE1M1     = true;
        if (lumpNameEquals(dir[i].name, "TITLEPIC")) g_info.hasTitlepic = true;
    }
}

} // namespace

extern "C" bool doom_wad_mount(void) {
    doom_wad_unmount();
    g_info = DoomWadInfo{};

    const esp_partition_t* part = esp_partition_find_first(
        ESP_PARTITION_TYPE_DATA,
        static_cast<esp_partition_subtype_t>(DOOM_WAD_PART_SUBTYPE),
        DOOM_WAD_PART_LABEL
    );

    if (!part) {
        g_info.errorMsg = "Oddil doomwad nenalezen";
        Serial.println("[WAD] CHYBA: Oddil 'doomwad' nenalezen v partition tabulce!");
        return false;
    }

    g_info.partFound   = true;
    g_info.partAddress = part->address;
    g_info.partSize    = part->size;

    // 1. Přečíst 12-bajtovou hlavičku WAD souboru
    WadHeader hdr = {};
    esp_err_t err = esp_partition_read(part, 0, &hdr, sizeof(hdr));
    if (err != ESP_OK) {
        g_info.errorMsg = "Chyba cteni Flash";
        Serial.printf("[WAD] CHYBA cteni hlavicky: %s\n", esp_err_to_name(err));
        return false;
    }

    for (int i = 0; i < 4; i++) {
        uint8_t c = static_cast<uint8_t>(hdr.identification[i]);
        g_info.magic[i] = (c >= 32 && c <= 126) ? static_cast<char>(c) : '.';
    }
    g_info.magic[4] = '\0';

    if (memcmp(hdr.identification, "IWAD", 4) != 0) {
        g_info.errorMsg = "Ceka na nahrani doom1.wad";
        Serial.printf("[WAD] Oddil 'doomwad' @ 0x%06X (%u B) zatim neobsahuje IWAD (hlavicka '%s').\n",
                      (unsigned)part->address, (unsigned)part->size, g_info.magic);
        return false;
    }

    if (hdr.numlumps <= 0 || hdr.numlumps > 16384 || hdr.infotableofs < (int32_t)sizeof(WadHeader)) {
        g_info.errorMsg = "Neplatna WAD hlavicka";
        Serial.printf("[WAD] CHYBA: Neplatna hlavicka IWAD (lumps=%d, dirOfs=%d)\n",
                      (int)hdr.numlumps, (int)hdr.infotableofs);
        return false;
    }

    uint64_t calcSize = static_cast<uint64_t>(hdr.infotableofs) +
                        static_cast<uint64_t>(hdr.numlumps) * sizeof(WadDirectoryEntry);
    if (calcSize > part->size) {
        g_info.errorMsg = "WAD vetsi nez oddil";
        Serial.printf("[WAD] CHYBA: WAD velikost (%llu B) presahuje oddil (%u B)!\n",
                      (unsigned long long)calcSize, (unsigned)part->size);
        return false;
    }

    g_info.numLumps     = static_cast<uint32_t>(hdr.numlumps);
    g_info.infoTableOfs = static_cast<uint32_t>(hdr.infotableofs);
    g_info.wadFileSize  = static_cast<uint32_t>(calcSize);

    // 2. Primární cesta: ZERO-COPY přes esp_partition_mmap() (0 B PSRAM!)
    const void* mappedPtr = nullptr;
    err = esp_partition_mmap(part, 0, g_info.wadFileSize, SPI_FLASH_MMAP_DATA, &mappedPtr, &g_mmapHandle);
    if (err == ESP_OK && mappedPtr != nullptr) {
        g_basePtr             = static_cast<const uint8_t*>(mappedPtr);
        g_hasMmap             = true;
        g_info.mappedZeroCopy = true;
        g_info.validIwad      = true;
        inspectWadDirectory(g_basePtr, g_info.numLumps, g_info.infoTableOfs);

        Serial.printf("[WAD] ZERO-COPY MMAP OK! %u B, %u lumps | PLAYPAL=%d E1M1=%d TITLEPIC=%d\n",
                      (unsigned)g_info.wadFileSize,
                      (unsigned)g_info.numLumps,
                      g_info.hasPlaypal ? 1 : 0,
                      g_info.hasE1M1 ? 1 : 0,
                      g_info.hasTitlepic ? 1 : 0);
        return true;
    }

    Serial.printf("[WAD] esp_partition_mmap() vratilo %s -> zkousim PSRAM fallback...\n",
                  esp_err_to_name(err));

    // 3. Bezpečný fallback: zkopírovat WAD do 8 MB Octal PSRAM
    g_psramBuf = static_cast<uint8_t*>(heap_caps_malloc(g_info.wadFileSize, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!g_psramBuf) {
        g_info.errorMsg = "Malo PSRAM pro WAD";
        Serial.println("[WAD] CHYBA: Nepodarilo se alokovat PSRAM pro WAD fallback!");
        return false;
    }

    uint32_t t0 = millis();
    err = esp_partition_read(part, 0, g_psramBuf, g_info.wadFileSize);
    if (err != ESP_OK) {
        heap_caps_free(g_psramBuf);
        g_psramBuf = nullptr;
        g_info.errorMsg = "Chyba kopie WAD do PSRAM";
        return false;
    }

    g_basePtr             = g_psramBuf;
    g_info.mappedZeroCopy = false;
    g_info.validIwad      = true;
    inspectWadDirectory(g_basePtr, g_info.numLumps, g_info.infoTableOfs);

    Serial.printf("[WAD] PSRAM FALLBACK OK za %u ms! %u B, %u lumps | PLAYPAL=%d E1M1=%d TITLEPIC=%d\n",
                  (unsigned)(millis() - t0),
                  (unsigned)g_info.wadFileSize,
                  (unsigned)g_info.numLumps,
                  g_info.hasPlaypal ? 1 : 0,
                  g_info.hasE1M1 ? 1 : 0,
                  g_info.hasTitlepic ? 1 : 0);
    return true;
}

extern "C" void doom_wad_unmount(void) {
    if (g_hasMmap) {
        spi_flash_munmap(g_mmapHandle);
        g_mmapHandle = 0;
        g_hasMmap    = false;
    }
    if (g_psramBuf) {
        heap_caps_free(g_psramBuf);
        g_psramBuf = nullptr;
    }
    g_basePtr = nullptr;
}

extern "C" const uint8_t* doom_wad_data(void) {
    return g_basePtr;
}

extern "C" size_t doom_wad_size(void) {
    return g_info.validIwad ? g_info.wadFileSize : 0;
}

extern "C" size_t doom_wad_read(uint32_t offset, void* dst, size_t len) {
    if (!g_basePtr || !g_info.validIwad || !dst || offset >= g_info.wadFileSize) {
        return 0;
    }
    size_t avail = g_info.wadFileSize - offset;
    if (len > avail) {
        len = avail;
    }
    memcpy(dst, g_basePtr + offset, len);
    return len;
}

const DoomWadInfo& doom_wad_get_info() {
    return g_info;
}
