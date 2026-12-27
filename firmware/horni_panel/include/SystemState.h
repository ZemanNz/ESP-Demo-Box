#ifndef SYSTEM_STATE_H
#define SYSTEM_STATE_H

#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h> // Knihovna pro Mutexy a Semafory

// ---------------------------------------------------------
// 1. Definice všech možných stavů aplikace (Stavový automat)
// ---------------------------------------------------------
enum AppMode {
    MODE_MAIN = 0,
    MODE_GYRO = 1,
    MODE_DISTANCE = 2,
    MODE_COLOR = 3,
    MODE_LIGHT = 4,
    MODE_LINE_FOLLOWER = 5,
    MODE_SERVOS = 6,
    MODE_GAME_SNAKE = 7,
    MODE_GAME_FLAPPY = 8,
    MODE_GAME_2048 = 9,
    MODE_GAME_TETRIS = 10,
    MODE_WIFI_CONNECT = 11,
    MODE_WIFI_RADAR = 12,
    MODE_DOCS = 13,
    MODE_SLEEP = 14
};

// ---------------------------------------------------------
// 2. Struktura držící aktuální data všech senzorů, tlačítek a výstupů
// ---------------------------------------------------------
struct SensorData {
    // --- Teplota a vlhkost (DHT11 / DHT22) ---
    float temperature;
    float humidity;

    // --- 3x Jednoduché LED diody (Stav zapnuto / vypnuto) ---
    bool led_ult;
    bool led_ir;
    bool led_laser;

    // --- Vzdálenostní senzory ---
    float irDistanceCm;          // Infračervený senzor vzdálenosti
    float ultrasonicDistanceCm;  // HC-SR04 ultrazvuk
    uint16_t laserDistanceMm;    // VL53L0X laser (ToF)

    // --- Gyroskop a Akcelerometr (LSM6DS3) ---
    float accelX, accelY, accelZ;
    float gyroX, gyroY, gyroZ;
    bool  imuShock;      // Detekce drbnutí / otřesu kufru
    float imuShockG;     // Špičková síla otřesu v g

    // --- 2x Analogové fotorezistory ---
    uint16_t photo1;
    uint16_t photo2;

    // --- Tlačítko na horním panelu ---
    bool btnTop;

    // --- Digitální infračervený senzor překážek ---
    bool irObstacle;
    bool irSensor1; // Alias pro zpětnou kompatibilitu

    // --- 8x RGB LED pásek - HORNÍ PANEL (WS2812B) ---
    uint32_t ledStripTop[8];
    uint8_t  ledStripTopBrightness;

    // --- Barevný senzor (TCS34725) ---
    uint16_t colorR, colorG, colorB;
    uint16_t colorClear;

    // --- Bzučák (Stav, frekvence a hlasitost) ---
    bool     buzzerActive;
    uint16_t buzzerFreq;
    uint8_t  buzzerVolume;

    // --- Sedmisegmentový displej (74HC595 hodnota) ---
    int segmentValue;

    // --- Analogový Joystick (X, Y) a stisk ---
    int16_t joyX;
    int16_t joyY;
    bool joyBtn;

    // --- 5x Tlačítka na dolním panelu ---
    bool btnDown[5]; // Index 0..4 (Tlačítka 1 až 5)

    // --- Rotační enkodér (Pozice, změna/delta, stisk) ---
    int32_t encoderPos;
    int16_t encoderDelta;
    bool encoderBtn;

    // --- Potenciometr ---
    uint16_t potentiometer;

    // --- Chytré servo ---
    int16_t smartServoAngle;

    // --- Hloupé (klasické hobby) servo (0-180°) ---
    uint8_t servoAngle;

    // --- 8x RGB LED pásek - DOLNÍ PANEL (WS2812B) ---
    uint32_t ledStripBottom[8];
    uint8_t  ledStripBottomBrightness;

    // --- 0.96" OLED displej - DOLNÍ PANEL (Textové řádky) ---
    char bottomOledLine1[17];
    char bottomOledLine2[17];

    // --- Motor (Rychlost PWM) ---
    int16_t motorSpeed;

    // --- Kontinuální servo (360° servo, rychlost / směr) ---
    int8_t continuousServoSpeed;

    // --- 2x Switche (Páčkové přepínače) ---
    bool switch1;
    bool switch2;

