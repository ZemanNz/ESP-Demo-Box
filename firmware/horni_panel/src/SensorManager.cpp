#include "SensorManager.h"
#include "HardwareSetup.h"

extern volatile bool g_imuHwInterruptFired;
#include <Wire.h>
#include <driver/gpio.h>
#include <driver/ledc.h>

// Externí instance senzorů a periferií definované v HardwareSetup.cpp
#if defined(ENABLE_DHT) || defined(ENABLE_DHT22)
  #include <DHT.h>
  extern DHT dht;
#endif

#ifdef ENABLE_LSM6DS3
  #include <Adafruit_LSM6DS3.h>
  extern Adafruit_LSM6DS3 lsm6ds3;
#endif

#ifdef ENABLE_VL53L0X
  #include <VL53L0X.h>
  extern VL53L0X vl53;
#endif

#ifdef ENABLE_TCS34725
  #include <Adafruit_TCS34725.h>
  extern Adafruit_TCS34725 tcs;
#endif

#ifdef ENABLE_WS2812B
  #include <Adafruit_NeoPixel.h>
  extern Adafruit_NeoPixel strip;
  extern Adafruit_NeoPixel builtinPixel;
#endif

#ifdef ENABLE_LCD1602
  #include <LiquidCrystal_I2C.h>
  extern LiquidCrystal_I2C lcd;
#endif

// Globální instance
SensorManager sensorManager;

SensorManager::SensorManager() {
}

// =============================================================================
// 1. ČTENÍ VŠECH SENZORŮ (INPUTS)
// =============================================================================

// Teplota a vlhkost (DHT)
void SensorManager::readDHT() {
#if defined(ENABLE_DHT) || defined(ENABLE_DHT22)
    float t = dht.readTemperature();
    float h = dht.readHumidity();
    if (!isnan(t) && !isnan(h)) {
        globalState.updateTemperature(t, h);
    }
#endif
}

// Ultrazvukový senzor (HC-SR04)
void SensorManager::readUltrasonic() {
#ifdef ENABLE_ULTRASONIC
    digitalWrite(PIN_ULTRASONIC_TRIG, LOW);
    delayMicroseconds(4);
    digitalWrite(PIN_ULTRASONIC_TRIG, HIGH);
    delayMicroseconds(10);
    digitalWrite(PIN_ULTRASONIC_TRIG, LOW);
    
    // Timeout snížen na 12000 us (~205 cm), aby se task nezasekával při volném prostoru
    long duration = pulseIn(PIN_ULTRASONIC_ECHO, HIGH, 12000UL);
    float distCm = (duration == 0) ? -1.0f : (duration * 0.0343f / 2.0f);
    globalState.updateUltrasonicDistance(distCm);
#endif
}

// Laserový dálkoměr VL53L0X
void SensorManager::readVL53L0X() {
#ifdef ENABLE_VL53L0X
    uint16_t distMm = vl53.readRangeContinuousMillimeters();
    if (!vl53.timeoutOccurred()) {
        globalState.updateLaserDistance(distMm);
    }
#endif
}

// Infračervený senzor vzdálenosti (IR1 - analog na GPIO 20)
// Kalibrační křivka z naměřených bodů:
//  230 -> 2 cm, 1000 -> 3 cm, 2300 -> 4 cm, 3150 -> 5 cm,
// 3550 -> 6 cm, 3730 -> 7 cm, 3850 -> 8 cm, 4040 -> 9 cm
void SensorManager::readIRDistance() {
#ifdef ENABLE_IR_SENSORS
    int raw = analogRead(PIN_IR1);
    float distCm = -1.0f;

    if (raw < 100) {
        distCm = -1.0f; // Mimo dosah / volno
    } else if (raw <= 230) {
        // 100 až 230 -> 1.0 až 2.0 cm
        distCm = 1.0f + ((float)(raw - 100) / 130.0f) * 1.0f;
    } else if (raw <= 1000) {
        // 230 až 1000 -> 2.0 až 3.0 cm
        distCm = 2.0f + ((float)(raw - 230) / 770.0f) * 1.0f;
    } else if (raw <= 2300) {
        // 1000 až 2300 -> 3.0 až 4.0 cm
        distCm = 3.0f + ((float)(raw - 1000) / 1300.0f) * 1.0f;
    } else if (raw <= 3150) {
        // 2300 až 3150 -> 4.0 až 5.0 cm
        distCm = 4.0f + ((float)(raw - 2300) / 850.0f) * 1.0f;
    } else if (raw <= 3550) {
        // 3150 až 3550 -> 5.0 až 6.0 cm
        distCm = 5.0f + ((float)(raw - 3150) / 400.0f) * 1.0f;
    } else if (raw <= 3730) {
        // 3550 až 3730 -> 6.0 až 7.0 cm
        distCm = 6.0f + ((float)(raw - 3550) / 180.0f) * 1.0f;
    } else if (raw <= 3850) {
        // 3730 až 3850 -> 7.0 až 8.0 cm
        distCm = 7.0f + ((float)(raw - 3730) / 120.0f) * 1.0f;
    } else if (raw <= 4040) {
        // 3850 až 4040 -> 8.0 až 9.0 cm
        distCm = 8.0f + ((float)(raw - 3850) / 190.0f) * 1.0f;
    } else {
        // > 4040 (např. 4095) -> mimo dosah / Out of range (jako u laseru > 8000)
        distCm = -1.0f;
    }

    globalState.updateIRDistance(distCm);
#endif
}

