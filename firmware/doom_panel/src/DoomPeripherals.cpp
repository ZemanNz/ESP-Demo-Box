#include "DoomPeripherals.h"
#include "panel_config.h"

#include <Wire.h>
#include <Adafruit_NeoPixel.h>
#include <LiquidCrystal_I2C.h>
#include <driver/ledc.h>

namespace {

Adafruit_NeoPixel g_strip(WS2812B_NUM_LEDS, PIN_WS2812B, NEO_GRB + NEO_KHZ800);
Adafruit_NeoPixel g_builtinPixel(1, PIN_BUILTIN_RGB, NEO_GRB + NEO_KHZ800);
LiquidCrystal_I2C g_lcd(ADDR_LCD_1602, 16, 2);

const uint8_t kSegDigits[10] = {
    0x3F, // 0
    0x06, // 1
    0x5B, // 2
    0x4F, // 3
    0x66, // 4
    0x6D, // 5
    0x7D, // 6
    0x07, // 7
    0x7F, // 8
    0x6F  // 9
};

} // namespace

void DoomPeripherals::silenceBuzzerImmediate() {
    pinMode(PIN_BUZZER, OUTPUT);
    digitalWrite(PIN_BUZZER, BUZZER_SILENT_LEVEL);
}

void DoomPeripherals::begin() {
    silenceBuzzerImmediate();

    // Zhasnout 3 senzorové LED a přisvětlovací LED TCS34725
    pinMode(PIN_LED_IR, OUTPUT);    digitalWrite(PIN_LED_IR, LOW);
    pinMode(PIN_LED_ULT, OUTPUT);   digitalWrite(PIN_LED_ULT, LOW);
    pinMode(PIN_LED_LASER, OUTPUT); digitalWrite(PIN_LED_LASER, LOW);
    pinMode(PIN_TCS_LED, OUTPUT);   digitalWrite(PIN_TCS_LED, LOW);

    // 7-segment 74HC595
    pinMode(PIN_SEG_DATA, OUTPUT);
    pinMode(PIN_SEG_CLK, OUTPUT);
    pinMode(PIN_SEG_LATCH, OUTPUT);
    set7Segment(-1);

    // Horní WS2812B pásek + vestavěná RGB LED (jemný neoslňující jas)
    g_strip.begin();
    g_strip.setBrightness(12);
    g_strip.clear();
    g_strip.show();

    g_builtinPixel.begin();
    g_builtinPixel.clear();
    g_builtinPixel.show();

    // LEDC pro bzučák (nechat odpojený do prvního pípnutí)
    ledcSetup(LEDC_CHAN_BUZZER, 1000, BUZZER_LEDC_RES);
    _buzzerAttached = false;
    _buzzerActive   = false;

    // Horní I2C LCD 1602 na I2C_0 (SDA=8, SCL=9)
    if (Wire.begin(I2C0_SDA, I2C0_SCL)) {
        Wire.setClock(400000);
        Wire.beginTransmission(ADDR_LCD_1602);
        if (Wire.endTransmission() == 0) {
            _lcdPresent = true;
            g_lcd.init();
            g_lcd.backlight();
            setLcdText("DOOM  ESP32-S3", "INFO = EXIT");
        }
    }
}

void DoomPeripherals::beep(uint16_t freqHz, uint16_t durationMs, uint8_t volumePct) {
    if (freqHz == 0 || durationMs == 0 || volumePct == 0) {
        stopBuzzer();
        return;
    }
    if (volumePct > 100) volumePct = 100;

    uint32_t fullScale  = (1U << BUZZER_LEDC_RES); // 1024
    uint32_t activeDuty = (fullScale / 2U) * volumePct / 100U;
    if (activeDuty == 0) activeDuty = 1;
    uint32_t hwDuty = fullScale - activeDuty;

    ledcSetup(LEDC_CHAN_BUZZER, freqHz, BUZZER_LEDC_RES);
    if (!_buzzerAttached) {
        ledcAttachPin(PIN_BUZZER, LEDC_CHAN_BUZZER);
        _buzzerAttached = true;
    }
    ledcWrite(LEDC_CHAN_BUZZER, hwDuty);

    _buzzerActive = true;
    _buzzerEndMs  = millis() + durationMs;
}