    // --- Wi-Fi Telemetrie & CSI Radar ---
    static constexpr uint8_t MAX_WIFI_STATIONS = 4;
    uint8_t wifiStationsCount;                     // Počet připojených zařízení (0 až 4)
    int8_t  wifiRssi;                              // Síla signálu primárního/nejbližšího telefonu v dBm
    float   wifiDistanceM;                         // Nejkratší / primární vzdálenost v metrech
    int8_t  wifiStationRssi[MAX_WIFI_STATIONS];    // Individuální filtrované RSSI pro každý telefon [dBm]
    float   wifiStationDistM[MAX_WIFI_STATIONS];   // Individuální odhad vzdálenosti pro každý telefon [m]
    bool    wifiStationActive[MAX_WIFI_STATIONS];  // True = slot obsazen aktivně připojeným telefonem
    bool    wifiStationStale[MAX_WIFI_STATIONS];   // True = ze stanice nepřišel čerstvý RX paket (>3.5s)
    bool    wifiCsiCalibrating;                    // Probíhá kalibrace radaru
    uint8_t wifiCsiCalibSecLeft;                   // Zbývající sekundy kalibrace (5.. 1.. 0)
    float   wifiMotionMetric;                      // Živá hodnota pohybu (1.0 = klid, 2.4+ = práh)
    float   wifiThreshold;                         // Prahová úroveň detekce
    bool    wifiMotionDetected;                    // True = překročen práh detekce (poplach)
    bool    wifiCalibRequested;                    // Příznak požadavku na novou CSI kalibraci
    bool    wifiRssi1mCalibrating;                 // Probíhá kalibrace referenčního 1m RSSI
    bool    wifiRssi1mCalibRequested;              // Příznak požadavku na kalibraci 1m RSSI
};

// ---------------------------------------------------------
// 3. Hlavní sdílená třída (Globální Stav)
// ---------------------------------------------------------
class SystemState {
private:
    AppMode currentMode;
    AppMode lastMode;
    int menuCursorIndex;
    bool infoActive;
    uint8_t infoPage;
    int32_t lastProcessedEncoderPos;
    SensorData sensors;
    bool uiNeedsUpdate;
    bool bottomNeedsTx;
    bool wifiSleepPaused;
    SemaphoreHandle_t stateMutex;

    // --- Vzdálené řízení (Wi-Fi Override) vs automatika senzorů ---
    bool isLedOverrideActive;
    uint32_t overrideLedColor;
    uint8_t overrideLedBrightness;
    uint16_t refColorR;
    uint16_t refColorG;
    uint16_t refColorB;
    uint16_t refColorClear;

    bool isServoOverrideActive;
    uint8_t overrideServoAngle;
    int16_t overrideSmartServoAngle;
    int8_t overrideContinuousServo;
    uint16_t refPotentiometer;
    bool refSwitch2;
    int16_t refJoyX;
    int16_t refJoyY;

public:
    SystemState() {
        currentMode = MODE_MAIN;
        lastMode = MODE_MAIN;
        menuCursorIndex = 0;
        infoActive = false;
        infoPage = 0;
        lastProcessedEncoderPos = 0;
        uiNeedsUpdate = true;
        bottomNeedsTx = true;
        wifiSleepPaused = false;
        memset(&sensors, 0, sizeof(SensorData));
        sensors.buzzerVolume = 80;
        stateMutex = xSemaphoreCreateMutex();

        isLedOverrideActive = false;
        overrideLedColor = 0;
        overrideLedBrightness = 60;
        refColorR = 0;
        refColorG = 0;
        refColorB = 0;
        refColorClear = 0;

        isServoOverrideActive = false;
        overrideServoAngle = 90;
        overrideSmartServoAngle = 0;
        overrideContinuousServo = 0;
        refPotentiometer = 0;
        refSwitch2 = false;
        refJoyX = 2048;
        refJoyY = 2048;
    }

    // -----------------------------------------------------
    // Gettery (Čtení dat z jiných vláken)
    // -----------------------------------------------------
    
    AppMode getMode() {
        AppMode mode = MODE_MAIN;
        if (xSemaphoreTake(stateMutex, (TickType_t)10) == pdTRUE) {
            mode = currentMode;
            xSemaphoreGive(stateMutex);
        }
        return mode;
    }

    AppMode getLastMode() {
        AppMode mode = MODE_MAIN;
        if (xSemaphoreTake(stateMutex, (TickType_t)10) == pdTRUE) {
            mode = lastMode;
            xSemaphoreGive(stateMutex);
        }
        return mode;
    }