// Digitální IR senzor překážek (IR2 - GPIO 38)
void SensorManager::readIRObstacle() {
#ifdef ENABLE_IR_SENSORS
    bool obstacle = (digitalRead(PIN_IR2) == LOW); // LOW = detekována překážka
    globalState.updateIRObstacle(obstacle);
#endif
}

// Analogové fotorezistory
void SensorManager::readPhotoresistors() {
#ifdef ENABLE_PHOTORESISTORS
    uint16_t p1 = analogRead(PIN_PHOTO1);
    uint16_t p2 = analogRead(PIN_PHOTO2);
    globalState.updatePhotoresistors(p1, p2);
#endif
}

// Přečtení fyzického pinu horního tlačítka (PIN_BTN1)
bool SensorManager::readTopButtonRaw() {
#ifdef ENABLE_BUTTONS
    bool isPressed = (digitalRead(PIN_BTN1) == LOW); // PULLUP -> LOW = stisknuto
    globalState.updateTopButton(isPressed);
    return isPressed;
#else
    return false;
#endif
}

// Barevný senzor TCS34725
void SensorManager::readColorSensor() {
#ifdef ENABLE_TCS34725
    float r = 0, g = 0, b = 0;
    tcs.getRGB(&r, &g, &b);
    globalState.updateColor((uint16_t)r, (uint16_t)g, (uint16_t)b);
#endif
}

// =============================================================================
// KALIBRACE GYROSKOPU LSM6DS3 (odstranění offsetu/šumu v klidu + nulování gravitačního náklonu)
// =============================================================================
void SensorManager::calibrateIMU() {
#ifdef ENABLE_LSM6DS3
    Serial.println("\n[LSM6DS3] Zahajuji kalibraci IMU... Drzte kufr v klidu (1.5 sekundy).");
    delay(200);
    float sumGx = 0.0f, sumGy = 0.0f, sumGz = 0.0f;
    float sumAx = 0.0f, sumAy = 0.0f, sumAz = 0.0f;
    const int numSamples = 150;

    for (int i = 0; i < numSamples; i++) {
        sensors_event_t accel, gyro, temp;
        lsm6ds3.getEvent(&accel, &gyro, &temp);
        // gyro.gyro.* je v rad/s -> převod na deg/s pro kalibraci v dps
        sumGx += gyro.gyro.x * (float)RAD_TO_DEG;
        sumGy += gyro.gyro.y * (float)RAD_TO_DEG;
        sumGz += gyro.gyro.z * (float)RAD_TO_DEG;
        sumAx += accel.acceleration.x / 9.80665f;
        sumAy += accel.acceleration.y / 9.80665f;
        sumAz += accel.acceleration.z / 9.80665f;
        delay(10);
    }

    gyroBiasX = sumGx / (float)numSamples;
    gyroBiasY = sumGy / (float)numSamples;
    gyroBiasZ = sumGz / (float)numSamples;

    float initAx = sumAx / (float)numSamples;
    float initAy = sumAy / (float)numSamples;
    float initAz = sumAz / (float)numSamples;

    // Počáteční klidový sklon víka vůči gravitaci (referenční nula = 0.0°)
    accelInitAngleX = atan2f(initAz, -initAy) * (float)RAD_TO_DEG;
    accelInitAngleZ = atan2f(initAx, -initAy) * (float)RAD_TO_DEG;

    // Počáteční úhly: relativní natočení od startu je přesně 0.0°
    imuAngleX = 0.0f;
    imuAngleY = 0.0f;
    imuAngleZ = 0.0f;
    lastGx = 0.0f;
    lastGy = 0.0f;
    lastGz = 0.0f;
    lastImuTimeUs = micros();
    imuCalibrated = true;

    Serial.printf("[LSM6DS3] Kalibrace hotova!\n");
    Serial.printf("  Gyro Bias (deg/s):  X=%.2f | Y=%.2f | Z=%.2f\n", gyroBiasX, gyroBiasY, gyroBiasZ);
    Serial.printf("  Klidovy sklon (deg): X=%.1f° | Z=%.1f°\n\n", accelInitAngleX, accelInitAngleZ);
#endif
}

void SensorManager::resetIMUAngles(float x, float y, float z) {
#ifdef ENABLE_LSM6DS3
    sensors_event_t accel, gyro, temp;
    lsm6ds3.getEvent(&accel, &gyro, &temp);
    float ax = accel.acceleration.x / 9.80665f;
    float ay = accel.acceleration.y / 9.80665f;
    float az = accel.acceleration.z / 9.80665f;

    accelInitAngleX = (atan2f(az, -ay) * (float)RAD_TO_DEG) - x;
    accelInitAngleZ = (atan2f(ax, -ay) * (float)RAD_TO_DEG) - z;

    imuAngleX = x;
    imuAngleY = y;
    imuAngleZ = z;
    lastGx = 0.0f;
    lastGy = 0.0f;
    lastGz = 0.0f;
    lastImuTimeUs = micros();
#endif
}

