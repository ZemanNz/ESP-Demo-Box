#pragma once

#include <LovyanGFX.hpp>
#include "panel_config.h"

// =============================================================================
//  RYCHLÝ DMA OVLADAČ PRO 2.8" ST7789 (240x320 -> rotace 1 = 320x240)
// =============================================================================
class DoomLGFX : public lgfx::LGFX_Device {
    lgfx::Panel_ST7789 _panel;
    lgfx::Bus_SPI      _bus;

public:
    DoomLGFX() {
        {
            auto cfg = _bus.config();
            cfg.spi_host    = SPI2_HOST;
            cfg.spi_mode    = 0;
            cfg.freq_write  = 60000000;        // 60 MHz SPI DMA (svizny celoobrazovkovy 320x240 prenos)
            cfg.freq_read   = 16000000;
            cfg.spi_3wire   = false;
            cfg.use_lock    = true;
            cfg.dma_channel = SPI_DMA_CH_AUTO; // Automatický DMA kanál na ESP32-S3
            cfg.pin_sclk    = PIN_TFT_SCLK;
            cfg.pin_mosi    = PIN_TFT_MOSI;
            cfg.pin_miso    = PIN_TFT_MISO;
            cfg.pin_dc      = PIN_TFT_DC;
            _bus.config(cfg);
            _panel.setBus(&_bus);
        }

        {
            auto cfg = _panel.config();
            cfg.pin_cs          = PIN_TFT_CS;
            cfg.pin_rst         = PIN_TFT_RST;
            cfg.pin_busy        = -1;
            cfg.panel_width     = TFT_W;       // 240
            cfg.panel_height    = TFT_H;       // 320
            cfg.offset_x        = 0;
            cfg.offset_y        = 0;
            cfg.offset_rotation = 0;
            cfg.dummy_read_pixel = 8;
            cfg.dummy_read_bits  = 1;
            cfg.readable        = false;
            cfg.invert          = false;       // Shodné s horni_panel (tft.invertDisplay(false))
            cfg.rgb_order       = false;
            cfg.dlen_16bit      = false;
            cfg.bus_shared      = false;
            _panel.config(cfg);
        }

        setPanel(&_panel);
    }
};