    bool isInfoActive() {
        bool active = false;
        if (xSemaphoreTake(stateMutex, (TickType_t)10) == pdTRUE) {
            active = infoActive;
            xSemaphoreGive(stateMutex);
        }
        return active;
    }

    uint8_t getInfoPage() {
        uint8_t page = 0;
        if (xSemaphoreTake(stateMutex, (TickType_t)10) == pdTRUE) {
            page = infoPage;
            xSemaphoreGive(stateMutex);
        }
        return page;
    }

    int getMenuCursorIndex() {
        int idx = 0;
        if (xSemaphoreTake(stateMutex, (TickType_t)10) == pdTRUE) {
            idx = menuCursorIndex;
            xSemaphoreGive(stateMutex);
        }
        return idx;
    }

    bool popUiNeedsUpdate() {
        bool needsUpdate = false;
        if (xSemaphoreTake(stateMutex, (TickType_t)10) == pdTRUE) {
            needsUpdate = uiNeedsUpdate;
            uiNeedsUpdate = false;
            xSemaphoreGive(stateMutex);
        }
        return needsUpdate;
    }

    bool popBottomNeedsTx() {
        bool needsUpdate = false;
        if (xSemaphoreTake(stateMutex, (TickType_t)10) == pdTRUE) {
            needsUpdate = bottomNeedsTx;
            bottomNeedsTx = false;
            xSemaphoreGive(stateMutex);
        }
        return needsUpdate;
    }    
    SensorData getSensorData() {
        SensorData dataCopy{};
        if (xSemaphoreTake(stateMutex, (TickType_t)10) == pdTRUE) {
            dataCopy = sensors;
            xSemaphoreGive(stateMutex);
        }
        return dataCopy;
    }

    // -----------------------------------------------------
    // Settery pro stavový automat a menu
    // -----------------------------------------------------

    void setMode(AppMode newMode) {
        if (xSemaphoreTake(stateMutex, (TickType_t)10) == pdTRUE) {
            if (currentMode != MODE_SLEEP) {
                lastMode = currentMode; // Ukládáme jen platný pracovní mód
            }
            currentMode = newMode;
            infoActive = false; // Při změně módu zavřeme případné info
            infoPage = 0;
            uiNeedsUpdate = true;
            bottomNeedsTx = true;
            xSemaphoreGive(stateMutex);
        }
    }

    void setInfoOverlay(bool active) {
        if (xSemaphoreTake(stateMutex, (TickType_t)10) == pdTRUE) {
            infoActive = active;
            if (!active) {
                infoPage = 0;
            } else if (infoPage == 0) {
                infoPage = 1;
            }
            uiNeedsUpdate = true;
            xSemaphoreGive(stateMutex);
        }
    }

    void setInfoPage(uint8_t page) {
        if (xSemaphoreTake(stateMutex, (TickType_t)10) == pdTRUE) {
            infoPage = page;
            infoActive = (page != 0);
            uiNeedsUpdate = true;
            xSemaphoreGive(stateMutex);
        }
    }

    uint8_t cycleInfoPage() {
        uint8_t next = 1;
        if (xSemaphoreTake(stateMutex, (TickType_t)10) == pdTRUE) {
            if (!infoActive || infoPage < 1) {
                next = 1;
            } else if (infoPage == 1) {
                next = 2;
            } else {
                next = 0;
            }
            infoPage = next;
            infoActive = (next != 0);
            uiNeedsUpdate = true;
            xSemaphoreGive(stateMutex);
        }
        return next;
    }

    void prepniInfoOverlay() {
        if (xSemaphoreTake(stateMutex, (TickType_t)10) == pdTRUE) {
            infoActive = !infoActive;
            infoPage = infoActive ? 1 : 0;
            uiNeedsUpdate = true;
            xSemaphoreGive(stateMutex);
        }
    }

    void toggleInfo() {
        prepniInfoOverlay();
    }



    void setMenuCursorIndex(int idx) {
        if (xSemaphoreTake(stateMutex, (TickType_t)10) == pdTRUE) {
            menuCursorIndex = idx;
            uiNeedsUpdate = true;
            xSemaphoreGive(stateMutex);
        }
    }

    void moveMenuCursor(int step) {
        if (xSemaphoreTake(stateMutex, (TickType_t)10) == pdTRUE) {
            menuCursorIndex += step;
            uiNeedsUpdate = true;
            xSemaphoreGive(stateMutex);
        }
    }