// Čtení a komplementární filtr s gravitační korekcí pro svislý horní panel
void SensorManager::readIMU() {
#ifdef ENABLE_LSM6DS3
    if (!imuCalibrated) {
        calibrateIMU();
        return;
    }

    // 1. Přesný časový krok dt v sekundách z mikrosekund procesoru
    unsigned long nowMicros = micros();
    float dt = (float)(nowMicros - lastImuTimeUs) / 1000000.0f;
    lastImuTimeUs = nowMicros;

    // Ochrana před velkým skokem po blokující operaci (např. připojování Wi-Fi)
    if (dt <= 0.0f || dt > 0.15f) {
        lastGx = 0.0f;
        lastGy = 0.0f;
        lastGz = 0.0f;
        return;
    }

    // 2. Načtení dat ze senzoru LSM6DS3
    sensors_event_t accel, gyro, temp;
    lsm6ds3.getEvent(&accel, &gyro, &temp);

    // 3. Přepočet úhlové rychlosti z rad/s na deg/s (stupně za sekundu)
    float gx = (gyro.gyro.x * (float)RAD_TO_DEG) - gyroBiasX;
    float gy = (gyro.gyro.y * (float)RAD_TO_DEG) - gyroBiasY;
    float gz = (gyro.gyro.z * (float)RAD_TO_DEG) - gyroBiasZ;

    // 4. Jemný klidový filtr (0.20 deg/s) - zamezí driftu na stole,
    //    ale zachytí i ten nejpomalejší pohyb ruky
    const float STILL_THRESHOLD = 0.20f; // stupňů za sekundu
    if (fabsf(gx) < STILL_THRESHOLD) gx = 0.0f;
    if (fabsf(gy) < STILL_THRESHOLD) gy = 0.0f;
    if (fabsf(gz) < STILL_THRESHOLD) gz = 0.0f;

    // 5. Akcelerace v násobku gravitačního zrychlení [g]
    float ax_g = accel.acceleration.x / 9.80665f;
    float ay_g = accel.acceleration.y / 9.80665f;
    float az_g = accel.acceleration.z / 9.80665f;

    // Celkové zrychlení pro detekci klidu vs dynamického rázu
    float totalG = sqrtf(ax_g * ax_g + ay_g * ay_g + az_g * az_g);

    // 6. Komplementární filtr:
    // Pokud je celkové zrychlení blízké 1g (klidný nebo plynulý pohyb),
    // využijeme gravitační vektor k eliminaci driftu a zaručení návratu přesně na 0.0°!
    if (totalG > 0.70f && totalG < 1.30f) {
        // Skutečný fyzický sklon z akcelerometru (vztažený k referenční nule)
        float accelAngleX = (atan2f(az_g, -ay_g) * (float)RAD_TO_DEG) - accelInitAngleX;
        float accelAngleZ = (atan2f(ax_g, -ay_g) * (float)RAD_TO_DEG) - accelInitAngleZ;

        // Váha: 98% rychlé gyro, 2% stálý akcelerometr (nuluje drift, drží nulu při zavření/otevření)
        const float alpha = 0.98f;
        imuAngleX = alpha * (imuAngleX + 0.5f * (gx + lastGx) * dt) + (1.0f - alpha) * accelAngleX;
        imuAngleZ = alpha * (imuAngleZ + 0.5f * (gz + lastGz) * dt) + (1.0f - alpha) * accelAngleZ;
    } else {
        // Při prudkém rázu / pohybu se spoléháme čistě na gyroskop
        imuAngleX += 0.5f * (gx + lastGx) * dt;
        imuAngleZ += 0.5f * (gz + lastGz) * dt;
    }

    // Osa Y (rotace kolem svislé osy kufru - točna na stole) - čistá numerická integrace gyroskopu
    imuAngleY += 0.5f * (gy + lastGy) * dt;

    lastGx = gx;
    lastGy = gy;
    lastGz = gz;

    // 7. Detekce drbnutí / nárazu (přes hardwarový pin INT1, přerušení nebo přetížení)
    static unsigned long lastShockTime = 0;
    static float peakShockG = 1.0f;
    bool isShock = false;

    #ifdef PIN_IMU_INT
    bool intPinHigh = (digitalRead(PIN_IMU_INT) == HIGH);
    #else
    bool intPinHigh = false;
    #endif

    if (g_imuHwInterruptFired || intPinHigh || (totalG > 1.25f)) {
        g_imuHwInterruptFired = false;
        lastShockTime = millis();
        if (totalG > peakShockG) peakShockG = totalG;
    }

    if (millis() - lastShockTime < 1000) {
        isShock = true;
    } else {
        peakShockG = totalG;
    }

    // Uložíme do sdíleného SystemState (přístupného pro UI displej, web i telemetrii)
    globalState.updateIMU(ax_g, ay_g, az_g, imuAngleX, imuAngleY, imuAngleZ, isShock, peakShockG);
#endif
}

// Hromadné přečtení všech senzorů
void SensorManager::updateAllSensors() {
    readDHT();
    readUltrasonic();
    readVL53L0X();
    readIRDistance();
    readIRObstacle();
    readPhotoresistors();
    readTopButtonRaw();
    readColorSensor();
    readIMU();
}

// =============================================================================
// 2. OVLÁDÁNÍ VÝSTUPŮ (OUTPUTS) S AUTOMATICKÝM ZÁPISEM DO SYSTEMSTATE
// =============================================================================

// 3x LED diody
void SensorManager::setLeds(bool l1, bool l2, bool l3) {
#ifdef ENABLE_LEDS
    digitalWrite(PIN_LED1, l1 ? HIGH : LOW);
    digitalWrite(PIN_LED2, l2 ? HIGH : LOW);
    digitalWrite(PIN_LED3, l3 ? HIGH : LOW);
#endif
    globalState.updateLeds(l1, l2, l3); // Uloží stav do SensorData
}

