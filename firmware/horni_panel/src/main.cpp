#include <Arduino.h>
#include <Wire.h>
#include <SPI.h>
#include <WiFi.h>
#include <esp_sleep.h>
#include <esp_wifi.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ST7789.h>
#include <Adafruit_NeoPixel.h>
#include <LiquidCrystal_I2C.h>
#include <Adafruit_TCS34725.h>
#include <Adafruit_LSM6DS3.h>
#include <VL53L0X.h>
#include <DHT.h>
#include "config.h"

// =============================================================================
//  ESP-Demo-Box | HORNÍ PANEL — TEST SPOTŘEBY (větev: power-test)
//  Ovládání bez USB / bez notebooku:
//    - Krátký stisk horního tlačítka INFO (GPIO 47) = další krok
//    - Potvrzení kroku: krátké pípnutí bzučáku + indikace na LED pásku (pak vše zhasne!)
//    - (Serial zůstává volitelně funkční i pro testování u PC: '0'..'9', 'a', 'b', 'n')
//
//  Kroky seřazené od nejmenší spotřeby po největší:
//    0 = Samotné ESP32-S3 (vše OFF, Wi-Fi OFF)
//    1 = Light Sleep (do stisku tlačítka INFO)
//    2 = Krok 0 + aktivní čtení senzorů (VL53L0X, LSM6DS3, TCS34725, HC-SR04, DHT11)
//    3 = Krok 2 + TFT bílá obrazovka (SPI) [podsvícení je HW natvrdo na +3.3 V]
//    4 = Krok 3 + LCD 1602 backlight ON + text
//    5 = Krok 4 + 3 horní LED (IR + ULT + LASER ON)
//    6 = Krok 5 + TCS34725 LED přisvícení (PWM 160)
//    7 = Krok 6 + bzučák (1 kHz tón)
//    8 = Krok 7 + 7-segment "888" (všechny segmenty a..g)
//    9 = Krok 8 + Wi-Fi AP zapnuté ("ESP-Demo-Box-Test")
//   10 = Krok 9 + WS2812B horní pásek bílá (jas 25 - provozní)
//   11 = Krok 9 + WS2812B horní pásek bílá (jas 255 - MAX!)
// =============================================================================

Adafruit_ST7789 tft(PIN_TFT_CS, PIN_TFT_DC, PIN_TFT_RST);
Adafruit_NeoPixel strip(WS2812B_NUM_LEDS, PIN_WS2812B, NEO_GRB + NEO_KHZ800);
Adafruit_NeoPixel builtinLed(1, 38, NEO_GRB + NEO_KHZ800);
LiquidCrystal_I2C lcd(ADDR_LCD_1602, 16, 2);
Adafruit_TCS34725 tcs(TCS34725_INTEGRATIONTIME_50MS, TCS34725_GAIN_4X);
Adafruit_LSM6DS3 lsm;
VL53L0X vl53;
DHT dht(PIN_DHT, DHT_TYPE);

static bool i2c0Ready = false, i2c1Ready = false;
static bool tftReady = false, lcdReady = false, tcsReady = false, vlReady = false, lsmReady = false;
static bool sensorsLoopActive = false;
static int currentStep = 0;

static void write7SegByte(byte patternAll) {
    digitalWrite(PIN_SEG_LATCH, LOW);
    byte out = SEG_COMMON_ANODE ? (byte)(~patternAll) : patternAll;
    for (int i = 0; i < SEG_NUM_DIGITS; i++) {
        shiftOut(PIN_SEG_DATA, PIN_SEG_CLK, MSBFIRST, out);
    }
    digitalWrite(PIN_SEG_LATCH, HIGH);
}

static void beepConfirm(uint16_t freq, uint16_t ms) {
    tone(PIN_BUZZER, freq, ms);
    delay(ms + 15);
    noTone(PIN_BUZZER);
    pinMode(PIN_BUZZER, OUTPUT);
    digitalWrite(PIN_BUZZER, BUZZER_SILENT_LEVEL);
}