    // -----------------------------------------------------
    // Settery pro SENZORY A VSTUPY
    // -----------------------------------------------------

    // Teplota a vlhkost (DHT)
    void updateTemperature(float temp, float hum) {
        if (xSemaphoreTake(stateMutex, (TickType_t)10) == pdTRUE) {
            sensors.temperature = temp;
            sensors.humidity = hum;
            xSemaphoreGive(stateMutex);
        }
    }

    // Infračervený senzor vzdálenosti
    void updateIRDistance(float distCm) {
        if (xSemaphoreTake(stateMutex, (TickType_t)10) == pdTRUE) {
            sensors.irDistanceCm = distCm;
            xSemaphoreGive(stateMutex);
        }
    }

    // Laserový senzor (VL53L0X)
    void updateLaserDistance(uint16_t distMm) {
        if (xSemaphoreTake(stateMutex, (TickType_t)10) == pdTRUE) {
            sensors.laserDistanceMm = distMm;
            xSemaphoreGive(stateMutex);
        }
    }

    // Ultrazvukový senzor (HC-SR04)
    void updateUltrasonicDistance(float distCm) {
        if (xSemaphoreTake(stateMutex, (TickType_t)10) == pdTRUE) {
            sensors.ultrasonicDistanceCm = distCm;
            xSemaphoreGive(stateMutex);
        }
    }

    // Barevný senzor (TCS34725)
    void updateColor(uint16_t r, uint16_t g, uint16_t b, uint16_t clearVal = 0) {
        if (xSemaphoreTake(stateMutex, (TickType_t)10) == pdTRUE) {
            sensors.colorR = r;
            sensors.colorG = g;
            sensors.colorB = b;
            sensors.colorClear = clearVal;
            xSemaphoreGive(stateMutex);
        }
    }

    // Fotorezistory
    void updatePhotoresistors(uint16_t p1, uint16_t p2) {
        if (xSemaphoreTake(stateMutex, (TickType_t)10) == pdTRUE) {
            sensors.photo1 = p1;
            sensors.photo2 = p2;
            xSemaphoreGive(stateMutex);
        }
    }

    // Tlačítko na horním panelu
    void updateTopButton(bool pressed) {
        if (xSemaphoreTake(stateMutex, (TickType_t)10) == pdTRUE) {
            sensors.btnTop = pressed;
            xSemaphoreGive(stateMutex);
        }
    }

    // Digitální IR senzor překážek
    void updateIRObstacle(bool obstacle) {
        if (xSemaphoreTake(stateMutex, (TickType_t)10) == pdTRUE) {
            sensors.irObstacle = obstacle;
            sensors.irSensor1 = obstacle;
            xSemaphoreGive(stateMutex);
        }
    }

    void updateIRSensor(bool ir1) {
        updateIRObstacle(ir1);
    }

    // IMU jednotka (LSM6DS3)
    void updateIMU(float ax, float ay, float az, float gx, float gy, float gz, bool shock = false, float shockG = 1.0f) {
        if (xSemaphoreTake(stateMutex, (TickType_t)10) == pdTRUE) {
            sensors.accelX = ax;
            sensors.accelY = ay;
            sensors.accelZ = az;
            sensors.gyroX = gx;
            sensors.gyroY = gy;
            sensors.gyroZ = gz;
            sensors.imuShock = shock;
            sensors.imuShockG = shockG;
            xSemaphoreGive(stateMutex);
        }
    }

    // Joystick (Dolní panel)
    void updateJoystick(int16_t x, int16_t y, bool btn) {
        if (xSemaphoreTake(stateMutex, (TickType_t)10) == pdTRUE) {
            sensors.joyX = x;
            sensors.joyY = y;
            sensors.joyBtn = btn;
            xSemaphoreGive(stateMutex);
        }
    }

    // 5x Tlačítka na dolním panelu
    void updateDownButtons(bool b1, bool b2, bool b3, bool b4, bool b5) {
        if (xSemaphoreTake(stateMutex, (TickType_t)10) == pdTRUE) {
            sensors.btnDown[0] = b1;
            sensors.btnDown[1] = b2;
            sensors.btnDown[2] = b3;
            sensors.btnDown[3] = b4;
            sensors.btnDown[4] = b5;
            xSemaphoreGive(stateMutex);
        }
    }