void SensorManager::setLed1(bool on) {
    SensorData current = globalState.getSensorData();
    setLeds(on, current.led_ult, current.led_laser);
}

void SensorManager::setLed2(bool on) {
    SensorData current = globalState.getSensorData();
    setLeds(current.led_ir, on, current.led_laser);
}

void SensorManager::setLed3(bool on) {
    SensorData current = globalState.getSensorData();
    setLeds(current.led_ir, current.led_ult, on);
}

void SensorManager::setColorSensorLed(bool on) {
#if defined(PIN_TCS_LED) && (PIN_TCS_LED >= 0)
    // Pokud zapínáme, nastavíme výchozí bezpečný jas (max 180)
    uint8_t duty = on ? 100 : 0;
    ledcWrite(LEDC_CHAN_TCS_LED, duty);
#endif
}

void SensorManager::setColorSensorLedBrightness(uint8_t brightness) {
#if defined(PIN_TCS_LED) && (PIN_TCS_LED >= 0)
    // Bezpečnostní limit: nikdy nepřekročit TCS_LED_MAX_BRIGHT (180)
    if (brightness > TCS_LED_MAX_BRIGHT) {
        brightness = TCS_LED_MAX_BRIGHT;
    }
    ledcWrite(LEDC_CHAN_TCS_LED, brightness);
#endif
}

// 8-LED WS2812B RGB pásek
void SensorManager::setLedStrip(const uint32_t leds[8], uint8_t brightness) {
#ifdef ENABLE_WS2812B
    strip.setBrightness(brightness);
    for (int i = 0; i < 8; i++) {
        strip.setPixelColor(i, leds[i]);
    }
    strip.show();
#endif
    globalState.updateLedStripTop(leds, brightness); // Uloží stav do SensorData
}

void SensorManager::setLedStripColor(uint32_t color, uint8_t brightness) {
    uint32_t leds[8];
    for (int i = 0; i < 8; i++) {
        leds[i] = color;
    }
    setLedStrip(leds, brightness);
}

void SensorManager::setLedStripPixel(uint8_t index, uint32_t color) {
    if (index >= 8) return;
#ifdef ENABLE_WS2812B
    strip.setPixelColor(index, color);
    strip.show();
#endif
    globalState.updateLedStripTopLed(index, color); // Uloží stav do SensorData
}

void SensorManager::setBuiltinRgb(uint8_t r, uint8_t g, uint8_t b) {
#ifdef ENABLE_WS2812B
    builtinPixel.setPixelColor(0, builtinPixel.Color(r, g, b));
    builtinPixel.show();
#endif
}

// =============================================================================
// Bzučák (LEDC PWM řízení hlasitosti, tónů a neblokujících herních melodií)
// =============================================================================

#ifdef ENABLE_BUZZER
static inline void forceBuzzerPinSilent() {
    pinMode(PIN_BUZZER, OUTPUT);
    digitalWrite(PIN_BUZZER, BUZZER_SILENT_LEVEL);
}

struct BuzzerHwLock {
    SemaphoreHandle_t mtx;
    bool locked = false;
    explicit BuzzerHwLock(SemaphoreHandle_t m) : mtx(m) {
        if (mtx != nullptr) {
            locked = (xSemaphoreTake(mtx, portMAX_DELAY) == pdTRUE);
        }
    }
    ~BuzzerHwLock() {
        if (locked) {
            xSemaphoreGive(mtx);
        }
    }
};
#endif

void SensorManager::initBuzzer() {
#ifdef ENABLE_BUZZER
    if (buzzerInitialized) return;

    // Nejprve nastavíme klidovou úroveň TICHO (HIGH) a LEDC necháme odpojené do prvního tónu
    forceBuzzerPinSilent();

    if (buzzerHwMutex == nullptr) {
        buzzerHwMutex = xSemaphoreCreateMutex();
    }

    currentBuzzerLedcFreq = BUZZER_PWM_CARRIER_HZ;
    ledcSetup(LEDC_CHAN_BUZZER, currentBuzzerLedcFreq, BUZZER_LEDC_RES);
    buzzerAttached = false;

    if (buzzerTimer == nullptr) {
        esp_timer_create_args_t timerArgs = {};
        timerArgs.callback = &SensorManager::buzzerTimerCallback;
        timerArgs.arg = this;
        timerArgs.dispatch_method = ESP_TIMER_TASK;
        timerArgs.name = "buzzer_melody";
        esp_timer_create(&timerArgs, &buzzerTimer);
    }

    buzzerSlept = false;
    buzzerInitialized = true;
#endif
}