void DoomPeripherals::stopBuzzer() {
    if (_buzzerAttached) {
        digitalWrite(PIN_BUZZER, BUZZER_SILENT_LEVEL);
        ledc_stop(LEDC_LOW_SPEED_MODE,
                  static_cast<ledc_channel_t>(LEDC_CHAN_BUZZER % 8U),
                  (BUZZER_SILENT_LEVEL == HIGH) ? 1U : 0U);
        ledcDetachPin(PIN_BUZZER);
        _buzzerAttached = false;
    }
    silenceBuzzerImmediate();
    _buzzerActive = false;
}

void DoomPeripherals::set7Segment(int value) {
    if (value == _last7SegVal) return;
    _last7SegVal = value;

    digitalWrite(PIN_SEG_LATCH, LOW);

    if (value < 0) {
        uint8_t blank = SEG_COMMON_ANODE ? 0xFF : 0x00;
        for (int i = 0; i < SEG_NUM_DIGITS; i++) {
            shiftOut(PIN_SEG_DATA, PIN_SEG_CLK, MSBFIRST, blank);
        }
    } else {
        if (value > 999) value = 999;
        int temp = value;
        for (int i = 0; i < SEG_NUM_DIGITS; i++) {
            int digit = temp % 10;
            uint8_t pattern = kSegDigits[digit];
            if (temp == 0 && i > 0 && value != 0) {
                pattern = 0x00;
            }
            if (value == 0 && i == 0) {
                pattern = kSegDigits[0];
            }
            if (SEG_COMMON_ANODE) pattern = ~pattern;
            shiftOut(PIN_SEG_DATA, PIN_SEG_CLK, MSBFIRST, pattern);
            temp /= 10;
        }
    }

    digitalWrite(PIN_SEG_LATCH, HIGH);
}

void DoomPeripherals::setLcdText(const char* line1, const char* line2) {
    if (!_lcdPresent) return;
    char buf[17];

    if (line1) {
        snprintf(buf, sizeof(buf), "%-16.16s", line1);
        if (strcmp(buf, _lastLcd1) != 0) {
            strcpy(_lastLcd1, buf);
            g_lcd.setCursor(0, 0);
            g_lcd.print(buf);
        }
    }
    if (line2) {
        snprintf(buf, sizeof(buf), "%-16.16s", line2);
        if (strcmp(buf, _lastLcd2) != 0) {
            strcpy(_lastLcd2, buf);
            g_lcd.setCursor(0, 1);
            g_lcd.print(buf);
        }
    }
}

void DoomPeripherals::triggerLedFlash(uint32_t rgbColor, uint16_t durationMs) {
    _flashColor = rgbColor;
    _flashEndMs = millis() + durationMs;
}

void DoomPeripherals::updateDoomTelemetry(bool inLevel, int health, int armor, int ammo, float fps) {
    _inLevel   = inLevel;
    _curHealth = health;

    if (inLevel && health >= 0) {
        // Detekce zásahu / ztráty zdraví -> červený blesk + hluboký zvuk
        if (_prevHealth >= 0 && health < _prevHealth) {
            triggerLedFlash(0xFF0000, 160);
            beep(140, 75, 55);
        } else if (_prevHealth >= 0 && health > _prevHealth) {
            // Lékárnička -> zelený blesk + příjemné pípnutí
            triggerLedFlash(0x00FF44, 140);
            beep(780, 45, 35);
        }

        // Detekce výstřelu (úbytek munice) -> oranžový záblesk + krátké cvaknutí
        if (_prevAmmo >= 0 && ammo >= 0 && ammo < _prevAmmo) {
            if (_flashEndMs == 0) {
                triggerLedFlash(0xFF8800, 70);
            }
            if (!_buzzerActive) {
                beep(310, 22, 35);
            }
        }

        _prevHealth = health;
        _prevAmmo   = ammo;

        // 7-segment ukazuje živé HP (0..200)
        set7Segment(health);
    } else {
        _prevHealth = -1;
        _prevAmmo   = -1;
        // V menu/titulce ukazuje 7-segment stylově "666"
        set7Segment(666);
    }

    // Aktualizace LCD 1602 max 4x za sekundu (aby neblokovalo I2C)
    uint32_t now = millis();
    if (_lcdPresent && (now - _lastLcdMs >= 250)) {
        _lastLcdMs = now;
        char l1[17];
        char l2[17];
        if (inLevel && health >= 0) {
            snprintf(l1, sizeof(l1), "HP:%3d  ARM:%3d", health, armor);
            if (ammo >= 0) {
                snprintf(l2, sizeof(l2), "AMMO:%3d  %2.0fFPS", ammo, fps);
            } else {
                snprintf(l2, sizeof(l2), "MELEE     %2.0fFPS", fps);
            }
        } else {
            snprintf(l1, sizeof(l1), "DOOM  ESP32-S3");
            snprintf(l2, sizeof(l2), "INFO=EXIT %2.0fFPS", fps);
        }
        setLcdText(l1, l2);
    }
}