    void updateDownButton(uint8_t index, bool pressed) {
        if (index >= 5) return;
        if (xSemaphoreTake(stateMutex, (TickType_t)10) == pdTRUE) {
            sensors.btnDown[index] = pressed;
            xSemaphoreGive(stateMutex);
        }
    }

    // Rotační enkodér
    void updateEncoder(int32_t pos, int16_t delta, bool btn) {
        if (xSemaphoreTake(stateMutex, (TickType_t)10) == pdTRUE) {
            sensors.encoderPos = pos;
            sensors.encoderDelta = delta;
            sensors.encoderBtn = btn;
            xSemaphoreGive(stateMutex);
        }
    }

    // Potenciometr
    void updatePotentiometer(uint16_t value) {
        if (xSemaphoreTake(stateMutex, (TickType_t)10) == pdTRUE) {
            sensors.potentiometer = value;
            xSemaphoreGive(stateMutex);
        }
    }

    // Chytré servo (Dolní panel)
    void updateSmartServo(int16_t angle, bool triggerTx = true) {
        if (xSemaphoreTake(stateMutex, (TickType_t)10) == pdTRUE) {
            if (sensors.smartServoAngle != angle) {
                sensors.smartServoAngle = angle;
                if (triggerTx) bottomNeedsTx = true;
            }
            xSemaphoreGive(stateMutex);
        }
    }

    // Hloupé (klasické) servo (Dolní panel)
    void updateServo(uint8_t angle, bool triggerTx = true) {
        if (xSemaphoreTake(stateMutex, (TickType_t)10) == pdTRUE) {
            if (sensors.servoAngle != angle) {
                sensors.servoAngle = angle;
                if (triggerTx) bottomNeedsTx = true;
            }
            xSemaphoreGive(stateMutex);
        }
    }

    // DC / Krokový motor (Dolní panel)
    void updateMotor(int16_t speed, bool triggerTx = true) {
        if (xSemaphoreTake(stateMutex, (TickType_t)10) == pdTRUE) {
            if (sensors.motorSpeed != speed) {
                sensors.motorSpeed = speed;
                if (triggerTx) bottomNeedsTx = true;
            }
            xSemaphoreGive(stateMutex);
        }
    }

    // Kontinuální servo (360°) (Dolní panel)
    void updateContinuousServo(int8_t speed, bool triggerTx = true) {
        if (xSemaphoreTake(stateMutex, (TickType_t)10) == pdTRUE) {
            if (sensors.continuousServoSpeed != speed) {
                sensors.continuousServoSpeed = speed;
                if (triggerTx) bottomNeedsTx = true;
            }
            xSemaphoreGive(stateMutex);
        }
    }

    // 2x Přepínače (Switche)
    void updateSwitches(bool s1, bool s2) {
        if (xSemaphoreTake(stateMutex, (TickType_t)10) == pdTRUE) {
            sensors.switch1 = s1;
            sensors.switch2 = s2;
            xSemaphoreGive(stateMutex);
        }
    }

    // -----------------------------------------------------
    // Settery pro STAVY VÝSTUPŮ A PERIFERIÍ
    // -----------------------------------------------------

    // 3x LED diody na horním panelu
    void updateLeds(bool l1, bool l2, bool l3) {
        if (xSemaphoreTake(stateMutex, (TickType_t)10) == pdTRUE) {
            sensors.led_ir = l1;
            sensors.led_ult = l2;
            sensors.led_laser = l3;
            xSemaphoreGive(stateMutex);
        }
    }

    // 8x RGB LED pásek - HORNÍ PANEL (WS2812B)
    void updateLedStripTopLed(uint8_t index, uint32_t color) {
        if (index >= 8) return;
        if (xSemaphoreTake(stateMutex, (TickType_t)10) == pdTRUE) {
            sensors.ledStripTop[index] = color;
            xSemaphoreGive(stateMutex);
        }
    }

    void updateLedStripTop(const uint32_t leds[8], uint8_t brightness = 60) {
        if (xSemaphoreTake(stateMutex, (TickType_t)10) == pdTRUE) {
            for (int i = 0; i < 8; i++) {
                sensors.ledStripTop[i] = leds[i];
            }
            sensors.ledStripTopBrightness = brightness;
            xSemaphoreGive(stateMutex);
        }
    }

    // 8x RGB LED pásek - DOLNÍ PANEL (WS2812B)
    void updateLedStripBottomLed(uint8_t index, uint32_t color) {
        if (index >= 8) return;
        if (xSemaphoreTake(stateMutex, (TickType_t)10) == pdTRUE) {
            sensors.ledStripBottom[index] = color;
            bottomNeedsTx = true;
            xSemaphoreGive(stateMutex);
        }
    }

