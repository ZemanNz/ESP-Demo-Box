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
//  Ovládání: po Serialu (115200) pošlete znak '0'..'9', 'a', 'b', nebo 'n' (další)
//            nebo krátce stiskněte horní tlačítko INFO (GPIO 47) pro další krok.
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
    Serial.println(F("  0 = Samotne ESP32-S3 (vse OFF, Wi-Fi OFF)"));
    Serial.println(F("  1 = Light Sleep (5 s nebo tlacitko INFO)"));
    Serial.println(F("  2 = Krok 0 + Wi-Fi AP zapnute"));
    Serial.println(F("  3 = Krok 2 + TFT bila obrazovka (SPI)"));
    Serial.println(F("  4 = Krok 3 + LCD 1602 backlight ON + text"));
    Serial.println(F("  5 = Krok 4 + 7-segment '888' (vsechny segmenty)"));
    Serial.println(F("  6 = Krok 5 + 3 horni LED (IR+ULT+LASER ON)"));
    Serial.println(F("  7 = Krok 6 + TCS34725 LED (PWM 160)"));
    Serial.println(F("  8 = Krok 7 + WS2812B bila (jas 25 - provozni)"));
    Serial.println(F("  9 = Krok 8 + WS2812B bila (jas 255 - MAX!)"));
    Serial.println(F("  a = Krok 8 + aktivni cteni senzoru"));
    Serial.println(F("  b = Krok 8 + bzucak (1 kHz)"));
    Serial.println(F("  n / tlacitko INFO = dalsi krok"));
    Serial.println(F("================================================"));
}

static void setStripWhite(uint8_t bright) {
    strip.setBrightness(bright);
    for (int i = 0; i < WS2812B_NUM_LEDS; i++) {
        strip.setPixelColor(i, 0xFFFFFF);
    }
    strip.show();
}

static void applyStep(int step) {
    currentStep = step;
    allOff();

    if (step == 0) {
        Serial.println(F("\n[KROK 0] Samotne ESP32-S3 (vse OFF, Wi-Fi OFF)"));
        return;
    }

    if (step == 1) {
        Serial.println(F("\n[KROK 1] Light Sleep na 5 s (nebo tlacitko INFO)..."));
        Serial.flush();
        esp_sleep_enable_timer_wakeup(5ULL * 1000000ULL);
        gpio_wakeup_enable((gpio_num_t)PIN_BTN1, GPIO_INTR_LOW_LEVEL);
        esp_sleep_enable_gpio_wakeup();
        esp_light_sleep_start();
        esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);
        Serial.println(F("[KROK 1] Probuzeno! Prepinam zpet na Krok 0."));
        currentStep = 0;
        return;
    }

    // Krok 2+: Wi-Fi AP
    if (step >= 2) {
        WiFi.mode(WIFI_AP);
        WiFi.softAP("ESP-Demo-Box-Test", "12345678");
    }

    // Krok 3+: TFT bila obrazovka
    if (step >= 3 && tftReady) {
        tft.fillScreen(ST77XX_WHITE);
        tft.setTextColor(ST77XX_BLACK, ST77XX_WHITE);
        tft.setTextSize(2);
        tft.setCursor(16, 16);
        tft.print("POWER TEST KROK ");
        tft.print(step);
    }

    // Krok 4+: LCD 1602
    if (step >= 4 && lcdReady) {
        lcd.backlight();
        lcd.setCursor(0, 0);
        lcd.print("POWER TEST OK   ");
        lcd.setCursor(0, 1);
        lcd.print("Krok: ");
        lcd.print(step);
        lcd.print("         ");
    }

    // Krok 5+: 7-segment '888'
    if (step >= 5) {
        write7SegByte(0x7F); // všechny segmenty a..g (bez tečky)
    }

    // Krok 6+: 3x LED nad senzory
    if (step >= 6) {
        digitalWrite(PIN_LED_IR, HIGH);
        digitalWrite(PIN_LED_ULT, HIGH);
        digitalWrite(PIN_LED_LASER, HIGH);
    }

    // Krok 7+: TCS34725 LED
    if (step >= 7) {
        ledcWrite(LEDC_CHAN_TCS_LED, TCS_LED_MAX_BRIGHT);
    }

    // Krok 8: WS2812B provozni jas 25
    if (step == 8 || step == 10 || step == 11) {
        setStripWhite(25);
    }

    // Krok 9: WS2812B MAX jas 255
    if (step == 9) {
        setStripWhite(255);
    }

    // Krok 10 ('a'): aktivni cteni senzoru
    if (step == 10) {
        sensorsLoopActive = true;
    }

    // Krok 11 ('b'): bzucak
    if (step == 11) {
        tone(PIN_BUZZER, 1000);
    }

    Serial.printf("\n[KROK %d] Aktivni. Zapis proud na multimetru!\n", step);
}

void setup() {
    Serial.begin(SERIAL_BAUD);
    delay(800);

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

    // TFT init (podsviceni je natvrdo na 3.3 V)
    SPI.begin(PIN_TFT_SCLK, PIN_TFT_MISO, PIN_TFT_MOSI, PIN_TFT_CS);
    tft.init(TFT_W, TFT_H);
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
    applyStep(0);
}

void loop() {
    static bool lastBtn = false;
    static unsigned long lastSensorMs = 0;

    bool btn = (digitalRead(PIN_BTN1) == LOW);
    if (btn && !lastBtn) {
        delay(30);
        if (digitalRead(PIN_BTN1) == LOW) {
            int next = (currentStep + 1) % 12;
            applyStep(next);
        }
    }
    lastBtn = btn;

    if (Serial.available()) {
        char c = (char)Serial.read();
        if (c >= '0' && c <= '9') applyStep(c - '0');
        else if (c == 'a' || c == 'A') applyStep(10);
        else if (c == 'b' || c == 'B') applyStep(11);
        else if (c == 'n' || c == 'N') applyStep((currentStep + 1) % 12);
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