void SensorManager::applyBuzzerHardware(bool active, uint16_t freq, uint8_t volume, BuzzerDriveMode mode) {
#ifdef ENABLE_BUZZER
    if (!buzzerInitialized) {
        initBuzzer();
    }
    if (buzzerSlept) return;

    constexpr uint32_t maxDuty = (1U << BUZZER_LEDC_RES) - 1U; // 1023
    constexpr uint32_t fullScale = (1U << BUZZER_LEDC_RES);    // 1024

    if (!active || volume == 0 || (mode == BUZZER_MODE_TONE && freq == 0)) {
        if (buzzerAttached) {
            // Před odpojením LEDC zapsat do GPIO registru klidovou úroveň, aby pin při přepnutí nekmitl
            digitalWrite(PIN_BUZZER, BUZZER_SILENT_LEVEL);
            ledc_stop(LEDC_LOW_SPEED_MODE,
                      static_cast<ledc_channel_t>(LEDC_CHAN_BUZZER % 8U),
                      (BUZZER_SILENT_LEVEL == HIGH) ? 1U : 0U);
            ledcDetachPin(PIN_BUZZER);
            buzzerAttached = false;
        }
        forceBuzzerPinSilent();
        return;
    }

    uint32_t targetFreq = (mode == BUZZER_MODE_PWM)
        ? BUZZER_PWM_CARRIER_HZ
        : constrain((uint32_t)freq, 40UL, 25000UL);

    if (targetFreq != currentBuzzerLedcFreq) {
        uint32_t applied = ledcChangeFrequency(LEDC_CHAN_BUZZER, targetFreq, BUZZER_LEDC_RES);
        if (applied > 0) {
            currentBuzzerLedcFreq = targetFreq;
        }
    }

    uint8_t vol = (volume > 100) ? 100 : volume;
    // Pro tónový režim má maximální hlasitost 50% střídu (čistý obdélník), pro PWM režim až 100% (trvalé sepnutí)
    uint32_t maxActiveTicks = (mode == BUZZER_MODE_PWM) ? fullScale : (fullScale / 2U);

    // Kvadratická křivka střídy lépe odpovídá logaritmické citlivosti sluchu
    uint32_t activeTicks = ((uint32_t)vol * (uint32_t)vol * maxActiveTicks) / 10000UL;
    if (activeTicks == 0) activeTicks = 1U;
    if (activeTicks > fullScale) activeTicks = fullScale;

    uint32_t duty;
    if (BUZZER_SILENT_LEVEL == HIGH) {
        duty = (activeTicks >= fullScale) ? 0U : (fullScale - activeTicks);
        if (duty >= maxDuty) duty = maxDuty - 1U; // Zabrání ledcWrite() převést 1023 na 1024 (ticho)
    } else {
        duty = activeTicks;
        if (duty == 0) duty = 1U;
        if (duty > maxDuty) duty = maxDuty;
    }

    if (!buzzerAttached) {
        // Atomické připojení kanálu s cílovým duty (ledcAttachPin by četl výchozí duty=0 -> trvalý tón)
        ledc_channel_config_t chCfg = {};
        chCfg.gpio_num = PIN_BUZZER;
        chCfg.speed_mode = LEDC_LOW_SPEED_MODE;
        chCfg.channel = static_cast<ledc_channel_t>(LEDC_CHAN_BUZZER % 8U);
        chCfg.intr_type = LEDC_INTR_DISABLE;
        chCfg.timer_sel = static_cast<ledc_timer_t>((LEDC_CHAN_BUZZER / 2U) % 4U);
        chCfg.duty = duty;
        chCfg.hpoint = 0;
        ledc_channel_config(&chCfg);
        buzzerAttached = true;
    } else {
        ledcWrite(LEDC_CHAN_BUZZER, duty);
    }
#else
    (void)active; (void)freq; (void)volume; (void)mode;
#endif
}

void SensorManager::setBuzzerVolume(uint8_t volume) {
    uint8_t v = (volume > 100) ? 100 : volume;
    portENTER_CRITICAL(&buzzerMux);
    buzzerVolume = v;
    portEXIT_CRITICAL(&buzzerMux);
    globalState.updateBuzzer(globalState.getSensorData().buzzerActive,
                             globalState.getSensorData().buzzerFreq, v);
}

void SensorManager::stopBuzzer() {
#ifdef ENABLE_BUZZER
    if (!buzzerInitialized) {
        initBuzzer();
    }
    BuzzerHwLock lock(buzzerHwMutex);
#endif
    if (buzzerTimer != nullptr) {
        esp_timer_stop(buzzerTimer);
    }
    portENTER_CRITICAL(&buzzerMux);
    melodyPlaying = false;
    melodyInGap = false;
    melodyLen = 0;
    melodyIdx = 0;
    uint8_t curVol = buzzerVolume;
    BuzzerDriveMode curMode = buzzerDriveMode;
    portEXIT_CRITICAL(&buzzerMux);

    applyBuzzerHardware(false, 0, curVol, curMode);
    globalState.updateBuzzer(false, 0, curVol);
}

bool SensorManager::isBuzzerPlaying() const {
    return melodyPlaying;
}

void SensorManager::setBuzzer(bool active, uint16_t freq) {
    setBuzzerEx(active, freq, buzzerVolume, buzzerDriveMode);
}

void SensorManager::setBuzzerEx(bool active, uint16_t freq, uint8_t volume, BuzzerDriveMode mode) {
#ifdef ENABLE_BUZZER
    if (!buzzerInitialized) {
        initBuzzer();
    }
    BuzzerHwLock lock(buzzerHwMutex);
#endif
    if (buzzerTimer != nullptr) {
        esp_timer_stop(buzzerTimer);
    }
    uint8_t v = (volume > 100) ? 100 : volume;
    portENTER_CRITICAL(&buzzerMux);
    melodyPlaying = false;
    melodyInGap = false;
    melodyLen = 0;
    portEXIT_CRITICAL(&buzzerMux);

    applyBuzzerHardware(active, freq, v, mode);
    globalState.updateBuzzer(active, active ? freq : 0, v);
}