// Indikace čísla kroku na LED pásku (po 600 ms zhasne, aby nezkreslovala měření!)
// Krok 0: 1 červená LED | Kroky 1..8: N modrých LED | Kroky 9..11: 8 zelených/oranžových LED (poslední 1..3 červené)
static void indicateStepOnStrip(int step) {
    strip.clear();
    strip.setBrightness(20);
    if (step == 0) {
        strip.setPixelColor(0, 0xFF0000);
    } else if (step <= 8) {
        for (int i = 0; i < step; i++) {
            strip.setPixelColor(i, 0x0088FF);
        }
    } else {
        int extra = step - 8; // 1..3
        for (int i = 0; i < WS2812B_NUM_LEDS; i++) {
            strip.setPixelColor(i, (i < extra) ? 0xFF3300 : 0x00FF44);
        }
    }
    strip.show();
    beepConfirm(step == 0 ? 900 : (1400 + step * 90), 50);
    delay(550);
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
    sensorsLoopActive = false;

    // Wi-Fi OFF
    esp_wifi_stop();
    WiFi.mode(WIFI_OFF);

    // 3x LED nad senzory OFF
    digitalWrite(PIN_LED_IR, LOW);
    digitalWrite(PIN_LED_ULT, LOW);
    digitalWrite(PIN_LED_LASER, LOW);

    // Bzučák TICHO (HIGH)
    noTone(PIN_BUZZER);
    ledcDetachPin(PIN_BUZZER);
    pinMode(PIN_BUZZER, OUTPUT);
    digitalWrite(PIN_BUZZER, BUZZER_SILENT_LEVEL);

    // TCS34725 LED OFF
    ledcWrite(LEDC_CHAN_TCS_LED, 0);

    // 7-segment OFF
    write7SegByte(0x00);

    // WS2812B + builtin LED OFF
    strip.clear();
    strip.show();
    builtinLed.clear();
    builtinLed.show();

    // LCD backlight OFF
    if (lcdReady) {
        lcd.clear();
        lcd.noBacklight();
    }

    // TFT černá (podsvícení je HW na +3.3 V)
    if (tftReady) {
        tft.fillScreen(ST77XX_BLACK);
    }
}

static void printMenu() {
    Serial.println();
    Serial.println(F("================================================"));
    Serial.println(F("  HORNI PANEL - MERENI SPOTREBY (power-test)"));
    Serial.println(F("================================================"));
    Serial.println(F("  0  = Samotne ESP32-S3 (vse OFF, Wi-Fi OFF)"));
    Serial.println(F("  1  = Light Sleep (do stisku tlacitka INFO)"));
    Serial.println(F("  2  = Krok 0 + aktivni cteni senzoru"));
    Serial.println(F("  3  = Krok 2 + TFT bila obrazovka (SPI)"));
    Serial.println(F("  4  = Krok 3 + LCD 1602 backlight ON + text"));
    Serial.println(F("  5  = Krok 4 + 3 horni LED (IR+ULT+LASER ON)"));
    Serial.println(F("  6  = Krok 5 + TCS34725 LED (PWM 160)"));
    Serial.println(F("  7  = Krok 6 + bzucak (1 kHz)"));
    Serial.println(F("  8  = Krok 7 + 7-segment '888'"));
    Serial.println(F("  9  = Krok 8 + Wi-Fi AP zapnute"));
    Serial.println(F("  10 = Krok 9 + WS2812B bila (jas 25 - provozni)"));
    Serial.println(F("  11 = Krok 9 + WS2812B bila (jas 255 - MAX!)"));
    Serial.println(F("  Tlacitko INFO = dalsi krok (potvrdi pip + LED)"));
    Serial.println(F("================================================"));
}