    void updateLedStripBottom(const uint32_t leds[8], uint8_t brightness = 60) {
        if (xSemaphoreTake(stateMutex, (TickType_t)10) == pdTRUE) {
            for (int i = 0; i < 8; i++) {
                sensors.ledStripBottom[i] = leds[i];
            }
            sensors.ledStripBottomBrightness = brightness;
            bottomNeedsTx = true;
            xSemaphoreGive(stateMutex);
        }
    }

    // 0.96" OLED displej na dolním panelu
    void updateBottomOled(const char* line1, const char* line2 = nullptr) {
        if (xSemaphoreTake(stateMutex, (TickType_t)10) == pdTRUE) {
            if (line1) {
                strncpy(sensors.bottomOledLine1, line1, 16);
                sensors.bottomOledLine1[16] = '\0';
            }
            if (line2) {
                strncpy(sensors.bottomOledLine2, line2, 16);
                sensors.bottomOledLine2[16] = '\0';
            }
            bottomNeedsTx = true;
            xSemaphoreGive(stateMutex);
        }
    }

    // Bzučák
    void updateBuzzer(bool active, uint16_t freq = 0, uint8_t volume = 255) {
        if (xSemaphoreTake(stateMutex, (TickType_t)10) == pdTRUE) {
            sensors.buzzerActive = active;
            sensors.buzzerFreq = freq;
            if (volume <= 100) {
                sensors.buzzerVolume = volume;
            }
            xSemaphoreGive(stateMutex);
        }
    }

    // 7-segmentový displej
    void update7Segment(int value) {
        if (xSemaphoreTake(stateMutex, (TickType_t)10) == pdTRUE) {
            sensors.segmentValue = value;
            xSemaphoreGive(stateMutex);
        }
    }

    // --- Wi-Fi Telemetrie & CSI Radar ---
    void updateWifiMetrics(uint8_t stations, int8_t rssi, float distanceM,
                           const int8_t* stationRssi, const float* stationDistM,
                           const bool* stationActive, uint8_t slotCount,
                           bool calibrating, uint8_t secLeft, float metric,
                           float threshold, bool motionDetected,
                           const bool* stationStale = nullptr,
                           bool rssi1mCalibrating = false) {
        if (xSemaphoreTake(stateMutex, (TickType_t)10) == pdTRUE) {
            sensors.wifiStationsCount = stations;
            sensors.wifiRssi = rssi;
            sensors.wifiDistanceM = distanceM;
            for (uint8_t i = 0; i < SensorData::MAX_WIFI_STATIONS; i++) {
                if (i < slotCount && stationActive != nullptr && stationActive[i]) {
                    sensors.wifiStationActive[i] = true;
                    sensors.wifiStationRssi[i] = (stationRssi != nullptr) ? stationRssi[i] : -100;
                    sensors.wifiStationDistM[i] = (stationDistM != nullptr) ? stationDistM[i] : 0.0f;
                    sensors.wifiStationStale[i] = (stationStale != nullptr)
                        ? stationStale[i]
                        : (sensors.wifiStationRssi[i] <= -98 || sensors.wifiStationDistM[i] <= 0.05f);
                } else {
                    sensors.wifiStationActive[i] = false;
                    sensors.wifiStationRssi[i] = -100;
                    sensors.wifiStationDistM[i] = 0.0f;
                    sensors.wifiStationStale[i] = false;
                }
            }
            sensors.wifiCsiCalibrating = calibrating;
            sensors.wifiCsiCalibSecLeft = secLeft;
            sensors.wifiMotionMetric = metric;
            sensors.wifiThreshold = threshold;
            sensors.wifiMotionDetected = motionDetected;
            sensors.wifiRssi1mCalibrating = rssi1mCalibrating;
            xSemaphoreGive(stateMutex);
        }
    }

    void requestWifiCalibration() {
        if (xSemaphoreTake(stateMutex, (TickType_t)10) == pdTRUE) {
            sensors.wifiCalibRequested = true;
            xSemaphoreGive(stateMutex);
        }
    }

    bool popWifiCalibrationRequested() {
        bool res = false;
        if (xSemaphoreTake(stateMutex, (TickType_t)10) == pdTRUE) {
            res = sensors.wifiCalibRequested;
            sensors.wifiCalibRequested = false;
            xSemaphoreGive(stateMutex);
        }
        return res;
    }

