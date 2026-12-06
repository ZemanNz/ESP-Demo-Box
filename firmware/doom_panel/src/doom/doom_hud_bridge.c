// Čistý C můstek mezi doomgeneric (C) a ESP32-S3 hostem (C++):
// 1. Převod 8-bit palety DOOMu na byte-swapped RGB565 LUT (pro zero-overhead SPI DMA)
// 2. Čtení živého herního stavu (HP, Armor, Munice, Menu) pro horní periferie
#include <stdint.h>
#include "doomstat.h"
#include "d_player.h"
#include "d_items.h"
#include "i_video.h"

typedef struct {
    int in_level;
    int in_intermission;
    int menu_active;
    int health;
    int armor;
    int ammo;
    int weapon;
} doom_hud_state_t;

void doom_esp_get_hud_state(doom_hud_state_t *out)
{
    if (!out) return;

    out->menu_active     = menuactive ? 1 : 0;
    out->in_level        = (gamestate == GS_LEVEL && !demoplayback) ? 1 : 0;
    out->in_intermission = (gamestate == GS_INTERMISSION || gamestate == GS_FINALE) ? 1 : 0;

    if (out->in_level && consoleplayer >= 0 && consoleplayer < MAXPLAYERS)
    {
        player_t *p = &players[consoleplayer];
        out->health = p->health;
        out->armor  = p->armorpoints;
        out->weapon = (int)p->readyweapon;

        ammotype_t at = weaponinfo[p->readyweapon].ammo;
        if (at == am_noammo)
        {
            out->ammo = -1; // Pěst / motorová pila
        }
        else
        {
            out->ammo = p->ammo[at];
        }
    }
    else
    {
        out->health = -1;
        out->armor  = 0;
        out->ammo   = -1;
        out->weapon = 0;
    }
}

int doom_esp_sync_palette_swap565(uint16_t *out_lut_256)
{
#ifdef CMAP256
    if (!palette_changed || !out_lut_256)
    {
        return 0;
    }

    for (int i = 0; i < 256; i++)
    {
        uint16_t r = (uint16_t)(colors[i].r & 0xF8);
        uint16_t g = (uint16_t)(colors[i].g & 0xFC);
        uint16_t b = (uint16_t)(colors[i].b >> 3);
        uint16_t rgb565 = (uint16_t)((r << 8) | (g << 3) | b);
        // Big-endian (byte-swapped) pro přímý SPI DMA přenos na ST7789
        out_lut_256[i] = (uint16_t)((rgb565 << 8) | (rgb565 >> 8));
    }

    palette_changed = false;
    return 1;
#else
    (void)out_lut_256;
    return 0;
#endif
}
