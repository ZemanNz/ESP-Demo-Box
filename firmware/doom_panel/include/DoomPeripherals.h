#pragma once

#include <Arduino.h>

// =============================================================================
//  HORNÍ PERIFERIE PRO DOOM (WS2812B pásek, LCD 1602, 7-segment 74HC595, bzučák)
// =============================================================================
class DoomPeripherals {
public:
    // Okamžité ztišení bzučáku (volat hned jako první řádek v setup()!)
    void silenceBuzzerImmediate();

    // Inicializace všech horních periferií (LED pásek, 7-seg, LCD 1602, bzučák)
    void begin();

    // Periodická aktualizace (neblokující bzučák + animace WS2812B)
    void update();

    // Aktualizace periferií ze živého stavu DOOMu (HP -> 7-seg & LED bar, LCD -> HP/ARM/AMMO/FPS)
    void updateDoomTelemetry(bool inLevel, int health, int armor, int ammo, float fps);

    // Neblokující pípnutí bzučákem (Active LOW, po skončení pevně HIGH)
    void beep(uint16_t freqHz, uint16_t durationMs, uint8_t volumePct = 55);
    void stopBuzzer();

    // Horní 3-místný 7-segment (záporné číslo = zhasnout)
    void set7Segment(int value);

    // Horní I2C LCD 1602 (pokud je připojen)
    void setLcdText(const char* line1, const char* line2);
    bool isLcdPresent() const { return _lcdPresent; }

    // Krátký záblesk na horním WS2812B pásku (např. střelba/zásah)
    void triggerLedFlash(uint32_t rgbColor, uint16_t durationMs = 120);

    // Bezpečné vypnutí všech výstupů před esp_restart()
    void shutdown();

private:
    bool     _lcdPresent     = false;
    bool     _buzzerAttached = false;
    bool     _buzzerActive   = false;
    uint32_t _buzzerEndMs    = 0;

    uint32_t _lastLedAnimMs  = 0;
    uint8_t  _ledPhase       = 0;
    uint32_t _flashColor     = 0;
    uint32_t _flashEndMs     = 0;

    // Živá herní telemetrie pro LED bar, 7-segment a LCD
    bool     _inLevel        = false;
    int      _curHealth      = -1;
    int      _prevHealth     = -1;
    int      _prevAmmo       = -1;
    int      _last7SegVal    = -999;
    uint32_t _lastLcdMs      = 0;
    char     _lastLcd1[17]   = "";
    char     _lastLcd2[17]   = "";
};