    void requestRssi1mCalibration() {
        if (xSemaphoreTake(stateMutex, (TickType_t)10) == pdTRUE) {
            sensors.wifiRssi1mCalibRequested = true;
            xSemaphoreGive(stateMutex);
        }
    }

    bool popRssi1mCalibrationRequested() {
        bool res = false;
        if (xSemaphoreTake(stateMutex, (TickType_t)10) == pdTRUE) {
            res = sensors.wifiRssi1mCalibRequested;
            sensors.wifiRssi1mCalibRequested = false;
            xSemaphoreGive(stateMutex);
        }
        return res;
    }

    void setWifiSleepPaused(bool paused) {
        if (xSemaphoreTake(stateMutex, (TickType_t)10) == pdTRUE) {
            wifiSleepPaused = paused;
            xSemaphoreGive(stateMutex);
        }
    }

    bool isWifiSleepPaused() {
        bool paused = false;
        if (xSemaphoreTake(stateMutex, (TickType_t)10) == pdTRUE) {
            paused = wifiSleepPaused;
            xSemaphoreGive(stateMutex);
        }
        return paused;
    }

    // =========================================================================
    //  VZDÁLENÉ ŘÍZENÍ (WI-FI OVERRIDE) VS FYZICKÉ SENZORY / HARDWARE
    // =========================================================================

    // 1. Řízení LED pásku z telefonu
    void setRemoteLedOverride(uint32_t color, uint8_t brightness) {
        if (xSemaphoreTake(stateMutex, (TickType_t)10) == pdTRUE) {
            isLedOverrideActive = true;
            overrideLedColor = color;
            overrideLedBrightness = brightness;
            // Zapamatujeme si aktuální stav senzoru TCS34725 jako referenci
            refColorR = sensors.colorR;
            refColorG = sensors.colorG;
            refColorB = sensors.colorB;
            refColorClear = sensors.colorClear;
            xSemaphoreGive(stateMutex);
        }
    }

    void clearRemoteLedOverride() {
        if (xSemaphoreTake(stateMutex, (TickType_t)10) == pdTRUE) {
            isLedOverrideActive = false;
            xSemaphoreGive(stateMutex);
        }
    }

    bool getRemoteLedOverride(uint32_t &color, uint8_t &brightness) {
        bool active = false;
        if (xSemaphoreTake(stateMutex, (TickType_t)10) == pdTRUE) {
            active = isLedOverrideActive;
            if (active) {
                color = overrideLedColor;
                brightness = overrideLedBrightness;
            }
            xSemaphoreGive(stateMutex);
        }
        return active;
    }

    // Vyhodnocení významné změny na barevném senzoru (přiložení jiného odstínu ruší telefon)
    bool checkAndHandleColorSensorChange(uint16_t curR, uint16_t curG, uint16_t curB, uint16_t curClear) {
        bool reverted = false;
        if (xSemaphoreTake(stateMutex, (TickType_t)10) == pdTRUE) {
            if (isLedOverrideActive) {
                int diffR = abs((int)curR - (int)refColorR);
                int diffG = abs((int)curG - (int)refColorG);
                int diffB = abs((int)curB - (int)refColorB);
                int totalDiff = diffR + diffG + diffB;

                // Práh pro významnou změnu barvy (např. z červené na zelenou či přiložení vzorku)
                if (totalDiff > 60 || abs((int)curClear - (int)refColorClear) > 80) {
                    isLedOverrideActive = false;
                    reverted = true;
                }
            }
            xSemaphoreGive(stateMutex);
        }
        return reverted;
    }

    // 2. Řízení serv z telefonu
    void setRemoteServoOverride(uint8_t angle) {
        if (xSemaphoreTake(stateMutex, (TickType_t)10) == pdTRUE) {
            isServoOverrideActive = true;
            overrideServoAngle = angle;
            sensors.servoAngle = angle;
            refPotentiometer = sensors.potentiometer;
            refSwitch2 = sensors.switch2;
            refJoyX = sensors.joyX;
            refJoyY = sensors.joyY;
            bottomNeedsTx = true;
            xSemaphoreGive(stateMutex);
        }
    }