static void applyStep(int step, bool showConfirm = true) {
    currentStep = step;
    allOff();

    if (showConfirm) {
        indicateStepOnStrip(step);
    }

    if (step == 0) {
        Serial.println(F("\n[KROK 0] Samotne ESP32-S3 (vse OFF, Wi-Fi OFF)"));
        return;
    }

    if (step == 1) {
        Serial.println(F("\n[KROK 1] Light Sleep (probudis stiskem INFO)..."));
        Serial.flush();
        while (digitalRead(PIN_BTN1) == LOW) delay(20);
        delay(100);
        gpio_wakeup_enable((gpio_num_t)PIN_BTN1, GPIO_INTR_LOW_LEVEL);
        esp_sleep_enable_gpio_wakeup();
        esp_light_sleep_start();
        esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);
        gpio_wakeup_disable((gpio_num_t)PIN_BTN1);
        while (digitalRead(PIN_BTN1) == LOW) delay(20);
        delay(50);
        Serial.println(F("[KROK 1] Probuzeno! Prechazim na Krok 2."));
        applyStep(2, true);
        return;
    }

    // Krok 2+: aktivní čtení senzorů
    if (step >= 2) {
        sensorsLoopActive = true;
    }

    // Krok 3+: TFT bílá obrazovka
    if (step >= 3 && tftReady) {
        tft.fillScreen(ST77XX_WHITE);
        tft.setTextColor(ST77XX_BLACK, ST77XX_WHITE);
        tft.setTextSize(3);
        tft.setCursor(28, 95);
        tft.printf("KROK %d", step);
    }

    // Krok 4+: LCD 1602 backlight ON
    if (step >= 4 && lcdReady) {
        lcd.backlight();
        lcd.setCursor(0, 0);
        lcd.print("POWER TEST HORNI");
        lcd.setCursor(0, 1);
        lcd.print("Krok: ");
        lcd.print(step);
        lcd.print("         ");
    }

    // Krok 5+: 3x horní LED nad senzory
    if (step >= 5) {
        digitalWrite(PIN_LED_IR, HIGH);
        digitalWrite(PIN_LED_ULT, HIGH);
        digitalWrite(PIN_LED_LASER, HIGH);
    }

    // Krok 6+: TCS34725 LED přisvícení
    if (step >= 6) {
        ledcWrite(LEDC_CHAN_TCS_LED, TCS_LED_MAX_BRIGHT);
    }

    // Krok 7+: bzučák (1 kHz)
    if (step >= 7) {
        tone(PIN_BUZZER, 1000);
    }

    // Krok 8+: 7-segment '888'
    if (step >= 8) {
        write7SegByte(0x7F);
    }

    // Krok 9+: Wi-Fi AP zapnuté
    if (step >= 9) {
        WiFi.mode(WIFI_AP);
        WiFi.softAP("ESP-Demo-Box-Test", "12345678");
    }

    // Krok 10: WS2812B bílá jas 25 (provozní)
    if (step == 10) {
        setStripWhite(25);
    }

    // Krok 11: WS2812B bílá jas 255 (MAX)
    if (step == 11) {
        setStripWhite(255);
    }

    Serial.printf("\n[KROK %d] Aktivni. Zapis proud na multimetru!\n", step);
}

