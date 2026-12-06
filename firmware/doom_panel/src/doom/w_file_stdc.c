// Zero-copy ESP32 Flash mmap / PSRAM WAD backend pro doomgeneric
// Nahrazuje standardní souborové I/O pro doom1.wad uložený v oddílu 'doomwad' (0x550000).

#include <stdio.h>
#include <string.h>

#include "m_misc.h"
#include "w_file.h"
#include "z_zone.h"
#include "DoomWadStore.h"

typedef struct
{
    wad_file_t wad;
    int        is_flash_wad;
} esp_wad_file_t;

extern wad_file_class_t stdc_wad_file;

static wad_file_t *W_StdC_OpenFile(char *path)
{
    if (path == NULL || doom_wad_data() == NULL || doom_wad_size() == 0)
    {
        return NULL;
    }

    // Přijmeme doom1.wad (jakákoli cesta končící na doom1.wad, case-insensitive)
    const char *base = strrchr(path, '/');
    base = base ? (base + 1) : path;
    if (strcasecmp(base, "doom1.wad") != 0)
    {
        return NULL;
    }

    esp_wad_file_t *result = (esp_wad_file_t *)Z_Malloc(sizeof(esp_wad_file_t), PU_STATIC, 0);
    result->wad.file_class = &stdc_wad_file;
    // ZERO-COPY: w_wad.c čte lumpy přímo přes ukazatel do Flash mmap (nebo PSRAM)!
    result->wad.mapped     = (byte *)doom_wad_data();
    result->wad.length     = (unsigned int)doom_wad_size();
    result->is_flash_wad   = 1;

    return &result->wad;
}

static void W_StdC_CloseFile(wad_file_t *wad)
{
    if (wad != NULL)
    {
        Z_Free(wad);
    }
}

static size_t W_StdC_Read(wad_file_t *wad, unsigned int offset,
                          void *buffer, size_t buffer_len)
{
    (void)wad;
    return doom_wad_read(offset, buffer, buffer_len);
}

wad_file_class_t stdc_wad_file =
{
    W_StdC_OpenFile,
    W_StdC_CloseFile,
    W_StdC_Read,
};