    void setRemoteSmartServoOverride(int16_t angle) {
        if (xSemaphoreTake(stateMutex, (TickType_t)10) == pdTRUE) {
            isServoOverrideActive = true;
            overrideSmartServoAngle = angle;
            sensors.smartServoAngle = angle;
            refPotentiometer = sensors.potentiometer;
            refSwitch2 = sensors.switch2;
            refJoyX = sensors.joyX;
            refJoyY = sensors.joyY;
            bottomNeedsTx = true;
            xSemaphoreGive(stateMutex);
        }
    }

    void setRemoteContServoOverride(int8_t speed) {
        if (xSemaphoreTake(stateMutex, (TickType_t)10) == pdTRUE) {
            isServoOverrideActive = true;
            overrideContinuousServo = speed;
            sensors.continuousServoSpeed = speed;
            refPotentiometer = sensors.potentiometer;
            refSwitch2 = sensors.switch2;
            refJoyX = sensors.joyX;
            refJoyY = sensors.joyY;
            bottomNeedsTx = true;
            xSemaphoreGive(stateMutex);
        }
    }

    void clearRemoteServoOverride() {
        if (xSemaphoreTake(stateMutex, (TickType_t)10) == pdTRUE) {
            isServoOverrideActive = false;
            bottomNeedsTx = true;
            xSemaphoreGive(stateMutex);
        }
    }

    bool isRemoteServoOverride() {
        bool active = false;
        if (xSemaphoreTake(stateMutex, (TickType_t)10) == pdTRUE) {
            active = isServoOverrideActive;
            xSemaphoreGive(stateMutex);
        }
        return active;
    }

    // Vyhodnocení fyzického pohybu na dolním panelu (potenciometr, switch2, joystick)
    bool checkAndHandleHardwareServoChange(uint16_t curPot, bool curSw2, int16_t curJoyX, int16_t curJoyY) {
        bool reverted = false;
        if (xSemaphoreTake(stateMutex, (TickType_t)10) == pdTRUE) {
            if (isServoOverrideActive) {
                bool potMoved = abs((int)curPot - (int)refPotentiometer) > 70;
                bool sw2Toggled = (curSw2 != refSwitch2);
                bool joyMoved = (abs(curJoyX - 2048) > 600 || abs(curJoyY - 2048) > 600);

                if (potMoved || sw2Toggled || joyMoved) {
                    isServoOverrideActive = false;
                    bottomNeedsTx = true;
                    reverted = true;
                }
            }
            xSemaphoreGive(stateMutex);
        }
        return reverted;
    }

    void requestBottomTx() {
        if (xSemaphoreTake(stateMutex, (TickType_t)10) == pdTRUE) {
            bottomNeedsTx = true;
            xSemaphoreGive(stateMutex);
        }
    }

    void clearAllRemoteOverrides() {
        if (xSemaphoreTake(stateMutex, (TickType_t)10) == pdTRUE) {
            isLedOverrideActive = false;
            isServoOverrideActive = false;
            bottomNeedsTx = true;
            xSemaphoreGive(stateMutex);
        }
    }
};

// Zde deklarujeme, že globalState existuje (fyzicky ho vytvoříme v main.cpp)
extern SystemState globalState;

/*
================================================================================
  PŘÍKLADY POUŽITÍ (CHEATSHEET PRO SYSTEM STATE A MUTEXY)
================================================================================

1. ČTENÍ AKTUÁLNÍHO MÓDU (Např. v grafickém vlákně)
   if (globalState.getMode() == MODE_MAIN) {
       // Nakresli hlavní menu
   }

2. ZÁPIS HODNOT ZE SENZORU (Např. ve vlákně pro senzory)
   // Nemusíš řešit zamykání (Mutex). Objekt "globalState" to uvnitř
   // funkcí udělá automaticky za tebe!
   globalState.updateTemperature(25.4, 60.1);

3. ZMĚNA MÓDU (Např. když uživatel klikne v menu na "Spustit Hada")
   globalState.setMode(MODE_GAME_SNAKE);
   // setMode automaticky zvedne vlajku "uiNeedsUpdate = true", 
   // takže displej se hned v dalším cyklu překreslí.

4. JAK PŘEKRESLOVAT DISPLEJ JEN KDYŽ JE TO POTŘEBA (Šetří výkon)
   if (globalState.popUiNeedsUpdate()) {
       // Tento blok se spustí JEN TEHDY, když někdo změnil Mód, 
       // nebo pohnul kurzorem. Zde zavoláš překreslení menu.
   }
================================================================================
*/

#endif // SYSTEM_STATE_H