void setup() {
    Serial.begin(SERIAL_BAUD);
    delay(500);

    pinMode(PIN_BTN1, INPUT_PULLUP);
    pinMode(PIN_LED_IR, OUTPUT);
    pinMode(PIN_LED_ULT, OUTPUT);
    pinMode(PIN_LED_LASER, OUTPUT);
    pinMode(PIN_SEG_DATA, OUTPUT);
    pinMode(PIN_SEG_CLK, OUTPUT);
    pinMode(PIN_SEG_LATCH, OUTPUT);
    pinMode(PIN_ULTRASONIC_TRIG, OUTPUT);
    pinMode(PIN_ULTRASONIC_ECHO, INPUT);
    pinMode(PIN_BUZZER, OUTPUT);
    digitalWrite(PIN_BUZZER, BUZZER_SILENT_LEVEL);

    ledcSetup(LEDC_CHAN_TCS_LED, LEDC_FREQ_TCS_LED, LEDC_RES_TCS_LED);
    ledcAttachPin(PIN_TCS_LED, LEDC_CHAN_TCS_LED);
    ledcWrite(LEDC_CHAN_TCS_LED, 0);

    strip.begin();
    strip.clear();
    strip.show();
    builtinLed.begin();
    builtinLed.clear();
    builtinLed.show();

    // TFT init (podsvícení je natvrdo na +3.3 V)
    SPI.begin(PIN_TFT_SCLK, PIN_TFT_MISO, PIN_TFT_MOSI, PIN_TFT_CS);
    tft.init(TFT_W, TFT_H);
    tft.invertDisplay(false); // Adafruit ST7789 jinak defaultně invertuje barvy!
    tft.setRotation(1);
    tftReady = true;

    // I2C0: LCD 1602, VL53L0X, LSM6DS3
    i2c0Ready = Wire.begin(I2C0_SDA, I2C0_SCL);
    if (i2c0Ready) {
        Wire.beginTransmission(ADDR_LCD_1602);
        if (Wire.endTransmission() == 0) {
            lcd.init();
            lcd.noBacklight();
            lcdReady = true;
        }
        vl53.setBus(&Wire);
        vl53.setTimeout(200);
        if (vl53.init()) {
            vl53.startContinuous(100);
            vlReady = true;
        }
        if (lsm.begin_I2C(0x6B, &Wire) || lsm.begin_I2C(0x6A, &Wire)) {
            lsmReady = true;
        }
    }

    // I2C1: TCS34725
    i2c1Ready = Wire1.begin(I2C1_SDA, I2C1_SCL);
    if (i2c1Ready) {
        tcsReady = tcs.begin(ADDR_COLOR_TCS, &Wire1);
    }

    dht.begin();

    printMenu();
    applyStep(0, true);
}

void loop() {
    static bool lastBtn = false;
    static unsigned long lastSensorMs = 0;

    bool btn = (digitalRead(PIN_BTN1) == LOW);
    if (btn && !lastBtn) {
        delay(30);
        if (digitalRead(PIN_BTN1) == LOW) {
            int next = (currentStep + 1) % 12;
            applyStep(next, true);
            while (digitalRead(PIN_BTN1) == LOW) delay(10);
        }
    }
    lastBtn = btn;

    if (Serial.available()) {
        char c = (char)Serial.read();
        if (c >= '0' && c <= '9') applyStep(c - '0', true);
        else if (c == 'a' || c == 'A') applyStep(10, true);
        else if (c == 'b' || c == 'B') applyStep(11, true);
        else if (c == 'n' || c == 'N') applyStep((currentStep + 1) % 12, true);
        else if (c == 'm' || c == 'M' || c == '?') printMenu();
    }

    if (sensorsLoopActive && millis() - lastSensorMs >= 200) {
        lastSensorMs = millis();
        if (vlReady) vl53.readRangeContinuousMillimeters();
        if (lsmReady) {
            sensors_event_t a, g, t;
            lsm.getEvent(&a, &g, &t);
        }
        if (tcsReady) {
            uint16_t r, g, b, clr;
            tcs.getRawData(&r, &g, &b, &clr);
        }
        digitalWrite(PIN_ULTRASONIC_TRIG, LOW);
        delayMicroseconds(2);
        digitalWrite(PIN_ULTRASONIC_TRIG, HIGH);
        delayMicroseconds(10);
        digitalWrite(PIN_ULTRASONIC_TRIG, LOW);
        pulseIn(PIN_ULTRASONIC_ECHO, HIGH, 12000UL);
        dht.readTemperature();
    }

    delay(10);
}