void DoomPeripherals::update() {
    uint32_t now = millis();

    // 1. Ukončení neblokujícího pípnutí
    if (_buzzerActive && (int32_t)(now - _buzzerEndMs) >= 0) {
        stopBuzzer();
    }

    // 2. Animace horního WS2812B pásku (~25 Hz)
    if (now - _lastLedAnimMs >= 40) {
        _lastLedAnimMs = now;

        if (_flashEndMs != 0 && (int32_t)(now - _flashEndMs) < 0) {
            uint8_t r = (_flashColor >> 16) & 0xFF;
            uint8_t g = (_flashColor >> 8) & 0xFF;
            uint8_t b = _flashColor & 0xFF;
            for (int i = 0; i < WS2812B_NUM_LEDS; i++) {
                g_strip.setPixelColor(i, g_strip.Color(r, g, b));
            }
            g_strip.show();
            return;
        }
        _flashEndMs = 0;

        _ledPhase += 7;

        if (_inLevel && _curHealth >= 0) {
            // Herní režim: 8-LED ukazatel zdraví (zelená -> oranžová -> pulzující červená)
            int hpClamped = constrain(_curHealth, 0, 100);
            int litLeds   = (hpClamped * WS2812B_NUM_LEDS + 99) / 100;
            if (hpClamped == 0) litLeds = 0;

            uint8_t r = 0, g = 0, b = 0;
            if (hpClamped > 60) {
                r = 10; g = 210; b = 20;
            } else if (hpClamped > 30) {
                r = 230; g = 120; b = 0;
            } else {
                uint8_t pulse = (_ledPhase < 128) ? (_ledPhase * 2) : ((255 - _ledPhase) * 2);
                r = 70 + (uint8_t)((pulse * 185U) / 255U);
                g = 0; b = 0;
            }

            for (int i = 0; i < WS2812B_NUM_LEDS; i++) {
                if (i < litLeds) {
                    g_strip.setPixelColor(i, g_strip.Color(r, g, b));
                } else {
                    g_strip.setPixelColor(i, g_strip.Color(12, 0, 0)); // Slabý temný podsvit
                }
            }
        } else {
            // Menu / titulka: ohnivě červený DOOM puls
            for (int i = 0; i < WS2812B_NUM_LEDS; i++) {
                uint8_t wave = _ledPhase + i * 28;
                uint8_t tri  = (wave < 128) ? (wave * 2) : ((255 - wave) * 2);
                uint8_t r    = 55 + (uint8_t)((tri * 195U) / 255U);
                uint8_t g    = (tri > 170) ? (uint8_t)((tri - 170) / 2) : 0;
                g_strip.setPixelColor(i, g_strip.Color(r, g, 0));
            }
        }
        g_strip.show();
    }
}

void DoomPeripherals::shutdown() {
    stopBuzzer();
    set7Segment(-1);
    g_strip.clear();
    g_strip.show();
    if (_lcdPresent) {
        _lastLcd1[0] = '\0';
        _lastLcd2[0] = '\0';
        setLcdText("NAVRAT DO", "ESP-DEMO-BOX...");
    }
}