void SensorManager::beep(uint16_t freq, uint32_t durationMs) {
    beep(freq, durationMs, buzzerVolume, buzzerDriveMode);
}

void SensorManager::beep(uint16_t freq, uint32_t durationMs, uint8_t volume, BuzzerDriveMode mode) {
    if (durationMs == 0) return;
    uint16_t dur = (durationMs > 60000UL) ? 60000U : (uint16_t)durationMs;
    BuzzerNote single = { freq, dur, 0 };
    playMelody(&single, 1, volume, mode);
}

void SensorManager::playMelody(const BuzzerNote* notes, uint8_t count, uint8_t volume, BuzzerDriveMode mode) {
#ifdef ENABLE_BUZZER
    if (notes == nullptr || count == 0) return;
    if (!buzzerInitialized) {
        initBuzzer();
    }
    BuzzerHwLock lock(buzzerHwMutex);
    if (buzzerSlept) return;

    if (buzzerTimer != nullptr) {
        esp_timer_stop(buzzerTimer);
    }

    uint8_t n = (count > BUZZER_MAX_MELODY_NOTES) ? BUZZER_MAX_MELODY_NOTES : count;
    uint8_t targetVol = (volume <= 100) ? volume : buzzerVolume;

    portENTER_CRITICAL(&buzzerMux);
    for (uint8_t i = 0; i < n; i++) {
        melodyQueue[i] = notes[i];
    }
    melodyLen = n;
    melodyIdx = 0;
    melodyInGap = false;
    melodyPlaying = true;
    activeMelodyVol = targetVol;
    activeMelodyMode = mode;
    portEXIT_CRITICAL(&buzzerMux);

    startNextMelodyStep();
#else
    (void)notes; (void)count; (void)volume; (void)mode;
#endif
}

void SensorManager::startNextMelodyStep() {
    bool shouldPlay = false;
    uint16_t freq = 0;
    uint16_t durMs = 0;
    uint8_t vol = 0;
    BuzzerDriveMode mode = BUZZER_MODE_TONE;

    portENTER_CRITICAL(&buzzerMux);
    if (melodyPlaying && melodyIdx < melodyLen) {
        shouldPlay = true;
        freq = melodyQueue[melodyIdx].freq;
        durMs = melodyQueue[melodyIdx].durationMs;
        if (durMs == 0) durMs = 1;
        vol = activeMelodyVol;
        mode = activeMelodyMode;
    } else {
        melodyPlaying = false;
        vol = buzzerVolume;
        mode = buzzerDriveMode;
    }
    portEXIT_CRITICAL(&buzzerMux);

    if (!shouldPlay) {
        applyBuzzerHardware(false, 0, vol, mode);
        globalState.updateBuzzer(false, 0, vol);
        return;
    }

    bool activeNote = (vol > 0) && (mode == BUZZER_MODE_PWM || freq > 0);
    applyBuzzerHardware(activeNote, freq, vol, mode);
    globalState.updateBuzzer(activeNote, activeNote ? freq : 0, vol);

    if (buzzerTimer != nullptr) {
        esp_timer_stop(buzzerTimer);
        esp_timer_start_once(buzzerTimer, (uint64_t)durMs * 1000ULL);
    }
}

void SensorManager::buzzerTimerCallback(void* arg) {
    SensorManager* self = static_cast<SensorManager*>(arg);
    if (self == nullptr) return;

#ifdef ENABLE_BUZZER
    BuzzerHwLock lock(self->buzzerHwMutex);
#endif
    // Pokud jiný task stihl před naším zámkem spustit novou melodii, tento starý callback ignorujeme
    if (self->buzzerTimer != nullptr && esp_timer_is_active(self->buzzerTimer)) {
        return;
    }

    enum NextAction { ACTION_NONE, ACTION_STOP, ACTION_GAP, ACTION_NEXT_NOTE };
    NextAction action = ACTION_NONE;
    uint16_t gapMs = 0;
    uint8_t vol = 0;
    BuzzerDriveMode mode = BUZZER_MODE_TONE;

    portENTER_CRITICAL(&self->buzzerMux);
    if (self->melodyPlaying && self->melodyIdx < self->melodyLen) {
        vol = self->activeMelodyVol;
        mode = self->activeMelodyMode;
        if (!self->melodyInGap) {
            uint16_t pMs = self->melodyQueue[self->melodyIdx].pauseMs;
            if (pMs > 0 && (self->melodyIdx + 1) < self->melodyLen) {
                self->melodyInGap = true;
                gapMs = pMs;
                action = ACTION_GAP;
            } else {
                self->melodyIdx++;
                if (self->melodyIdx < self->melodyLen) {
                    action = ACTION_NEXT_NOTE;
                } else {
                    self->melodyPlaying = false;
                    action = ACTION_STOP;
                }
            }
        } else {
            self->melodyInGap = false;
            self->melodyIdx++;
            if (self->melodyIdx < self->melodyLen) {
                action = ACTION_NEXT_NOTE;
            } else {
                self->melodyPlaying = false;
                action = ACTION_STOP;
            }
        }
    } else if (self->melodyPlaying) {
        self->melodyPlaying = false;
        vol = self->buzzerVolume;
        mode = self->buzzerDriveMode;
        action = ACTION_STOP;
    }
    portEXIT_CRITICAL(&self->buzzerMux);

    if (action == ACTION_GAP) {
        self->applyBuzzerHardware(false, 0, vol, mode);
        globalState.updateBuzzer(false, 0, vol);
        if (self->buzzerTimer != nullptr) {
            esp_timer_stop(self->buzzerTimer);
            esp_timer_start_once(self->buzzerTimer, (uint64_t)gapMs * 1000ULL);
        }
    } else if (action == ACTION_NEXT_NOTE) {
        self->startNextMelodyStep();
    } else if (action == ACTION_STOP) {
        self->applyBuzzerHardware(false, 0, vol, mode);
        globalState.updateBuzzer(false, 0, vol);
    }
}

