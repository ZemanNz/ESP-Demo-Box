#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// =============================================================================
//  ZERO-COPY ČTEČKA doom1.wad Z FLASH ODDÍLU 'doomwad' (0x550000)
//  Primárně používá esp_partition_mmap() (0 B spotřeby PSRAM, okamžitý start),
//  s automatickým fallbackem do Octal PSRAM (ps_malloc + esp_partition_read).
// =============================================================================

#ifdef __cplusplus
struct DoomWadInfo {
    bool        partFound       = false;
    bool        validIwad       = false;
    bool        mappedZeroCopy  = false;   // true = esp_partition_mmap(), false = PSRAM kopie
    uint32_t    partAddress     = 0;
    uint32_t    partSize        = 0;
    uint32_t    wadFileSize     = 0;       // Skutečná délka doom1.wad z WAD hlavičky
    uint32_t    numLumps        = 0;
    uint32_t    infoTableOfs    = 0;
    char        magic[5]        = "----";
    bool        hasPlaypal      = false;
    bool        hasE1M1         = false;
    bool        hasTitlepic     = false;
    const char* errorMsg        = nullptr;
};

extern "C" {
#endif

// Inicializuje a namapuje doom1.wad z Flash oddílu 'doomwad'. Vrací true při platném IWAD.
bool doom_wad_mount(void);

// Uvolní případné mmap / PSRAM zdroje.
void doom_wad_unmount(void);

// Vrací přímý ukazatel na začátek doom1.wad v paměti (zero-copy mmap nebo PSRAM), nebo NULL.
const uint8_t* doom_wad_data(void);

// Vrací velikost platného doom1.wad v bajtech (0 pokud není načten).
size_t doom_wad_size(void);

// Bezpečné čtení z libovolného offsetu uvnitř doom1.wad (pro w_file backend doomgeneric).
size_t doom_wad_read(uint32_t offset, void* dst, size_t len);

#ifdef __cplusplus
}

// Detailní diagnostika pro C++ UI
const DoomWadInfo& doom_wad_get_info();
#endif
