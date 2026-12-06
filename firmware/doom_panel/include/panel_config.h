#pragma once

#include <Arduino.h>

// =============================================================================
//  KONFIGURACE PINŮ HORNÍHO PANELU PRO DOOM (shodná s horni_panel/include/config.h)
// =============================================================================

// --- UART1 komunikace se spodním panelem ---
#define UART_ESP_TX          17
#define UART_ESP_RX          18
#define UART_ESP_BAUD    115200

// --- 2.8" TFT ST7789 (SPI2 + DMA) ---
#define PIN_TFT_CS           10
#define PIN_TFT_MOSI         11
#define PIN_TFT_SCLK         12
#define PIN_TFT_DC           13
#define PIN_TFT_RST          14
#define PIN_TFT_MISO         -1
#define PIN_TFT_LED          -1
#define TFT_W               240
#define TFT_H               320

// --- Horní tlačítko INFO (stopka / návrat do Demo-Boxu, Active LOW) ---
#define PIN_BTN_INFO         47

// --- Spodní tlačítka (indexy v BottomToTopPacket.btnDown[5]) ---
#define BTN_DOWN_LEFT         0
#define BTN_DOWN_CENTER       1
#define BTN_DOWN_RIGHT        2
#define BTN_DOWN_UP           3
#define BTN_DOWN_DOWN         4

// --- I2C_0 pro horní LCD 1602 ---
#define I2C0_SDA              8
#define I2C0_SCL              9
#define ADDR_LCD_1602      0x27

// --- Horní 3-místný 7-segment (74HC595) ---
#define PIN_SEG_DATA         15
#define PIN_SEG_CLK          16
#define PIN_SEG_LATCH        46
#define SEG_NUM_DIGITS        3
#define SEG_COMMON_ANODE   true

// --- Horní bzučák (Active LOW, ticho = HIGH!) ---
#define PIN_BUZZER            7
#define BUZZER_SILENT_LEVEL HIGH
#define BUZZER_ACTIVE_LEVEL  LOW
#define LEDC_CHAN_BUZZER      6
#define BUZZER_LEDC_RES      10

// --- Horní WS2812B LED pásek (8 LED) + indikační LED ---
#define PIN_WS2812B          42
#define WS2812B_NUM_LEDS      8
#define PIN_BUILTIN_RGB      38
#define PIN_LED_IR           39
#define PIN_LED_ULT          40
#define PIN_LED_LASER        41
#define PIN_TCS_LED          19

// --- Referenční konstanty spodního panelu pro bezškubové zamknutí serv ---
#define SMART_SERVO_MIN_DEG   0
#define SMART_SERVO_MAX_DEG  70

// --- Oddíl pro doom1.wad v partitions_16mb_doom.csv ---
#define DOOM_WAD_PART_LABEL  "doomwad"
#define DOOM_WAD_PART_SUBTYPE 0x40
