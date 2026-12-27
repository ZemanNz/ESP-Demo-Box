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
//  Ovládání bez USB / bez notebooku:
//    - Stisk PROSTŘEDNÍHO tlačítka (PIN_BTN_2, GPIO 5) = další krok
//    - Potvrzení kroku: krátké zablikání počtu LED na pásku (pak zhasne!)
//    - Pozn.: 2 LEDky u přepínačů SW1 a SW2 jsou hardwarové — můžeš si je
//             při kterémkoli kroku ručně zapnout/vypnout a odečíst rozdíl!
//
//  Kroky seřazené od nejmenší spotřeby po největší:
//    0 = Samotné ESP32 (vše OFF, Wi-Fi OFF)
//    1 = Light Sleep (do stisku prostředního tlačítka)
//    2 = Krok 0 + OLED SSD1306 (text)
//    3 = Krok 0 + OLED SSD1306 (celá BÍLÁ - max)
//    4 = Krok 2 + WS2812B bílá (jas 8 - provozní)
//    5 = Krok 2 + WS2812B bílá (jas 255 - MAX!)
// =============================================================================

Adafruit_SSD1306 display(OLED_SCREEN_WIDTH, OLED_SCREEN_HEIGHT, &Wire, OLED_RESET);
Adafruit_NeoPixel strip(WS2812B_NUM_LEDS, PIN_LED_STRIP, NEO_GRB + NEO_KHZ800);

static bool oledReady = false;
static int currentStep = 0;

// Indikace čísla kroku na LED pásku (po 600 ms zhasne, aby nezkreslovala měření!)
// Krok 0: 1 červená LED | Kroky 1..5: N modrých LED
static void indicateStepOnStrip(int step) {
    strip.clear();
    strip.setBrightness(20);
    if (step == 0) {
        strip.setPixelColor(0, 0xFF0000);
    } else {
        for (int i = 0; i < step && i < WS2812B_NUM_LEDS; i++) {
            strip.setPixelColor(i, 0x0088FF);
        }
    }
    strip.show();
    delay(600);
    strip.clear();
    strip.show();
}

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
    Serial.println(F("  1 = Light Sleep (do stisku prostredniho tl.)"));
    Serial.println(F("  2 = Krok 0 + OLED SSD1306 (text)"));
    Serial.println(F("  3 = Krok 0 + OLED SSD1306 (cela BILA - MAX)"));
    Serial.println(F("  4 = Krok 2 + WS2812B bila (jas 8 - provozni)"));
    Serial.println(F("  5 = Krok 2 + WS2812B bila (jas 255 - MAX!)"));
    Serial.println(F("  Prostredni tlacitko (GPIO 5) = dalsi krok"));
    Serial.println(F("================================================"));
}

static void applyStep(int step, bool showConfirm = true) {
    currentStep = step;
    allOff();

    if (showConfirm) {
        indicateStepOnStrip(step);
    }

    if (step == 0) {
        Serial.println(F("\n[KROK 0] Samotne ESP32 (vse OFF, Wi-Fi OFF)"));
        return;
    }

    if (step == 1) {
        Serial.println(F("\n[KROK 1] Light Sleep (probudis prostrednim tl.)..."));
        Serial.flush();
        while (digitalRead(PIN_BTN_2) == LOW) delay(20);
        delay(100);
        gpio_wakeup_enable((gpio_num_t)PIN_BTN_2, GPIO_INTR_LOW_LEVEL);
        esp_sleep_enable_gpio_wakeup();
        esp_light_sleep_start();
        esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);
        gpio_wakeup_disable((gpio_num_t)PIN_BTN_2);
        while (digitalRead(PIN_BTN_2) == LOW) delay(20);
        delay(50);
        Serial.println(F("[KROK 1] Probuzeno! Prechazim na Krok 2."));
        applyStep(2, true);
        return;
    }

    if ((step == 2 || step == 4 || step == 5) && oledReady) {
        display.ssd1306_command(SSD1306_DISPLAYON);
        display.clearDisplay();
        display.setTextSize(1);
        display.setTextColor(SSD1306_WHITE);
        display.setCursor(0, 0);
        display.println(F("POWER TEST SPODNI"));
        display.setTextSize(2);
        display.setCursor(0, 22);
        display.printf("KROK %d", step);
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
    delay(500);

    pinMode(PIN_BTN_2, INPUT_PULLUP);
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
    applyStep(0, true);
}

void loop() {
    static bool lastBtn = false;

    bool btn = (digitalRead(PIN_BTN_2) == LOW);
    if (btn && !lastBtn) {
        delay(30);
        if (digitalRead(PIN_BTN_2) == LOW) {
            applyStep((currentStep + 1) % 6, true);
            while (digitalRead(PIN_BTN_2) == LOW) delay(10);
        }
    }
    lastBtn = btn;

    if (Serial.available()) {
        char c = (char)Serial.read();
        if (c >= '0' && c <= '5') applyStep(c - '0', true);
        else if (c == 'n' || c == 'N') applyStep((currentStep + 1) % 6, true);
        else if (c == 'm' || c == 'M' || c == '?') printMenu();
    }

    delay(10);
}