template <size_t N>
static inline void playPresetNotes(SensorManager* mgr, const BuzzerNote (&notes)[N], uint8_t volume, BuzzerDriveMode mode) {
    mgr->playMelody(notes, static_cast<uint8_t>(N), volume, mode);
}

void SensorManager::playScoreSound() {
    // Flappy Bird bod (jasný retro arpeggio trojzvuk)
    static const BuzzerNote kScoreNotes[] = {
        { 1047, 55, 20 }, // C6
        { 1319, 55, 20 }, // E6
        { 1568, 95, 0  }  // G6
    };
    playPresetNotes(this, kScoreNotes, buzzerVolume, buzzerDriveMode);
}

void SensorManager::playSnakeEatSound() {
    // Rychlé staccato pípnutí ve stylu Nokia 3310 Snake II
    static const BuzzerNote kSnakeEatNotes[] = {
        { 988,  35, 10 }, // B5
        { 1480, 65, 0  }  // F#6
    };
    playPresetNotes(this, kSnakeEatNotes, buzzerVolume, buzzerDriveMode);
}

void SensorManager::playTetrisLineSound(uint8_t lines) {
    // Smazání řady v Tetrisu (výraznější 8-bit fanfára při 4 řadách najednou)
    if (lines >= 4) {
        static const BuzzerNote kTetrisFourNotes[] = {
            { 1319, 55, 12 }, // E6
            { 988,  40, 12 }, // B5
            { 1047, 40, 12 }, // C6
            { 1319, 55, 12 }, // E6
            { 1568, 55, 12 }, // G6
            { 2093, 155, 0 }  // C7
        };
        playPresetNotes(this, kTetrisFourNotes, buzzerVolume, buzzerDriveMode);
        return;
    }

    static const BuzzerNote kTetrisLineNotes[] = {
        { 1047, 45, 12 }, // C6
        { 1319, 45, 12 }, // E6
        { 1568, 45, 12 }, // G6
        { 2093, 115, 0 }  // C7
    };
    playPresetNotes(this, kTetrisLineNotes, buzzerVolume, buzzerDriveMode);
}

void SensorManager::playGameStartSound() {
    // Krátká vzestupná znělka při ručním restartu / novém začátku hry
    static const BuzzerNote kGameStartNotes[] = {
        { 784,  45, 15 }, // G5
        { 1047, 45, 15 }, // C6
        { 1568, 90, 0  }  // G6
    };
    playPresetNotes(this, kGameStartNotes, buzzerVolume, buzzerDriveMode);
}

void SensorManager::playGameOverSound() {
    static const BuzzerNote kGameOverNotes[] = {
        { 659, 115, 35 }, // E5
        { 587, 115, 35 }, // D5
        { 523, 125, 35 }, // C5
        { 392, 320, 0  }  // G4
    };
    playPresetNotes(this, kGameOverNotes, buzzerVolume, buzzerDriveMode);
}

void SensorManager::playHighScoreResetSound() {
    // Odlišené neutrální potvrzení při vynulování rekordu
    static const BuzzerNote kResetHsNotes[] = {
        { 1047, 50, 25 }, // C6
        { 587,  95, 0  }  // D5
    };
    playPresetNotes(this, kResetHsNotes, buzzerVolume, buzzerDriveMode);
}

void SensorManager::playMotionAlertSound() {
    // Jednorázové výstražné pípnutí Wi-Fi CSI radaru při přechodu z klidu do pohybu
    static const BuzzerNote kMotionAlertNotes[] = {
        { 2400, 65, 45 },
        { 2400, 100, 0 }
    };
    playPresetNotes(this, kMotionAlertNotes, buzzerVolume, buzzerDriveMode);
}

void SensorManager::prepareBuzzerForSleep() {
#ifdef ENABLE_BUZZER
    stopBuzzer();
    BuzzerHwLock lock(buzzerHwMutex);
    if (buzzerTimer != nullptr) {
        esp_timer_stop(buzzerTimer);
    }
    portENTER_CRITICAL(&buzzerMux);
    melodyPlaying = false;
    melodyInGap = false;
    melodyLen = 0;
    melodyIdx = 0;
    portEXIT_CRITICAL(&buzzerMux);
    applyBuzzerHardware(false, 0, 0, buzzerDriveMode);
    buzzerSlept = true;
    forceBuzzerPinSilent();
    gpio_hold_en((gpio_num_t)PIN_BUZZER);
#endif
}

void SensorManager::restoreBuzzerAfterSleep() {
#ifdef ENABLE_BUZZER
    gpio_hold_dis((gpio_num_t)PIN_BUZZER);
    if (!buzzerInitialized) {
        initBuzzer();
        return;
    }
    BuzzerHwLock lock(buzzerHwMutex);
    forceBuzzerPinSilent();
    buzzerAttached = false;
    buzzerSlept = false;
#endif
}

