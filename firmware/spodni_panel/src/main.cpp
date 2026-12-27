#include <Arduino.h>
#include <Wire.h>
#include <WiFi.h>
#include <esp_sleep.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <Adafruit_NeoPixel.h>
#include "config.h"

// =============================================================================
//  ESP-Demo-Box | SPODNÍ PANEL — TEST SPOTŘEBY (větev: power-test)
//  Ovládání: po Serialu (115200) pošlete znak '0'..'5' nebo 'n' (další)
//            nebo stiskněte tlačítko 1 (GPIO 15) pro další krok.
// =============================================================================

Adafruit_SSD1306 display(OLED_SCREEN_WIDTH, OLED_SCREEN_HEIGHT, &Wire, OLED_RESET);
Adafruit_NeoPixel strip(WS2812B_NUM_LEDS, PIN_LED_STRIP, NEO_GRB + NEO_KHZ800);

static bool oledReady = false;
static int currentStep = 0;

static void setStripWhite(uint8_t bright) {
    strip.setBrightness(bright);
    for (int i = 0; i < WS2812B_NUM_LEDS; i++) {
        strip.setPixelColor(i, 0xFFFFFF);
    }
    strip.show();
}

static void allOff() {
    WiFi.mode(WIFI_OFF);

    strip.clear();
    strip.show();

    if (oledReady) {
        display.clearDisplay();
        display.display();
        display.ssd1306_command(SSD1306_DISPLAYOFF);
    }
}

static void printMenu() {
    Serial.println();
    Serial.println(F("================================================"));
    Serial.println(F("  SPODNI PANEL - MERENI SPOTREBY (power-test)"));
    Serial.println(F("================================================"));
    Serial.println(F("  0 = Samotne ESP32 (vse OFF, Wi-Fi OFF)"));
    Serial.println(F("  1 = Light Sleep (5 s nebo tlacitko 1)"));
    Serial.println(F("  2 = Krok 0 + OLED SSD1306 (text)"));
    Serial.println(F("  3 = Krok 0 + OLED SSD1306 (cela BILA - MAX)"));
    Serial.println(F("  4 = Krok 2 + WS2812B bila (jas 8 - provozni)"));
    Serial.println(F("  5 = Krok 2 + WS2812B bila (jas 255 - MAX!)"));
    Serial.println(F("  n / tlacitko 1 = dalsi krok"));
    Serial.println(F("================================================"));
}

static void applyStep(int step) {
    currentStep = step;
    allOff();

    if (step == 0) {
        Serial.println(F("\n[KROK 0] Samotne ESP32 (vse OFF, Wi-Fi OFF)"));
        return;
    }

    if (step == 1) {
        Serial.println(F("\n[KROK 1] Light Sleep na 5 s (nebo tlacitko 1)..."));
        Serial.flush();
        esp_sleep_enable_timer_wakeup(5ULL * 1000000ULL);
        gpio_wakeup_enable((gpio_num_t)PIN_BTN_1, GPIO_INTR_LOW_LEVEL);
        esp_sleep_enable_gpio_wakeup();
        esp_light_sleep_start();
        esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);
        Serial.println(F("[KROK 1] Probuzeno! Prepinam zpet na Krok 0."));
        currentStep = 0;
        return;
    }

    if ((step == 2 || step == 4 || step == 5) && oledReady) {
        display.ssd1306_command(SSD1306_DISPLAYON);
        display.clearDisplay();
        display.setTextSize(1);
        display.setTextColor(SSD1306_WHITE);
        display.setCursor(0, 0);
        display.println(F("SPODNI PANEL"));
        display.setCursor(0, 16);
        display.printf("POWER TEST KROK %d\n", step);
        display.display();
    }

    if (step == 3 && oledReady) {
        display.ssd1306_command(SSD1306_DISPLAYON);
        display.fillScreen(SSD1306_WHITE);
        display.display();
    }

    if (step == 4) {
        setStripWhite(8);
    }

    if (step == 5) {
        setStripWhite(255);
    }

    Serial.printf("\n[KROK %d] Aktivni. Zapis proud na multimetru!\n", step);
}

void setup() {
    Serial.begin(SERIAL_BAUD);
    delay(800);

    pinMode(PIN_BTN_1, INPUT_PULLUP);
    WiFi.mode(WIFI_OFF);

    strip.begin();
    strip.clear();
    strip.show();

    Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL);
    oledReady = display.begin(SSD1306_SWITCHCAPVCC, OLED_SCREEN_ADDRESS);
    if (oledReady) {
        display.clearDisplay();
        display.display();
        display.ssd1306_command(SSD1306_DISPLAYOFF);
    }

    printMenu();
    applyStep(0);
}

void loop() {
    static bool lastBtn = false;

    bool btn = (digitalRead(PIN_BTN_1) == LOW);
    if (btn && !lastBtn) {
        delay(30);
        if (digitalRead(PIN_BTN_1) == LOW) {
            applyStep((currentStep + 1) % 6);
        }
    }
    lastBtn = btn;

    if (Serial.available()) {
        char c = (char)Serial.read();
        if (c >= '0' && c <= '5') applyStep(c - '0');
        else if (c == 'n' || c == 'N') applyStep((currentStep + 1) % 6);
        else if (c == 'm' || c == 'M' || c == '?') printMenu();
    }

    delay(10);
}