// Sedmisegmentový displej přes posuvný registr 74HC595
void SensorManager::set7Segment(int value) {
#ifdef ENABLE_74HC595
    static const byte segDigits[] = {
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
    digitalWrite(PIN_SEG_LATCH, LOW);

    if (value <= 0) {
        // Zobrazit "---" při hodnotě mimo rozsah / neplatném měření
        set7SegmentText("---");
        globalState.update7Segment(value);
        return;
    } else {

        int cislo = value;
        int poz_tecky = -1;

        if(cislo >= 1000 && value <= 9999){
            poz_tecky = 2;
            cislo = cislo /10; 
        }else if(cislo >= 10000){
            poz_tecky = 1;
            cislo = cislo /100; 
        }


        long temp = cislo;
        for (int i = 0; i < SEG_NUM_DIGITS; i++) {
            int digit = temp % 10;
            byte pattern = (digit >= 0 && digit <= 9) ? segDigits[digit] : 0x00;

            // Zhasínání úvodních nul (např. místo 005 zobrazíme "  5")
            if (temp == 0 && i > 0 && value != 0) {
                pattern = 0x00;
            }
            if (value == 0 && i == 0) {
                pattern = segDigits[0];
            }
            if (i == poz_tecky) {
                pattern |= 0x80; // zapne desetinnou tečku DP
            }

            if (SEG_COMMON_ANODE) pattern = ~pattern;
            shiftOut(PIN_SEG_DATA, PIN_SEG_CLK, MSBFIRST, pattern);
            temp /= 10;
        }
    }
    digitalWrite(PIN_SEG_LATCH, HIGH);
#endif
    globalState.update7Segment(value); // Uloží číslo do SensorData
}

void SensorManager::set7SegmentText(const char* text) {
#ifdef ENABLE_74HC595
    byte patterns[SEG_NUM_DIGITS] = {0};
    int len = text ? strlen(text) : 0;

    for (int i = 0; i < SEG_NUM_DIGITS; i++) {
        char c = (i < len) ? text[len - 1 - i] : ' ';
        byte pat = 0x00;
        switch (c) {
            case 'g': case 'G': pat = 0x6F; break; // Malé g (a, b, c, d, f, g) - liší se od 6
            case 'L': case 'l': pat = 0x38; break; // L (d, e, f)
            case 'O': case 'o': case '0': pat = 0x3F; break; // O
            case 'Y': case 'y': pat = 0x6E; break; // Y (b, c, d, f, g)
            case 'E': case 'e': pat = 0x79; break; // E (a, d, e, f, g)
            case 'S': case 's': pat = 0x6D; break; // S (a, c, d, f, g)
            case '-': pat = 0x40; break;
            case ' ': pat = 0x00; break;
            default:  pat = 0x00; break;
        }
        patterns[i] = pat;
    }

    digitalWrite(PIN_SEG_LATCH, LOW);
    for (int i = 0; i < SEG_NUM_DIGITS; i++) {
        byte p = patterns[i];
        if (SEG_COMMON_ANODE) p = ~p;
        shiftOut(PIN_SEG_DATA, PIN_SEG_CLK, MSBFIRST, p);
    }
    digitalWrite(PIN_SEG_LATCH, HIGH);
#endif
}

// I2C LCD 1602 (bez mazání mezerami a se zapamatováním obsahu proti problikávání)
static char s_lastLcdLine1[17] = {0};
static char s_lastLcdLine2[17] = {0};
static bool s_lcdLine1Valid = false;
static bool s_lcdLine2Valid = false;

static void formatLcdLine16(const char* src, char dst[17]) {
    size_t i = 0;
    if (src) {
        while (i < 16 && src[i] != '\0') {
            dst[i] = src[i];
            i++;
        }
    }
    while (i < 16) {
        dst[i++] = ' ';
    }
    dst[16] = '\0';
}

void SensorManager::writeLCD1602(const char* line1, const char* line2) {
#ifdef ENABLE_LCD1602
    char buf[17];
    if (line1) {
        formatLcdLine16(line1, buf);
        if (!s_lcdLine1Valid || strcmp(buf, s_lastLcdLine1) != 0) {
            lcd.setCursor(0, 0);
            lcd.print(buf);
            memcpy(s_lastLcdLine1, buf, sizeof(buf));
            s_lcdLine1Valid = true;
        }
    }
    if (line2) {
        formatLcdLine16(line2, buf);
        if (!s_lcdLine2Valid || strcmp(buf, s_lastLcdLine2) != 0) {
            lcd.setCursor(0, 1);
            lcd.print(buf);
            memcpy(s_lastLcdLine2, buf, sizeof(buf));
            s_lcdLine2Valid = true;
        }
    }
#else
    (void)line1;
    (void)line2;
#endif
}

void SensorManager::writeLCD1602(const String& line1, const String& line2) {
    writeLCD1602(line1.c_str(), line2.length() > 0 ? line2.c_str() : nullptr);
}

void SensorManager::setLCDBacklight(bool on) {
#ifdef ENABLE_LCD1602
    if (on) {
        lcd.backlight();
        lcd.display();
        // Po probuzení vynutíme kompletní překreslení obou řádků
        s_lcdLine1Valid = false;
        s_lcdLine2Valid = false;
    } else {
        lcd.noBacklight();
        lcd.noDisplay();
    }
#else
    (void)on;
#endif
}
