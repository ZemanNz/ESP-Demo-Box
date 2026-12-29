#include <Arduino.h>
#include <Preferences.h>
#include "SystemState.h"
#include "HardwareSetup.h"
#include "GraphicsManager.h"
#include "SensorManager.h"
#include "UartProtocol.h"
#include "esp_sleep.h"
#include "esp_wifi.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "hry/snake.h"
#include "hry/flappy_bird.h"
#include "hry/game_2048.h"
#include "hry/tetris.h"
#include "wifi/WebManager.h"

// ---------------------------------------------------------
// Fyzická instance Globálního Stavu (paměť)
// ---------------------------------------------------------
SystemState globalState;
SnakeGame snake;
FlappyGame flappy;
Game2048 g2048;
TetrisGame tetris;
WebManager webManager;

// Trvalé ukládání rekordů her (NVS / Flash paměť)
Preferences gamePrefs;
int bestScoreSnake = 0;
int bestScoreFlappy = 0;
int bestScore2048 = 0;
int bestScoreTetris = 0;

void loadHighScores() {
    gamePrefs.begin("scores", true); // read-only
    bestScoreSnake = gamePrefs.getInt("snake", 0);
    bestScoreFlappy = gamePrefs.getInt("flappy", 0);
    bestScore2048 = gamePrefs.getInt("2048", 0);
    bestScoreTetris = gamePrefs.getInt("tetris", 0);
    gamePrefs.end();
}

void checkAndUpdateHighScore(const char* key, int currentScore, int &bestScore) {
    if (currentScore > bestScore) {
        bestScore = currentScore;
        gamePrefs.begin("scores", false); // read-write
        gamePrefs.putInt(key, bestScore);
        gamePrefs.end();
        Serial.printf("[HIGHSCORE] Novy rekord pro %s: %d!\n", key, bestScore);
    }
}

void resetHighScore(const char* key, int &bestScore) {
    bestScore = 0;
    gamePrefs.begin("scores", false);
    gamePrefs.putInt(key, 0);
    gamePrefs.end();
    Serial.printf("[HIGHSCORE] Rekord pro %s byl resetovan na 0!\n", key);
}

// ---------------------------------------------------------
// Tajný Dual-Boot Easter Egg: Bezpečné přepnutí na ota_1 (DOOM)
// Spouštěcí kombinace: SW1 + SW2 + LEFT + RIGHT + CENTER (1.5 s)
// ---------------------------------------------------------
static void launchDoomPartition() {
    Serial.println("[DOOM] Tajna kombinace detekovana -> hledam oddil ota_1...");

    const esp_partition_t* ota1 = esp_partition_find_first(
        ESP_PARTITION_TYPE_APP,
        ESP_PARTITION_SUBTYPE_APP_OTA_1,
        nullptr
    );

    esp_app_desc_t appDesc;
    bool validImage = (ota1 != nullptr) && (esp_ota_get_partition_description(ota1, &appDesc) == ESP_OK);

    if (!validImage) {
        Serial.println("[DOOM] Oddil ota_1 neexistuje nebo v nem neni platny DOOM firmware!");
        gfx.fillRect(20, 82, 280, 76, ST77XX_BLACK);
        gfx.drawRect(20, 82, 280, 76, ST77XX_RED);
        gfx.drawTextPartial(42, 98,  "DOOM (ota_1) NENI NAHRANY", ST77XX_RED,    ST77XX_BLACK, 1);
        gfx.drawTextPartial(42, 118, "Nahraj doom_panel na 0x410000", ST77XX_WHITE, ST77XX_BLACK, 1);
        gfx.drawTextPartial(42, 136, "Vracim se do Demo-Boxu...", ST77XX_YELLOW, ST77XX_BLACK, 1);
        delay(1600);
        return;
    }

    Serial.printf("[DOOM] Nalezen platny firmware '%s' na ota_1 (0x%06X) -> prepinam boot!\n",
                  appDesc.project_name, (unsigned)ota1->address);

    esp_err_t err = esp_ota_set_boot_partition(ota1);
    if (err != ESP_OK) {
        Serial.printf("[DOOM] Chyba esp_ota_set_boot_partition: %s\n", esp_err_to_name(err));
        return;
    }

    // Krátký vizuální přechod na displeji + pípnutí před restartem
    gfx.clearScreen(ST77XX_BLACK);
    gfx.fillRect(0, 84, 320, 72, 0x8000);
    gfx.drawLine(0, 84, 320, 84, ST77XX_RED);
    gfx.drawLine(0, 156, 320, 156, ST77XX_RED);
    gfx.drawTextPartial(68, 102, "BOOTING DOOM...", ST77XX_YELLOW, 0x8000, 2);
    gfx.drawTextPartial(84, 132, "INFO = NAVRAT ZPET", ST77XX_WHITE, 0x8000, 1);

#ifdef ENABLE_BUZZER
    sensorManager.beep(523, 80, 70);
#endif
    Serial.flush();
    delay(350);
    esp_restart();
}

/**
 * @brief Sleduje skóre, prohry a ruční restarty her pro neblokující retro zvuky bzučáku.
 */
struct GameAudioTracker {
    enum ScoreMode { SCORE_NONE, SCORE_SNAKE, SCORE_POINT, SCORE_TETRIS };

    int lastScore = 0;
    bool lastGameOver = false;
    bool initialized = false;
    bool hsResetHeld = false;
    unsigned long lastRestartBeepMs = 0;

    void sync(int score, bool gameOver) {
        lastScore = score;
        lastGameOver = gameOver;
        initialized = true;
    }

    void triggerRestart(int score, bool gameOver) {
        sync(score, gameOver);
        #ifdef ENABLE_BUZZER
        unsigned long now = millis();
        if (now - lastRestartBeepMs >= 600UL) {
            lastRestartBeepMs = now;
            sensorManager.playGameStartSound();
        }
        #endif
    }

    bool handleHighScoreReset(bool comboPressed, const char* key, int &bestScore) {
        if (!comboPressed) {
            hsResetHeld = false;
            return false;
        }
        if (hsResetHeld) {
            return false; // Již zpracováno při stisku kombinace CENTER + JOY
        }
        hsResetHeld = true;
        resetHighScore(key, bestScore);
        #ifdef ENABLE_BUZZER
        lastRestartBeepMs = millis(); // Potlačí souběžný restartovní tón při držení kombinace
        sensorManager.playHighScoreResetSound();
        #endif
        return true;
    }

    void update(int score, bool gameOver, bool autopilot, ScoreMode scoreMode) {
        if (!initialized) {
            sync(score, gameOver);
            return;
        }
        #ifdef ENABLE_BUZZER
        if (!autopilot) {
            if (!lastGameOver && gameOver) {
                sensorManager.playGameOverSound();
            } else if (score > lastScore) {
                if (scoreMode == SCORE_SNAKE) {
                    sensorManager.playSnakeEatSound();
                } else if (scoreMode == SCORE_POINT) {
                    sensorManager.playScoreSound();
                } else if (scoreMode == SCORE_TETRIS) {
                    uint8_t lines = (score - lastScore >= 800) ? 4 : 1;
                    sensorManager.playTetrisLineSound(lines);
                }
            }
        }
        #endif
        lastScore = score;
        lastGameOver = gameOver;
    }
};

// =============================================================================
// MODUL: KLASICKÉ BĚŽNÉ FUNKCE (CLASSIC THINGS)
// Opakovatelné standardní obsluhy senzorů a výstupů pro většinu módů
// =============================================================================

// 1. Sedmisegmentový displej + stavové LEDky nad senzory (Laser, IR vzdálenost, IR překážka, Ultrazvuk)
void updateClassicSevenSegment(unsigned long now) {
    static unsigned long lastRun = 0;
    if (now - lastRun < 40) return;
    lastRun = now;

    static int last_val = 0;

    sensorManager.readVL53L0X();
    sensorManager.readIRDistance();
    sensorManager.readIRObstacle();

    SensorData data = globalState.getSensorData();
    int segVal = -1;

    if(data.btnDown[0]){
        globalState.updateLeds(1,0,0);
    }
    else if(data.btnDown[1]){
        globalState.updateLeds(0,1,0);
    }
    else if(data.btnDown[2]){
        globalState.updateLeds(0,0,1);
    }

    data = globalState.getSensorData();

    if(data.led_ir){
        segVal = (int)data.irDistanceCm;
        if(segVal > 10){ segVal = 0;}
    }
    if(data.led_laser){
        segVal = data.laserDistanceMm / 10;
        if(segVal > 125){ segVal = 0;}
    }
    if(data.led_ult){
        segVal = (int)data.ultrasonicDistanceCm;
        if(segVal > 200){ segVal = 0;}
    }

    static int missCount = 0;
    if (segVal <= 0 && last_val > 0 && missCount < 8) { // 8 × 40 ms ≈ 320 ms
        missCount++;
        segVal = last_val;
    } else {
        missCount = 0;
        last_val = segVal;
    }

    sensorManager.set7Segment(segVal);
    sensorManager.setLeds(data.led_ir, data.led_ult, data.led_laser);
}

// Sdílený přepočet barvy z TCS34725: stejná reálná barva na LED pásku, v MODE_COLOR i v MODE_MAIN
// (opraveno zkreslení modré: dříve G*1.35 + B*0.85 dělalo z tmavě modré světle modrou/azurovou)
static void computeCorrectedRgb(uint16_t rawR, uint16_t rawG, uint16_t rawB,
                                uint8_t &outR, uint8_t &outG, uint8_t &outB) {
    float cr = (float)rawR;
    float cg = (float)rawG * 1.15f; // Mírné posílení zelené (původních 1.35 moc kazilo modrou)
    float cb = (float)rawB * 1.05f; // Nezkrocená modrá (původních 0.85 ji zesvětlovalo do azurové)

    float maxC = max(cr, max(cg, cb));
    float minC = min(cr, min(cg, cb));
    float deltaC = maxC - minC;

    outR = 0; outG = 0; outB = 0;
    if (deltaC > 8.0f) {
        float avgC = (cr + cg + cb) / 3.0f;
        float satFactor = 2.6f; // Vyšší sytost proti vyblednutí

        float rBoost = max(0.0f, avgC + (cr - avgC) * satFactor);
        float gBoost = max(0.0f, avgC + (cg - avgC) * satFactor);
        float bBoost = max(0.0f, avgC + (cb - avgC) * satFactor);

        float highest = max(rBoost, max(gBoost, bBoost));
        if (highest > 0.0f) {
            float nr = rBoost / highest;
            float ng = gBoost / highest;
            float nb = bBoost / highest;

            // Mírná gama korekce odstraní vybledlý pastelový nádech slabších kanálů
            nr = powf(nr, 1.4f);
            ng = powf(ng, 1.4f);
            nb = powf(nb, 1.4f);

            // Pokud jasně převládá modrá, lehce ji ztmavíme, aby odpovídala tmavší modré kostce
            float scale = 255.0f;
            if (nb > nr * 1.5f && nb > ng * 1.5f) {
                scale = 210.0f;
            }

            outR = (uint8_t)constrain((int)lroundf(nr * scale), 0, 255);
            outG = (uint8_t)constrain((int)lroundf(ng * scale), 0, 255);
            outB = (uint8_t)constrain((int)lroundf(nb * scale), 0, 255);
        }
    } else if (maxC > 15.0f) {
        outR = 180; outG = 180; outB = 180;
    }
}

// Kompenzace bílého podsvícení TFT displeje (LED pásek svítí sytěji než podsvícené LCD)
static uint16_t correctedRgbToTft565(uint8_t r, uint8_t g, uint8_t b) {
    float nr = powf(r / 255.0f, 1.6f);
    float ng = powf(g / 255.0f, 1.6f);
    float nb = powf(b / 255.0f, 1.6f);
    return gfx.color565(
        (uint8_t)constrain((int)lroundf(nr * 255.0f), 0, 255),
        (uint8_t)constrain((int)lroundf(ng * 255.0f), 0, 255),
        (uint8_t)constrain((int)lroundf(nb * 255.0f), 0, 255)
    );
}

// 2. Barevný RGB senzor (TCS34725) + Horní LED pásek + Adaptivní PWM LED přisvícení
void updateClassicColorStrip(unsigned long now) {
    static unsigned long lastRun = 0;
    if (now - lastRun < 40) return;
    lastRun = now;

    sensorManager.readPhotoresistors();
    sensorManager.readColorSensor();

    SensorData data = globalState.getSensorData();

    // 1. KONTROLA VÝZNAMNÉ ZMĚNY NA SENZORU (přiložení jiného odstínu ruší manuální režim z telefonu)
    if (globalState.checkAndHandleColorSensorChange(data.colorR, data.colorG, data.colorB, data.colorClear)) {
        Serial.println("[PRIORITA] Vyrazna zmena na barevnem senzoru TCS34725 -> vracim rizeni LED pasku automatice!");
    }

    // 2. APLIKACE BARVY: Buď manuální z mobilu (pokud je aktivní override), nebo automatika ze senzoru
    uint32_t remoteColor;
    uint8_t remoteBright;
    if (globalState.getRemoteLedOverride(remoteColor, remoteBright)) {
        sensorManager.setLedStripColor(remoteColor, remoteBright);
    } else {
        uint8_t outR = 0, outG = 0, outB = 0;
        computeCorrectedRgb(data.colorR, data.colorG, data.colorB, outR, outG, outB);

        uint32_t stripColor = ((uint32_t)outR << 16) | ((uint32_t)outG << 8) | (uint32_t)outB;
        uint8_t stripBright = (stripColor == 0) ? 5 : 25;
        sensorManager.setLedStripColor(stripColor, stripBright);
    }

    // Plynulé adaptivní řízení jasu LED barevného senzoru TCS34725 podle fotorezistorů (stále stejné pro všechny módy)
    uint32_t avgPhoto = ((uint32_t)data.photo1 + (uint32_t)data.photo2) / 2;
    uint8_t tcsBright = (uint8_t)map(constrain((int)avgPhoto, 200, 3800), 200, 3800, TCS_LED_MAX_BRIGHT, 40);
    sensorManager.setColorSensorLedBrightness(tcsBright);
}

// 3. Ultrazvukový senzor vzdálenosti (HC-SR04)
void updateClassicUltrasonic(unsigned long now) {
    static unsigned long lastRun = 0;
    if (now - lastRun < 100) return;
    lastRun = now;
    sensorManager.readUltrasonic();
}

// 4. Teplota a vlhkost (DHT senzor)
void updateClassicDHT(unsigned long now) {
    static unsigned long lastRun = 0;
    if (now - lastRun < 1500) return;
    lastRun = now;
    sensorManager.readDHT();
}

// 5. Znakový I2C LCD 1602 displej (teplota/vlhkost + čas běhu)
void updateClassicLcd1602(unsigned long now) {
    static unsigned long lastRun = 0;
    if (now - lastRun < 250) return;
    lastRun = now;

    SensorData data = globalState.getSensorData();
    String lcdLine1 = "T:" + String(data.temperature, 1) + "C H:" + String(data.humidity, 0) + "%";

    char timeBuf[17];
    unsigned long totalSeconds = now / 1000;
    if (totalSeconds < 60) {
        // Do jedné minuty zobrazujeme sekundy: např. "TIME: 45s"
        snprintf(timeBuf, sizeof(timeBuf), "TIME: %lus", totalSeconds);
    } else {
        // Od jedné minuty zobrazujeme MM:SS: např. "TIME: 02:15"
        unsigned long minutes = totalSeconds / 60;
        unsigned long seconds = totalSeconds % 60;
        snprintf(timeBuf, sizeof(timeBuf), "TIME: %02lu:%02lu", minutes, seconds);
    }
    String lcdLine2 = String(timeBuf);

    sensorManager.writeLCD1602(lcdLine1, lcdLine2);
}

// 6. Hlavní zastřešující funkce pro klasické senzory a výstupy
void handleClassicSensors(unsigned long now, bool enable7Seg = true, bool enableStrip = true, bool enableLcd = true) {
    if (enable7Seg) {
        updateClassicSevenSegment(now);
    }
    if (enableStrip) {
        updateClassicColorStrip(now);
    }
    updateClassicUltrasonic(now);
    updateClassicDHT(now);
    if (enableLcd) {
        updateClassicLcd1602(now);
    }
}

// ---------------------------------------------------------
// 1. Task: Wi-Fi a WebServer (Poběží na Core 0)
// ---------------------------------------------------------
void Task_WiFi_Web(void *pvParameters) {
    Serial.print("Task_WiFi_Web bezi na uvazku (Core): ");
    Serial.println(xPortGetCoreID());

    // Spuštění SoftAP, Captive Portalu, WebServeru a WebSocketu
    webManager.begin(&globalState);

    for (;;) {
        AppMode currentMode = globalState.getMode();
        if (currentMode == MODE_SLEEP) {
            if (!globalState.isWifiSleepPaused()) {
                webManager.update(); // Bezpečně zastaví CSI/promiskuitní RX na Core 0 a nastaví flag
            }
            vTaskDelay(pdMS_TO_TICKS(100));
            continue;
        }
        webManager.update();
        vTaskDelay(pdMS_TO_TICKS(currentMode == MODE_WIFI_RADAR ? 10 : 15));
    }
}

// ---------------------------------------------------------
// 2A. Task: Demo Autopilot (Switch 1 = ON: auto-přepínání po 60 s + hry na 2x Game Over)
// ---------------------------------------------------------
static volatile bool g_demoGameIsOver = false;
static volatile bool g_demoGameRestartRequested = false;

void Task_Demo_Autopilot(void *pvParameters) {
    Serial.print("Demo Autopilot bezi na uvazku (Core): ");
    Serial.println(xPortGetCoreID());

    int timeInMode = 0;
    int gameOverCount = 0;
    bool wasGameOver = false;
    unsigned long autoRestartDeadline = 0;
    AppMode lastMode = globalState.getMode();

    int lastPot = 0;
    int32_t lastEnc = 0;
    bool wasSw1On = false;

    const unsigned long kNormalModeDurationMs = 60000UL;  // 60 s pro běžné módy
    const unsigned long kGameSafetyMaxMs      = 180000UL; // 3 min bezpečnostní strop pro hry
    const unsigned long kGameOverPauseMs      = 2000UL;   // 2 s pauza po Game Over
    const int           kGameOversBeforeNext  = 2;        // 2x dohrání hry před přepnutím

    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(50));

        AppMode current = globalState.getMode();
        if (current == MODE_SLEEP) {
            timeInMode = 0;
            gameOverCount = 0;
            wasGameOver = false;
            autoRestartDeadline = 0;
            g_demoGameIsOver = false;
            g_demoGameRestartRequested = false;
            vTaskDelay(pdMS_TO_TICKS(100));
            continue;
        }

        SensorData data = globalState.getSensorData();

        // SW1 == OFF -> Plně manuální režim (auto-přepínání vypnuté)
        if (!data.switch1) {
            if (wasSw1On) {
                Serial.println("[DEMO AUTOPILOT] SW1 = OFF -> manualni rezim.");
            }
            wasSw1On = false;
            timeInMode = 0;
            gameOverCount = 0;
            wasGameOver = false;
            autoRestartDeadline = 0;
            g_demoGameRestartRequested = false;
            lastMode = current;
            lastPot = data.potentiometer;
            lastEnc = data.encoderPos;
            continue;
        }

        if (!wasSw1On) {
            Serial.println("[DEMO AUTOPILOT] SW1 = ON -> aktivovan demo rezim (60 s / hry na 2x Game Over).");
            wasSw1On = true;
            timeInMode = 0;
            gameOverCount = 0;
            wasGameOver = g_demoGameIsOver;
            autoRestartDeadline = 0;
            lastMode = current;
            lastPot = data.potentiometer;
            lastEnc = data.encoderPos;
        }

        // 1. Reset časovače a počítadla her při změně módu
        if (current != lastMode) {
            timeInMode = 0;
            gameOverCount = 0;
            wasGameOver = false;
            autoRestartDeadline = 0;
            g_demoGameIsOver = false;
            g_demoGameRestartRequested = false;
            lastMode = current;
            lastPot = data.potentiometer;
            lastEnc = data.encoderPos;
        }

        // 2. Detekce uživatelské aktivity (tlačítka spodního i horního panelu, joystick, potenciometr, enkodér)
        bool anyBtn = data.btnDown[BTN_DOWN_LEFT] || data.btnDown[BTN_DOWN_CENTER] ||
                      data.btnDown[BTN_DOWN_RIGHT] || data.btnDown[BTN_DOWN_UP] ||
                      data.btnDown[BTN_DOWN_DOWN] || data.joyBtn || data.btnTop;
        bool joyActive = (abs((int)data.joyX - 2048) > 800) || (abs((int)data.joyY - 2048) > 800);
        bool potMoved = abs((int)data.potentiometer - lastPot) > 60;
        bool encMoved = (data.encoderPos != lastEnc);

        bool isGame = (current == MODE_GAME_SNAKE || current == MODE_GAME_FLAPPY ||
                       current == MODE_GAME_2048 || current == MODE_GAME_TETRIS);

        if (anyBtn || joyActive || potMoved || encMoved) {
            lastPot = data.potentiometer;
            lastEnc = data.encoderPos;
            if (!isGame) {
                // V běžných módech aktivita uživatele resetuje odpočet 60 s
                timeInMode = 0;
            }
        } else {
            timeInMode += 50;
        }

        bool switchToNext = false;

        if (isGame) {
            if (anyBtn || joyActive || potMoved || encMoved) {
                timeInMode += 50; // Bezpečnostní strop počítá celkový čas ve hře
            }

            bool curGameOver = g_demoGameIsOver;
            if (curGameOver && !wasGameOver) {
                gameOverCount++;
                autoRestartDeadline = millis() + kGameOverPauseMs;
                Serial.printf("[DEMO AUTOPILOT] Hra %d: Game Over %d/%d\n",
                              (int)current, gameOverCount, kGameOversBeforeNext);
            }
            wasGameOver = curGameOver;

            if (curGameOver && autoRestartDeadline != 0 && millis() >= autoRestartDeadline) {
                autoRestartDeadline = 0;
                if (gameOverCount >= kGameOversBeforeNext) {
                    switchToNext = true;
                } else {
                    g_demoGameRestartRequested = true;
                }
            }

            if ((unsigned long)timeInMode >= kGameSafetyMaxMs) {
                Serial.printf("[DEMO AUTOPILOT] Hra %d prekrocila bezpecnostni limit 3 min -> dalsi mod.\n", (int)current);
                switchToNext = true;
            }
        } else {
            if ((unsigned long)timeInMode >= kNormalModeDurationMs) {
                switchToNext = true;
            }
        }

        // 3. Automatické cyklické přepnutí na další mód (všech 14 módů včetně her)
        if (switchToNext) {
            timeInMode = 0;
            gameOverCount = 0;
            wasGameOver = false;
            autoRestartDeadline = 0;
            g_demoGameIsOver = false;
            g_demoGameRestartRequested = false;

            AppMode nextMode = MODE_MAIN;
            switch (current) {
                case MODE_MAIN:          nextMode = MODE_GYRO; break;
                case MODE_GYRO:          nextMode = MODE_DISTANCE; break;
                case MODE_DISTANCE:      nextMode = MODE_COLOR; break;
                case MODE_COLOR:         nextMode = MODE_LIGHT; break;
                case MODE_LIGHT:         nextMode = MODE_LINE_FOLLOWER; break;
                case MODE_LINE_FOLLOWER: nextMode = MODE_SERVOS; break;
                case MODE_SERVOS:        nextMode = MODE_GAME_SNAKE; break;
                case MODE_GAME_SNAKE:    nextMode = MODE_GAME_FLAPPY; break;
                case MODE_GAME_FLAPPY:   nextMode = MODE_GAME_2048; break;
                case MODE_GAME_2048:     nextMode = MODE_GAME_TETRIS; break;
                case MODE_GAME_TETRIS:   nextMode = MODE_WIFI_CONNECT; break;
                case MODE_WIFI_CONNECT:  nextMode = MODE_WIFI_RADAR; break;
                case MODE_WIFI_RADAR:    nextMode = MODE_DOCS; break;
                case MODE_DOCS:          nextMode = MODE_MAIN; break;
                default:                 nextMode = MODE_MAIN; break;
            }

            Serial.printf("[DEMO AUTOPILOT] Prepinam na mod: %d\n", (int)nextMode);
            globalState.setMode(nextMode);
            lastMode = nextMode;
        }
    }
}


void Task_UART(void *pvParameters) {
    unsigned long lastSendTime = 0;
    
    // Vyrovnávací paměti pro pakety
    TopToBottomPacket outPacket;
    BottomToTopPacket inPacket;

    for (;;) {
        AppMode currentMode = globalState.getMode();
        if (currentMode == MODE_SLEEP) {
            vTaskDelay(pdMS_TO_TICKS(100));
            continue;
        }

        unsigned long now = millis();

        // -------------------------------------------------------------
        // 1. ODESÍLÁNÍ (HORNÍ -> DOLNÍ PANEL)
        // -------------------------------------------------------------
        bool hasChanged = globalState.popBottomNeedsTx();
        bool heartbeatTimeout = (now - lastSendTime >= 200);

        // Pošli pokud: Nastala změna NEBO vypršelo 200 ms od posledního odeslání
        if (hasChanged || heartbeatTimeout) {
            lastSendTime = now;

            // A) Zkopírujeme si aktuální stav ze SystemState
            SensorData data = globalState.getSensorData();

            // B) Naplníme odchozí paket
            outPacket.startByte = UART_FRAME_START_TOP_TO_BOTTOM; // 0xAA
            outPacket.currentMode = (uint8_t)globalState.getMode();
            outPacket.overrideAutonomy = globalState.isRemoteServoOverride(); // Plné řízení z telefonu, pokud je aktivní override
            
            outPacket.targetSmartServoAngle = data.smartServoAngle;
            outPacket.targetServoAngle = data.servoAngle;
            outPacket.targetContinuousServo = data.continuousServoSpeed;
            outPacket.targetMotorSpeed = data.motorSpeed;

            for (int i = 0; i < 8; i++) {
                outPacket.ledStrip[i] = data.ledStripBottom[i];
            }
            outPacket.ledBrightness = data.ledStripBottomBrightness;

            strncpy(outPacket.oledLine1, data.bottomOledLine1, 16);
            outPacket.oledLine1[16] = '\0';
            strncpy(outPacket.oledLine2, data.bottomOledLine2, 16);
            outPacket.oledLine2[16] = '\0';

            outPacket.endByte = UART_FRAME_END; // 0xFE

            // C) Spočítáme kontrolní součet ze všech datových bajtů před checksumem
            outPacket.checksum = calculateChecksum(
                (const uint8_t*)&outPacket, 
                sizeof(TopToBottomPacket) - 2 // Odečteme checksum a endByte
            );

            // D) Odešleme celý binární blok najednou
            SerialESP.write((const uint8_t*)&outPacket, sizeof(TopToBottomPacket));
        }

        // -------------------------------------------------------------
        // 2. PŘÍJEM (DOLNÍ -> HORNÍ PANEL)
        // -------------------------------------------------------------
        while (SerialESP.available() > 0) {
            // Kontrola případné textové zprávy Handshake (BOOT:READY)
            if (SerialESP.peek() == 'B') {
                String line = SerialESP.readStringUntil('\n');
                line.trim();
                if (line == "BOOT:READY") {
                    SerialESP.println("BOOT:START");
                    Serial.println("[UART] Spodni panel poslal BOOT:READY -> odesilam BOOT:START!");
                }
                continue;
            }

            // Pokud nemáme ještě celý paket v bufferu, počkáme na další data
            if (SerialESP.available() < sizeof(BottomToTopPacket)) {
                break;
            }

            // Kontrola synchronizačního startovního bajtu 0x55
            if (SerialESP.peek() != UART_FRAME_START_BOTTOM_TO_TOP) {
                SerialESP.read(); // Zahodíme poškozený bajt a hledáme začátek
                continue;
            }

            // Přečtení celého paketu naráz
            SerialESP.readBytes((uint8_t*)&inPacket, sizeof(BottomToTopPacket));

            // Kontrola kontrolního součtu XOR
            uint8_t calculatedCRC = calculateChecksum(
                (const uint8_t*)&inPacket, 
                sizeof(BottomToTopPacket) - 2
            );

            if (inPacket.endByte == UART_FRAME_END && inPacket.checksum == calculatedCRC) {
                // KONTROLA MANUÁLNÍHO ZÁSAHU NA DOLNÍM PANELU (potenciometr, switch2, joystick)
                if (globalState.checkAndHandleHardwareServoChange(inPacket.potentiometer, inPacket.switch2, inPacket.joyX, inPacket.joyY)) {
                    Serial.println("[PRIORITA] Fyzicky pohyb ovladaci na dolnim panelu -> vracim rizeni serv lokalnimu hardwaru!");
                }

                // DATA JSOU V POŘÁDKU -> Uložíme do SystemState
                globalState.updateJoystick(inPacket.joyX, inPacket.joyY, inPacket.joyBtn);
                globalState.updateDownButtons(
                    inPacket.btnDown[0], inPacket.btnDown[1], 
                    inPacket.btnDown[2], inPacket.btnDown[3], inPacket.btnDown[4]
                );
                globalState.updateEncoder(inPacket.encoderPos, inPacket.encoderDelta, inPacket.encoderBtn);
                globalState.updatePotentiometer(inPacket.potentiometer);
                globalState.updateSwitches(inPacket.switch1, inPacket.switch2);
                
                // Zpětná vazba z akčních členů (triggerTx = false, aby nevznikal UART ping-pong!)
                globalState.updateSmartServo(inPacket.currentSmartServoAngle, false);
                globalState.updateServo(inPacket.currentServoAngle, false);
                globalState.updateMotor(inPacket.currentMotorSpeed, false);
                globalState.updateContinuousServo(inPacket.currentContinuousServo, false);

                // Kontrola potvrzení módu: pokud spodní panel hlásí jiný mód než horní, pošleme paket znovu
                static unsigned long lastModeResyncTime = 0;
                AppMode expectedMode = globalState.getMode();
                if (expectedMode != MODE_SLEEP &&
                    inPacket.confirmedMode != (uint8_t)expectedMode &&
                    (now - lastModeResyncTime >= 100)) {
                    lastModeResyncTime = now;
                    globalState.requestBottomTx();
                }
            } else {
                Serial.println("[UART] Chyba kontrolniho souctu! Paket zahozen.");
            }
        }

        // -------------------------------------------------------------
        // Krátká neblokující prodleva (smyčka běží každých 10 ms)
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

// ---------------------------------------------------------
// 3. Task: Senzory a vstupy (Poběží na Core 1)
// ---------------------------------------------------------
void Task_Sensors(void *pvParameters) {
    Serial.print("Task_Sensors bezi na uvazku (Core): ");
    Serial.println(xPortGetCoreID());

    unsigned long lastSerialPrint = 0;
    unsigned long lastOtherSensors = 0;
    unsigned long lastUltrasonic = 0;
    unsigned long lastLcdUpdate = 0;
    unsigned long lastDhtUpdate = 0;

    // Prvotní kalibrace gyroskopu po zapnutí
    sensorManager.calibrateIMU();

    // Seznam všech 14 přepínatelných módů (mimo MODE_SLEEP)
    static const AppMode kSelectableModes[] = {
        MODE_MAIN,
        MODE_GYRO,
        MODE_DISTANCE,
        MODE_COLOR,
        MODE_LIGHT,
        MODE_LINE_FOLLOWER,
        MODE_SERVOS,
        MODE_GAME_SNAKE,
        MODE_GAME_FLAPPY,
        MODE_GAME_2048,
        MODE_GAME_TETRIS,
        MODE_WIFI_CONNECT,
        MODE_WIFI_RADAR,
        MODE_DOCS
    };
    static const int kNumSelectableModes = sizeof(kSelectableModes) / sizeof(kSelectableModes[0]);

    // Stavové proměnné pro rotační enkodér (rádio stanice)
    static int32_t lastEncoderPos = 0;
    static bool encoderInitialized = false;
    static int32_t accumulatedDelta = 0;
    static int lastStepDirection = 0;
    static unsigned long lastDirectionSwitchTime = 0;

    // Stavové proměnné pro horní fyzické tlačítko
    static bool lastBtnPressed = false;
    static uint32_t btnPressStartTime = 0;
    static bool longPressHandled = false;
    SensorData start = globalState.getSensorData();

    sensorManager.setLeds(0, 1, 0);
    AppMode prevSensorMode = globalState.getMode();
    

    for (;;) {
        unsigned long now = millis();
        SensorData currentSensors = globalState.getSensorData();
        AppMode currentMode = globalState.getMode();

        // -------------------------------------------------------------
        // 1. PŘEPÍNÁNÍ MÓDŮ ROTAČNÍM ENKODÉREM (RÁDIO STANICE)
        // -------------------------------------------------------------
        if (!encoderInitialized) {
            lastEncoderPos = currentSensors.encoderPos;
            encoderInitialized = true;
        }

        if (currentMode != MODE_SLEEP && currentSensors.encoderPos != lastEncoderPos) {
            int32_t diff = currentSensors.encoderPos - lastEncoderPos;
            lastEncoderPos = currentSensors.encoderPos;
            accumulatedDelta += diff;

            // Vyžadujeme akumulaci 2 pulzů pro přepnutí stanice (stabilní krok bez náhodného šumu)
            if (abs(accumulatedDelta) >= 2) {
                int direction = (accumulatedDelta > 0) ? 1 : -1;
                accumulatedDelta = 0; // Vyresetujeme střadač

                // Ochrana proti okamžitému kmitání tam a zpět (antireverzní filtr 250 ms)
                if (direction == -lastStepDirection && (now - lastDirectionSwitchTime < 250)) {
                    // Ignorujeme okamžitý falešný odraz zpět
                } else {
                    lastStepDirection = direction;
                    lastDirectionSwitchTime = now;

                    // Najdeme aktuální index módu
                    int currentIndex = 0;
                    for (int i = 0; i < kNumSelectableModes; i++) {
                        if (kSelectableModes[i] == currentMode) {
                            currentIndex = i;
                            break;
                        }
                    }

                    // Posuneme se přesně o 1 mód (doprava nebo doleva)
                    int newIndex = (currentIndex + direction + kNumSelectableModes) % kNumSelectableModes;
                    AppMode targetMode = kSelectableModes[newIndex];

                    Serial.printf("[ENCODER RADIO] Krok: %+d | Prepinam: %d -> %d\n", direction, (int)currentMode, (int)targetMode);
                    globalState.setMode(targetMode);
                    currentMode = targetMode; // Okamžitá aktualizace pro zbytek smyčky senzoru
                }
            }
        }

        // -------------------------------------------------------------
        // 2. GLOBÁLNÍ OBSLUHA HORNÍHO TLAČÍTKA A BZUČÁKU (PRO VŠECHNY MÓDY)
        // -------------------------------------------------------------
        bool isPressed = sensorManager.readTopButtonRaw();

        // A) Náběžná hrana stisku (uživatel právě zmáčkl tlačítko)
        if (isPressed && !lastBtnPressed) {
            btnPressStartTime = now;
            longPressHandled = false;
        }

        // B) Dlouhé podržení (>= 1000 ms) -> Přechod do SLEEP módu
        if (isPressed && !longPressHandled) {
            if (now - btnPressStartTime >= 1000) {
                longPressHandled = true;
                Serial.println("[BTN] 1s podrzeni horniho tlacitka -> SLEEP");
                #ifdef ENABLE_BUZZER
                sensorManager.beep(1200, 150); // Hlubší tón při uspání
                vTaskDelay(pdMS_TO_TICKS(160)); // Necháme tón doznít před přechodem do spánku
                #endif
                globalState.setInfoOverlay(false);
                globalState.setMode(MODE_SLEEP);
                currentMode = MODE_SLEEP;
            }
        }

        // C) Sestupná hrana (uživatel tlačítko pustil) -> Krátký stisk INFO (1: mod -> 2: obecne -> 0: zavrit)
        if (!isPressed && lastBtnPressed) {
            // Pouze pokud to nebyl dlouhý stisk pro sleep a trval alespoň 40 ms (debounce)
            if (!longPressHandled && (now - btnPressStartTime >= 40)) {
                const uint8_t nextPage = globalState.cycleInfoPage();
                Serial.printf("[BTN] Kratky stisk INFO -> stranka %u\n", static_cast<unsigned>(nextPage));
                #ifdef ENABLE_BUZZER
                sensorManager.beep(2400, 60); // Krátké potvrzovací pípnutí
                #endif
            }
        }
        lastBtnPressed = isPressed;

        // Přechod mezi módy: řízení LED nad vzdálenostními senzory a LED barevného senzoru TCS34725
        if (currentMode != prevSensorMode) {
            auto isGameMode = [](AppMode m) {
                return m == MODE_GAME_SNAKE || m == MODE_GAME_FLAPPY ||
                       m == MODE_GAME_2048  || m == MODE_GAME_TETRIS;
            };
            bool nowGame = isGameMode(currentMode);
            bool wasGame = isGameMode(prevSensorMode);
            bool nowTcsOff = (currentMode == MODE_LIGHT) || nowGame;
            bool wasTcsOff = (prevSensorMode == MODE_LIGHT) || wasGame;

            if (currentMode == MODE_LIGHT) {
                uint32_t offLeds[8] = {0};
                sensorManager.setLedStrip(offLeds, 0);
                sensorManager.readPhotoresistors();
            }
            if (nowTcsOff) {
                sensorManager.setColorSensorLed(false);
            } else if (wasTcsOff && currentMode != MODE_SLEEP) {
                sensorManager.setColorSensorLed(true);
            }

            if (nowGame) {
                sensorManager.setLeds(false, false, false);
            } else if (wasGame && currentMode != MODE_SLEEP) {
                SensorData d = globalState.getSensorData();
                sensorManager.setLeds(d.led_ir, d.led_ult, d.led_laser);
            }

            prevSensorMode = currentMode;
        }

        // Vzorkování a integrace IMU (LSM6DS3) každých 10 ms pro všechny aktivní módy
        if (currentMode != MODE_SLEEP) {
            sensorManager.readIMU();
        }

        // -------------------------------------------------------------
        // VÝKONNÁ LOGIKA PODLE AKTUÁLNÍHO MÓDU (State Machine)
        // -------------------------------------------------------------
        switch (currentMode) {


            // =======================================================
            case MODE_MAIN: {
                handleClassicSensors(now);
                break;
            }

            // =======================================================
            case MODE_GYRO: {
                // 1. Klasické věci: 7-segmentovka, barevný pásek i DHT běží standardně;
                // LCD displej máme vypnutý, protože na něm chceme úhly gyroskopu!
                handleClassicSensors(now, true, true, false);

                // 2. Vlastní specifické zobrazení gyroskopu na LCD 1602 (každých 250 ms)
                static unsigned long lastGyroLcd = 0;
                if (now - lastGyroLcd >= 250) {
                    lastGyroLcd = now;
                    SensorData data = globalState.getSensorData();
                    char l1[17], l2[17];
                    snprintf(l1, sizeof(l1), "X:%+5.1f Y:%+5.1f", data.gyroX, data.gyroY);
                    if (data.imuShock) {
                        snprintf(l2, sizeof(l2), "!DRBNUTI!  %3.1fg", data.imuShockG);
                    } else {
                        snprintf(l2, sizeof(l2), "Z:%+5.1f  [KLID]", data.gyroZ);
                    }
                    sensorManager.writeLCD1602(String(l1), String(l2));
                }

                break;
            }


            // =======================================================
            case MODE_DISTANCE: {
                handleClassicSensors(now);
                break;
            }

            // =======================================================
            case MODE_COLOR: {
                handleClassicSensors(now);
                break;
            }

            // =======================================================
            case MODE_LIGHT: {
                // Klasické funkce běží, ale horní LED pásek i bílá LED TCS34725 zůstávají vypnuté
                handleClassicSensors(now, true, false, true);
                static unsigned long lastLightPhotoRead = 0;
                if (now - lastLightPhotoRead >= 40) {
                    lastLightPhotoRead = now;
                    sensorManager.readPhotoresistors();
                }
                break;
            }


            // =======================================================
            case MODE_LINE_FOLLOWER: {
                // V módu čáry běží klasické senzory, ale LED pásek vypneme (řídí si ho MODE_LINE_FOLLOWER)
                handleClassicSensors(now, true, false, true);
                break;
            }


            // =======================================================
            case MODE_SERVOS: {
                handleClassicSensors(now);
                break;
            }

            // =======================================================
            case MODE_GAME_SNAKE: {
                static int step_led_counter = 3;

                if (now - lastLcdUpdate >= 250) {
                    lastLcdUpdate = now;
                    char l2[17];
                    snprintf(l2, sizeof(l2), "S:%-3d  BEST:%-3d", snake.getScore(), bestScoreSnake);
                    sensorManager.writeLCD1602("HRA: HAD (SNAKE)", String(l2));
                }
                if(now - lastOtherSensors >= 400) {
                    lastOtherSensors = now;
                    uint32_t leds[8] = {0};
                    int appleIndex = 7; // Jablko na konci pásku (červená)
                    leds[appleIndex] = 0xFF0000;

                    step_led_counter++;
                    if(step_led_counter > 6) step_led_counter = 0;

                    // Hlava a tělo hada lezou od 0 k 6
                    int head = step_led_counter;
                    int body1 = head -1;
                    int body2 = head -2;

                    
                    if(body1 >= 0) leds[body1] = 0x008800; // Tělo tmavší zelená
                    if(body2 >= 0) leds[body2] = 0x003300;

                    leds[head]  = 0x00FF00; // Hlava jasně zelená

                    // Zápis na horní pásek (jemná intenzita):
                    sensorManager.setLedStrip(leds, 8);

                }

                 // Vestavěná RGB LED na desce:
                if (snake.isGameOver()) {
                    sensorManager.setBuiltinRgb(15, 0, 0);  // Jemná červená při Game Over
                } else {
                    sensorManager.setBuiltinRgb(0, 5, 0);   // Jemná zelená při hře
                }

                #if defined(ENABLE_7SEG_GAME_TEXT) && ENABLE_7SEG_GAME_TEXT
                                sensorManager.set7Segment(snake.getScore());
                #endif
                    
                break;
            }


            // =======================================================
            case MODE_GAME_FLAPPY: {
                // 1. Znakový LCD 1602 displej (každých 250 ms)
                if (now - lastLcdUpdate >= 250) {
                    lastLcdUpdate = now;
                    char l2[17];
                    snprintf(l2, sizeof(l2), "S:%-3d  BEST:%-3d", flappy.getScore(), bestScoreFlappy);
                    sensorManager.writeLCD1602("HRA: FLAPPY BIRD", String(l2));
                }

                // 2. Horní LED pásek: žlutý bod (ptáček) se posouvá, proti němu jdou 2 zelené body (trubky), pak se vymění a jdou zpět
                if (now - lastOtherSensors >= 140) {
                    lastOtherSensors = now;
                    static int birdPos = 0;
                    static int birdDir = 1;
                    static int pipePos = 6;
                    static int pipeDir = -1;

                    uint32_t stripLeds[8] = {0};

                    // Překážka: 2 zelené body
                    if (pipePos >= 0 && pipePos < 8) stripLeds[pipePos] = 0x00FF00;
                    if (pipePos + 1 >= 0 && pipePos + 1 < 8) stripLeds[pipePos + 1] = 0x00FF00;

                    // Ptáček: 1 žlutý bod (má přednost)
                    if (birdPos >= 0 && birdPos < 8) stripLeds[birdPos] = 0xFFFF00;

                    sensorManager.setLedStrip(stripLeds, 8); // Jemná intenzita 8

                    birdPos += birdDir;
                    pipePos += pipeDir;

                    if (birdPos >= 7 && pipePos <= -1) {
                        birdDir = -1;
                        pipeDir = 1;
                    } else if (birdPos <= 0 && pipePos >= 6) {
                        birdDir = 1;
                        pipeDir = -1;
                    }
                }

                // 3. Vestavěná RGB LED na desce: zelená při hře, červená při Game Over
                if (flappy.getGameOver()) {
                    sensorManager.setBuiltinRgb(15, 0, 0);  // Jemná červená při Game Over
                } else {
                    sensorManager.setBuiltinRgb(0, 5, 0);   // Jemná zelená při hře
                }

                #if defined(ENABLE_7SEG_GAME_TEXT) && ENABLE_7SEG_GAME_TEXT
                                sensorManager.set7Segment(flappy.getScore());
                #endif
                break;
            }


            // =======================================================
            case MODE_GAME_2048: {
                // 1. Znakový LCD 1602 displej (každých 250 ms)
                if (now - lastLcdUpdate >= 250) {
                    lastLcdUpdate = now;
                    char l2[17];
                    snprintf(l2, sizeof(l2), "S:%-4d BEST:%-4d", g2048.getScore(), bestScore2048);
                    sensorManager.writeLCD1602("HRA: 2048", String(l2));
                }

                // 2. Horní LED pásek: svítí v barvě nejvyšší aktuálně získané hodnoty (dlaždice) na ploše
                if (now - lastOtherSensors >= 100) {
                    lastOtherSensors = now;
                    int maxTile = g2048.getMaxTile();
                    uint32_t tileColor = 0x00FFFF; // default pro 2
                    switch (maxTile) {
                        case 2:    tileColor = 0x00FFFF; break; // Azurová (Cyan)
                        case 4:    tileColor = 0x0000FF; break; // Sytá modrá
                        case 8:    tileColor = 0x00FF00; break; // Jasná zelená
                        case 16:   tileColor = 0xFFFF00; break; // Žlutá
                        case 32:   tileColor = 0xFFA500; break; // Oranžová
                        case 64:   tileColor = 0xFF0000; break; // Červená
                        case 128:  tileColor = 0xFF00FF; break; // Purpurová / Magenta
                        case 256:  tileColor = 0xFF1493; break; // Sytě růžová (Deep Pink)
                        case 512:  tileColor = 0x00FF80; break; // Jarní mořská zelená (Spring Green)
                        case 1024: tileColor = 0x80FF00; break; // Limetková (Chartreuse)
                        case 2048: tileColor = 0xFFD700; break; // Zlatá (Gold)
                        default:   tileColor = 0xFFFFFF; break; // Bílá
                    }
                    sensorManager.setLedStripColor(tileColor, 8); // Jemná intenzita 8
                }

                // 3. Vestavěná RGB LED na desce: zelená při hře, červená při Game Over
                if (g2048.getState() == G2048_GAME_OVER) {
                    sensorManager.setBuiltinRgb(15, 0, 0);  // Jemná červená při Game Over
                } else {
                    sensorManager.setBuiltinRgb(0, 5, 0);   // Jemná zelená při hře
                }

                #if defined(ENABLE_7SEG_GAME_TEXT) && ENABLE_7SEG_GAME_TEXT
                                sensorManager.set7Segment(g2048.getScore());
                #endif
                break;
            }


            // =======================================================
            case MODE_GAME_TETRIS: {
                // 1. Znakový LCD 1602 displej (každých 250 ms)
                if (now - lastLcdUpdate >= 250) {
                    lastLcdUpdate = now;
                    char l2[17];
                    snprintf(l2, sizeof(l2), "S:%-4d BEST:%-4d", tetris.getScore(), bestScoreTetris);
                    sensorManager.writeLCD1602("HRA: TETRIS", String(l2));
                }

                // 2. Horní LED pásek: nízkou intenzitou rozsvícený barvou aktuálního padajícího dílku
                if (now - lastOtherSensors >= 100) {
                    lastOtherSensors = now;

                    // 0: I (Azurová), 1: J (Modrá), 2: L (Oranžová), 3: O (Žlutá), 4: S (Zelená), 5: T (Fialová), 6: Z (Červená)
                    static const uint32_t BARVY_STRIP[7] = {
                        0x00FFFF, // 0: I - Azurová
                        0x0000FF, // 1: J - Modrá
                        0xFFA500, // 2: L - Oranžová
                        0xFFFF00, // 3: O - Žlutá
                        0x00FF00, // 4: S - Zelená
                        0x800080, // 5: T - Fialová
                        0xFF0000  // 6: Z - Červená
                    };

                    int curType = tetris.getCurrentType();
                    uint32_t barvaDilku = (curType >= 0 && curType < 7) ? BARVY_STRIP[curType] : 0x00FFFF;

                    // Velmi jemná nízká intenzita (brightness = 5 z 255 pro neoslňující svit)
                    sensorManager.setLedStripColor(barvaDilku, 5);
                }

                // 3. Vestavěná RGB LED na desce (Zelená jemně svítící při hře, Červená při Game Over)
                if (tetris.isGameOver()) {
                    sensorManager.setBuiltinRgb(15, 0, 0);  // Jemná červená při Game Over
                } else {
                    sensorManager.setBuiltinRgb(0, 5, 0);   // Jemná zelená, minimální intenzita při hře
                }

                #if defined(ENABLE_7SEG_GAME_TEXT) && ENABLE_7SEG_GAME_TEXT
                                sensorManager.set7Segment(tetris.getScore());
                #endif
                break;
            }


            // =======================================================
            case MODE_WIFI_CONNECT: {
                handleClassicSensors(now);
                SensorData wifiConnData = globalState.getSensorData();
                static bool lastWifiConnJoyBtn = false;
                static unsigned long lastWifiConnTickMs = 0;
                if (now - lastWifiConnTickMs > 200) {
                    lastWifiConnJoyBtn = wifiConnData.joyBtn;
                }
                lastWifiConnTickMs = now;
                if (wifiConnData.joyBtn && !lastWifiConnJoyBtn &&
                    !globalState.isInfoActive() &&
                    wifiConnData.wifiStationsCount > 0 && !wifiConnData.wifiRssi1mCalibrating) {
                    #ifdef ENABLE_BUZZER
                    sensorManager.beep(1800, 60);
                    #endif
                    globalState.requestRssi1mCalibration();
                }
                lastWifiConnJoyBtn = wifiConnData.joyBtn;
                break;
            }

            // =======================================================
            case MODE_WIFI_RADAR: {
                handleClassicSensors(now);
                SensorData wifiDetData = globalState.getSensorData();
                static bool lastWifiDetJoyBtn = false;
                static unsigned long lastWifiDetTickMs = 0;
                if (now - lastWifiDetTickMs > 200) {
                    lastWifiDetJoyBtn = wifiDetData.joyBtn;
                }
                lastWifiDetTickMs = now;
                if (wifiDetData.joyBtn && !lastWifiDetJoyBtn &&
                    !globalState.isInfoActive() &&
                    wifiDetData.wifiStationsCount > 0 && !wifiDetData.wifiCsiCalibrating) {
                    #ifdef ENABLE_BUZZER
                    sensorManager.beep(2000, 50);
                    #endif
                    globalState.requestWifiCalibration();
                }
                lastWifiDetJoyBtn = wifiDetData.joyBtn;
                break;
            }

            // =======================================================
            case MODE_DOCS: {
                handleClassicSensors(now);
                break;
            }

            // =======================================================
            case MODE_SLEEP: {
                vTaskDelay(pdMS_TO_TICKS(100));
                continue;
            }


            // =======================================================
            default: {
                // Kompletní obsluha všech klasických periferií:
                // - 7-segmentový displej + indikační LEDky (Laser, IR vzdálenost, IR překážka, Ultrazvuk)
                // - Horní LED pásek v barvě TCS34725 + adaptivní přísvit bílé LED
                // - Ultrazvuk HC-SR04
                // - DHT teplota a vlhkost
                // - Znakový I2C LCD 1602 (teplota/vlhkost + vzdálenost / stav překážky)
                handleClassicSensors(now);
                break;
            }
        }

        // -------------------------------------------------------------
        // 6. PERIODICKÝ VÝPIS TELEMETRIE NA SÉRIOVÝ MONITOR (každých 1000 ms)
        // -------------------------------------------------------------
        if (now - lastSerialPrint >= 1000) {
            lastSerialPrint = now;
            SensorData data = globalState.getSensorData();
            bool led_ir    = data.irObstacle;
            bool led_ult   = (data.ultrasonicDistanceCm > 0 && data.ultrasonicDistanceCm < 40.0f);
            bool led_laser = (data.laserDistanceMm > 0 && data.laserDistanceMm < 300);

            Serial.println("\n========== [TELEMETRIE HORNI PANEL] ==========");
            Serial.printf("  DHT11:        Teplota: %.1f °C | Vlhkost: %.1f %%\n", data.temperature, data.humidity);
            Serial.printf("  Laser VL53:   %d mm\n", data.laserDistanceMm);
            Serial.printf("  Ultrazvuk:    %.1f cm\n", data.ultrasonicDistanceCm);
            Serial.printf("  IR1 (vzdal.): %.1f cm (ADC2_CH9 GPIO 20 = %d)\n", data.irDistanceCm, analogRead(PIN_IR1));
            Serial.printf("  IR2 (prekazka): %s (GPIO 38)\n", data.irObstacle ? "PREKAZKA!" : "CISTO");
            Serial.printf("  LEDky nad senz: IR(D1)=%d | ULT(D4)=%d | LASER(D5)=%d\n", led_ir, led_ult, led_laser);
            Serial.printf("  Fotorezistory: LDR1 (pin 1)=%d | LDR2 (pin 2)=%d\n", data.photo1, data.photo2);
            Serial.printf("  Barevny TCS:  R=%d, G=%d, B=%d, Clear=%d\n", data.colorR, data.colorG, data.colorB, data.colorClear);
            Serial.printf("  Uhy IMU:      Roll(X)=%.1f° | Pitch(Y)=%.1f° | Yaw(Z)=%.1f°\n",
                          data.gyroX, data.gyroY, data.gyroZ);
            Serial.printf("  Zrychleni:    Ax=%.2f g, Ay=%.2f g, Az=%.2f g\n",
                          data.accelX, data.accelY, data.accelZ);
            Serial.printf("  Otres / Tap:  %s (%.2f g)\n",
                          data.imuShock ? ">>> DRBNUTI DETEKOVANO! <<<" : "Klid", data.imuShockG);
            Serial.printf("  Tlacitko TOP: %s\n", data.btnTop ? "STISKNUTO" : "VOLNO");
            Serial.printf("  Dolni panel (UART): Pot: %4d | Joy: X=%4d, Y=%4d, Btn=%d | Tlacitka: [L:%d C:%d R:%d U:%d D:%d] | Enc: %d\n",
                          data.potentiometer, data.joyX, data.joyY, data.joyBtn,
                          data.btnDown[BTN_DOWN_LEFT], data.btnDown[BTN_DOWN_CENTER], data.btnDown[BTN_DOWN_RIGHT],
                          data.btnDown[BTN_DOWN_UP], data.btnDown[BTN_DOWN_DOWN],
                          data.encoderPos);
            Serial.println("================================================");
        }

        vTaskDelay(pdMS_TO_TICKS(10)); // 10 ms takt pro rychlou integraci gyroskopu
    }
}

// ---------------------------------------------------------
// 4. Task: Displej a State Machine (Poběží na Core 1)
// ---------------------------------------------------------
void Task_Display_UI(void *pvParameters) {
    Serial.print("Task_Display_UI bezi na uvazku (Core): ");
    Serial.println(xPortGetCoreID());
    unsigned long casPoslednihoKroku = 0;
    AppMode prevDisplayMode = MODE_SLEEP;
    byte delay = 50; // Defaultní zpoždění mezi překresleními (20 fps)

    for (;;) {
        // 1. Zjistíme, v jakém stavu se kufr zrovna nachází
        AppMode currentMode = globalState.getMode();
        bool modeJustChanged = (currentMode != prevDisplayMode);
        prevDisplayMode = currentMode;

        // Tajný Dual-Boot spouštěč DOOM (SW1 + SW2 + LEFT + RIGHT + CENTER po dobu 1.5 s)
        if (currentMode != MODE_SLEEP) {
            static unsigned long doomComboStartMs = 0;
            static unsigned long doomRetryBlockUntilMs = 0;
            SensorData doomInput = globalState.getSensorData();
            bool doomComboHeld = doomInput.switch1 && doomInput.switch2 &&
                                 doomInput.btnDown[BTN_DOWN_LEFT] &&
                                 doomInput.btnDown[BTN_DOWN_RIGHT] &&
                                 doomInput.btnDown[BTN_DOWN_CENTER];
            if (doomComboHeld && (millis() >= doomRetryBlockUntilMs)) {
                if (doomComboStartMs == 0) {
                    doomComboStartMs = millis();
                } else if (millis() - doomComboStartMs >= 1500) {
                    doomComboStartMs = 0;
                    doomRetryBlockUntilMs = millis() + 3000;
                    launchDoomPartition();
                    prevDisplayMode = MODE_SLEEP; // Vynuti prekresleni, pokud ota_1 chybelo
                    continue;
                }
            } else {
                doomComboStartMs = 0;
            }
        }

        // 2. Potřebujeme kompletně překreslit obrazovku? 
        // (Vlajka je true jen těsně po přepnutí stavu nebo stisku tlačítka)
        bool needsFullRedraw = globalState.popUiNeedsUpdate();

        // Stav scrollovani a strankovani univerzalniho INFO overlay
        static bool infoWasActive = false;
        static uint8_t infoPrevPage = 0;
        static AppMode infoPrevMode = MODE_MAIN;
        static int infoScrollOffset = 0;
        static int infoPrevScrollOffset = -1;
        static bool infoLastUp = false;
        static bool infoLastDown = false;
        static unsigned long infoHoldStartMs = 0;
        static unsigned long infoLastRepeatMs = 0;

        // Vykreslujeme univerzální INFO overlay?
        bool infoActive = globalState.isInfoActive();
        if (infoActive) {
            uint8_t curPage = globalState.getInfoPage();
            if (curPage == 0) {
                curPage = 1;
                globalState.setInfoPage(1);
            }

            if (!infoWasActive || curPage != infoPrevPage || currentMode != infoPrevMode) {
                infoScrollOffset = 0;
                infoHoldStartMs = 0;
                infoLastRepeatMs = 0;
            }

            // Texty pro aktivni INFO stranku (1 = aktualni mod, 2 = obecne info)
            // Ciste 7-bit ASCII (size=2: titulek <= 18 znaku, radek <= 23 znaku)
            const char* infoTitle = "NAPOVEDA";
            const InfoLine* infoLines = nullptr;
            int infoCount = 0;

            if (curPage == 2) {
                static const InfoLine kObecne[] = {
                    {"ENKODER",  "Prepina mody"},
                    {"INFO",     "1x Mod  2x Obec"},
                    {"INFO",     "3x Zavre info"},
                    {"INFO 1s",  "Uspi box"},
                    {"BUZENI",   "Pohyb boxu/INFO"},
                    {"RESET",    "Restartuje box"},
                    {"POWER",    "Vypne napajeni"},
                    {"WI-FI",    "ESP-Demo-Box"},
                    {"WEB",      "192.168.4.1"},
                    {"QR",       "Ve Wi-Fi modu"},
                    {"L/S/R",    "7seg IR/ULT/Las"},
                    {"UP/DOWN",  "Posun v INFO"},
                    {"SKORE",    "Hry na LCD 1602"},
                };
                infoTitle = "OBECNE INFO";
                infoLines = kObecne;
                infoCount = sizeof(kObecne) / sizeof(kObecne[0]);
            } else {
                switch (currentMode) {
                    case MODE_MAIN: {
                        static const InfoLine kLines[] = {
                            {"PREHL.",   "Zive data cidel"},
                            {"POT",      "Klasicke servo"},
                            {"JOY X",    "Lin.posun+doraz"},
                            {"SW2",      "Chytre servo"},
                            {"L/S/R",    "7seg IR/ULT/Las"},
                            {"BARVA",    "Ridi horni LED"},
                        };
                        infoTitle = "HLAVNI MENU";
                        infoLines = kLines;
                        infoCount = sizeof(kLines) / sizeof(kLines[0]);
                        break;
                    }
                    case MODE_GYRO: {
                        static const InfoLine kLines[] = {
                            {"IMU",      "LSM6DS3 6-osy"},
                            {"DISPL.",   "3D model a osy"},
                            {"POHYB",    "Naklon otaci 3D"},
                            {"DATA",     "Uhly X, Y, Z"},
                            {"OTRESY",   "Detekce narazu"},
                            {"JINAK",    "Stejne jak MAIN"},
                        };
                        infoTitle = "GYROSKOP";
                        infoLines = kLines;
                        infoCount = sizeof(kLines) / sizeof(kLines[0]);
                        break;
                    }
                    case MODE_DISTANCE: {
                        static const InfoLine kLines[] = {
                            {"DISPL.",   "Graf 3 senzoru"},
                            {"LEFT",     "IR senzor (7sg)"},
                            {"S",        "Ultrazvuk (7sg)"},
                            {"RIGHT",    "Laser ToF (7sg)"},
                            {"JINAK",    "Stejne jak MAIN"},
                        };
                        infoTitle = "MERENI VZDAL.";
                        infoLines = kLines;
                        infoCount = sizeof(kLines) / sizeof(kLines[0]);
                        break;
                    }
                    case MODE_COLOR: {
                        static const InfoLine kLines[] = {
                            {"SENZOR",   "TCS34725 RGBC"},
                            {"DISPL.",   "RGB + ColorWheel"},
                            {"PASEK",    "Sviti barvou"},
                            {"LED RGB",  "Prisvit (PWM)"},
                            {"TIP",      "Priloz predmet"},
                            {"JINAK",    "Stejne jak MAIN"},
                        };
                        infoTitle = "BAREVNY SENZOR";
                        infoLines = kLines;
                        infoCount = sizeof(kLines) / sizeof(kLines[0]);
                        break;
                    }
                    case MODE_LIGHT: {
                        static const InfoLine kLines[] = {
                            {"CIDLA",    "2x fotorezistor"},
                            {"DISPL.",   "Uhel a slunce"},
                            {"PASEK",    "OFF (bez sumu)"},
                            {"LED RGB",  "OFF (bez sumu)"},
                            {"JINAK",    "Stejne jak MAIN"},
                        };
                        infoTitle = "SVETELNY MOD";
                        infoLines = kLines;
                        infoCount = sizeof(kLines) / sizeof(kLines[0]);
                        break;
                    }
                    case MODE_LINE_FOLLOWER: {
                        static const InfoLine kLines[] = {
                            {"SENZOR",   "IR senzor"},
                            {"DISPL.",   "Detekce povrchu"},
                            {"PASEK",    "Bila = sviti"},
                            {nullptr,    "Cerna = zhasne"},
                            {"JINAK",    "Stejne jak MAIN"},
                        };
                        infoTitle = "SLEDOVANI CARY";
                        infoLines = kLines;
                        infoCount = sizeof(kLines) / sizeof(kLines[0]);
                        break;
                    }
                    case MODE_SERVOS: {
                        static const InfoLine kLines[] = {
                            {"SIMUL.",   "Pohyb robot."},
                            {nullptr,    "ramene na display"},
                            {"OVLAD.",   "JOY, tlacitka"},
                            {nullptr,    "a potenciometr"},
                            {"POT",      "Klasicke 180st"},
                            {"SW2/JOY",  "Chytre LX-16A"},
                            {"lin.poh",    "V modu nehybne"},
                        };
                        infoTitle = "OVLADANI SERV";
                        infoLines = kLines;
                        infoCount = sizeof(kLines) / sizeof(kLines[0]);
                        break;
                    }
                    case MODE_GAME_SNAKE: {
                        static const InfoLine kLines[] = {
                            {"OVLAD.",   "JOY / tlacitka"},
                            {nullptr,    "UP, DOWN, LEFT, RIGHT"},
                            {"RESET",    "JOY stisk (hra)"},
                            {"REKORD",   "JOY+S vynuluje"},
                            {"SW1",      "Autopilot"},
                            {"SKORE",    "Na LCD 1602"},
                            {"PASEK",    "Motiv hry LED"},
                        };
                        infoTitle = "HRA HAD (SNAKE)";
                        infoLines = kLines;
                        infoCount = sizeof(kLines) / sizeof(kLines[0]);
                        break;
                    }
                    case MODE_GAME_FLAPPY: {
                        static const InfoLine kLines[] = {
                            {"SKOK",     "Tlacitka"},
                            {"RESET",    "JOY stisk (hra)"},
                            {"REKORD",   "JOY+S vynuluje"},
                            {"SW1",      "Autopilot"},
                            {"SKORE",    "Na LCD 1602"},
                            {"PASEK",    "Motiv hry LED"},
                        };
                        infoTitle = "FLAPPY BIRD";
                        infoLines = kLines;
                        infoCount = sizeof(kLines) / sizeof(kLines[0]);
                        break;
                    }
                    case MODE_GAME_2048: {
                        static const InfoLine kLines[] = {
                            {"POSUN",    "JOY / tlacitka"},
                            {nullptr,    "UP, DOWN, LEFT, RIGHT"},
                            {"RESET",    "JOY stisk (hra)"},
                            {"REKORD",   "JOY+S vynuluje"},
                            {"SW1",      "Autopilot"},
                            {"SKORE",    "Na LCD 1602"},
                            {"PASEK",    "Motiv hry LED"},
                        };
                        infoTitle = "HRA 2048";
                        infoLines = kLines;
                        infoCount = sizeof(kLines) / sizeof(kLines[0]);
                        break;
                    }
                    case MODE_GAME_TETRIS: {
                        static const InfoLine kLines[] = {
                            {"OVLAD.",   "Tlacitka"},
                            {nullptr,    "UP, DOWN, LEFT, RIGHT"},
                            {"S",        "Rychly dopad"},
                            {"RESET",    "JOY stisk (hra)"},
                            {"REKORD",   "JOY+S vynuluje"},
                            {"SW1",      "Autopilot"},
                            {"SKORE",    "Na LCD 1602"},
                            {"PASEK",    "Motiv hry LED"},
                        };
                        infoTitle = "TETRIS";
                        infoLines = kLines;
                        infoCount = sizeof(kLines) / sizeof(kLines[0]);
                        break;
                    }
                    case MODE_WIFI_CONNECT: {
                        static const InfoLine kLines[] = {
                            {"SIT",      "ESP-Demo-Box"},
                            {"WEB",      "192.168.4.1"},
                            {"QR",       "Naskenuj mobilem"},
                            {"OVLAD.",   "Prepina mody"},
                            {"SIMUL.",   "JOY, tl. a serva"},
                            {"DATA",     "Prehled senzoru"},
                            {"DETEKCE",  "Pohyb i dalka"},
                            {"JINAK",    "Stejne jak MAIN"},
                        };
                        infoTitle = "WI-FI SPOJENI";
                        infoLines = kLines;
                        infoCount = sizeof(kLines) / sizeof(kLines[0]);
                        break;
                    }
                    case MODE_WIFI_RADAR: {
                        static const InfoLine kLines[] = {
                            {"RADAR",    "Wi-Fi CSI + RSSI"},
                            {"POHYB",    "Rozpozna ze zmen"},
                            {nullptr,    "elmag. vln (CSI)"},
                            {"VZDAL.",   "Odhad z RSSI"},
                            {"PRIPOJ",   "Mobil na Wi-Fi"},
                            {"SIT",      "ESP-Demo-Box"},
                            {"JINAK",    "Stejne jak MAIN"},
                        };
                        infoTitle = "WI-FI RADAR";
                        infoLines = kLines;
                        infoCount = sizeof(kLines) / sizeof(kLines[0]);
                        break;
                    }
                    case MODE_DOCS: {
                        static const InfoLine kLines[] = {
                            {"DOKUM.",   "Fotky a texty"},
                            {nullptr,    "z vyvoje prace"},
                            {"OBSAH",    "Popis boxu"},
                            {"LIST.",    "LEFT/RIGHT,JOY X"},
                            {"JINAK",    "Stejne jak MAIN"},
                        };
                        infoTitle = "DOKUMENTACE";
                        infoLines = kLines;
                        infoCount = sizeof(kLines) / sizeof(kLines[0]);
                        break;
                    }
                    default: {
                        static const InfoLine kLines[] = {
                            {"INFO",     "Napoveda modu"},
                        };
                        infoTitle = "NAPOVEDA";
                        infoLines = kLines;
                        infoCount = sizeof(kLines) / sizeof(kLines[0]);
                        break;
                    }
                }
            }

            const int maxScroll = (infoCount > GraphicsManager::INFO_VISIBLE_ROWS)
                                      ? (infoCount - GraphicsManager::INFO_VISIBLE_ROWS)
                                      : 0;

            const SensorData infoSensors = globalState.getSensorData();
            const bool upPressed = infoSensors.btnDown[BTN_DOWN_UP];
            const bool downPressed = infoSensors.btnDown[BTN_DOWN_DOWN];
            const unsigned long nowMs = millis();

            if (!infoWasActive) {
                infoLastUp = upPressed;
                infoLastDown = downPressed;
            }

            int delta = 0;
            if (upPressed && !downPressed) {
                if (!infoLastUp) {
                    delta = -1;
                    infoHoldStartMs = nowMs;
                    infoLastRepeatMs = nowMs;
                } else if (nowMs - infoHoldStartMs >= 350 && nowMs - infoLastRepeatMs >= 150) {
                    delta = -1;
                    infoLastRepeatMs = nowMs;
                }
            } else if (downPressed && !upPressed) {
                if (!infoLastDown) {
                    delta = 1;
                    infoHoldStartMs = nowMs;
                    infoLastRepeatMs = nowMs;
                } else if (nowMs - infoHoldStartMs >= 350 && nowMs - infoLastRepeatMs >= 150) {
                    delta = 1;
                    infoLastRepeatMs = nowMs;
                }
            } else {
                infoHoldStartMs = 0;
            }
            infoLastUp = upPressed;
            infoLastDown = downPressed;

            infoScrollOffset += delta;
            if (infoScrollOffset < 0) infoScrollOffset = 0;
            if (infoScrollOffset > maxScroll) infoScrollOffset = maxScroll;

            if (needsFullRedraw || !infoWasActive || curPage != infoPrevPage ||
                currentMode != infoPrevMode || infoScrollOffset != infoPrevScrollOffset) {
                gfx.drawInfoOverlay(infoTitle, curPage, infoLines, infoCount, infoScrollOffset);
            }

            infoWasActive = true;
            infoPrevPage = curPage;
            infoPrevMode = currentMode;
            infoPrevScrollOffset = infoScrollOffset;

            vTaskDelay(pdMS_TO_TICKS(50));
            continue; // Nepokračujeme do vykreslování aktivního módu
        }

        if (infoWasActive) {
            infoWasActive = false;
            infoPrevPage = 0;
            infoScrollOffset = 0;
            infoPrevScrollOffset = -1;
            infoLastUp = false;
            infoLastDown = false;
            infoHoldStartMs = 0;
            infoLastRepeatMs = 0;
        }

        // 3. Vykreslujeme podle módu
        switch (currentMode) {
            
            // =======================================================
            case MODE_MAIN: {
                delay = 40; // 25 fps
                {
                    SensorData data = globalState.getSensorData();

                    // Barevná paleta pro Dark Telemetry HUD
                    const uint16_t COLOR_BG       = 0x0863; // #060e17 velmi tmavá modročerná
                    const uint16_t COLOR_CARD_BG  = 0x08C5; // #0a1828 tmavá modrá
                    const uint16_t COLOR_BORDER   = 0x31A6; // #30363d šedý rámeček
                    const uint16_t COLOR_CYAN     = 0x073F; // #00e5ff azurová
                    const uint16_t COLOR_YELLOW   = 0xFFE0; // TFT_YELLOW (#fce803)
                    const uint16_t COLOR_GREEN    = 0x07E0; // Zelená (#00ff66)
                    const uint16_t COLOR_RED      = 0xF9A6; // Červená (#ff3366)
                    const uint16_t COLOR_BLUE_ACC = 0x5D5F; // Modrá (#58a6ff)
                    const uint16_t COLOR_TEXT_MUT = 0x8CD1; // Tlumená šedá (#8b949e)

                    // Statické proměnné pro detekci změn
                    static int lastPhotoL = -1;
                    static int lastPhotoR = -1;
                    static int lastPot = -1;
                    static int lastJoyX = -1;
                    static int lastJoyY = -1;
                    static uint16_t lastLaser = 0xFFFF;
                    static int lastUltra = -1;
                    static int lastGyroX = -9999;
                    static int lastGyroY = -9999;
                    static int lastGyroZ = -9999;
                    static int lastShock = -1;
                    static uint8_t lastSwitches = 0xFF;
                    static int lastIrState = -1;
                    static int lastServo = -999;
                    static uint16_t lastColor565 = 0xFFFF;
                    static uint8_t lastR = 0xFF, lastG = 0xFF, lastB = 0xFF;
                    static int lastStations = -1;
                    static int lastTempInt = -999;
                    static int lastHumInt = -999;
                    static uint8_t lastButtons = 0xFF;

                    // -------------------------------------------------------------
                    // 1. STATICKÁ MASKA (Vykreslí se pouze jednou při vstupu)
                    // -------------------------------------------------------------
                    if (needsFullRedraw) {
                        gfx.clearScreen(COLOR_BG);

                        // Reset stavu pro vynucení čistého prvního vykreslení
                        lastPhotoL = -1;
                        lastPhotoR = -1;
                        lastPot = -1;
                        lastJoyX = -1;
                        lastJoyY = -1;
                        lastLaser = 0xFFFF;
                        lastUltra = -1;
                        lastGyroX = -9999;
                        lastGyroY = -9999;
                        lastGyroZ = -9999;
                        lastShock = -1;
                        lastSwitches = 0xFF;
                        lastIrState = -1;
                        lastServo = -999;
                        lastColor565 = 0xFFFF;
                        lastR = 0xFF; lastG = 0xFF; lastB = 0xFF;
                        lastStations = -1;
                        lastTempInt = -999;
                        lastHumInt = -999;
                        lastButtons = 0xFF;

                        // TOP STATUS BAR (0..24)
                        gfx.fillRect(0, 0, 320, 24, 0x08A4);
                        gfx.drawRect(0, 0, 320, 24, COLOR_BORDER);
                        gfx.drawLine(0, 24, 319, 24, COLOR_CYAN);
                        gfx.drawTextPartial(118, 7, "ESP DEMO BOX", COLOR_CYAN, 0x08A4, 1);

                        // Center Top Card: JOYSTICK (X: 38, Y: 26, W: 120, H: 114)
                        gfx.fillRoundRect(38, 26, 120, 114, 4, COLOR_CARD_BG);
                        gfx.drawRoundRect(38, 26, 120, 114, 4, COLOR_BORDER);
                        gfx.drawTextPartial(44, 30, "JOYSTICK", COLOR_CYAN, COLOR_CARD_BG, 1);
                        gfx.drawCircle(98, 88, 36, COLOR_BORDER);
                        gfx.drawLine(58, 88, 138, 88, COLOR_BORDER);
                        gfx.drawLine(98, 48, 98, 128, COLOR_BORDER);

                        // Center Top Card: VZDAL. & GYRO (X: 162, Y: 26, W: 120, H: 114)
                        gfx.fillRoundRect(162, 26, 120, 114, 4, COLOR_CARD_BG);
                        gfx.drawRoundRect(162, 26, 120, 114, 4, COLOR_BORDER);
                        gfx.drawTextPartial(168, 30, "VZDAL. & GYRO", COLOR_YELLOW, COLOR_CARD_BG, 1);
                        gfx.drawRect(168, 54, 106, 6, COLOR_BORDER);
                        gfx.drawRect(168, 74, 106, 6, COLOR_BORDER);
                        gfx.drawLine(166, 84, 276, 84, COLOR_BORDER);

                        // Horizontal separation line
                        gfx.drawLine(0, 142, 319, 142, COLOR_CYAN);

                        // Bottom Card 1: POTENCIOMETR (X: 2, Y: 144, W: 76, H: 94)
                        gfx.fillRoundRect(2, 144, 76, 94, 4, COLOR_CARD_BG);
                        gfx.drawRoundRect(2, 144, 76, 94, 4, COLOR_BORDER);
                        gfx.drawTextPartial(6, 148, "POTENCIOMETR", COLOR_YELLOW, COLOR_CARD_BG, 1);

                        // Bottom Card 2: STAV (X: 82, Y: 144, W: 56, H: 94)
                        gfx.fillRoundRect(82, 144, 56, 94, 4, COLOR_CARD_BG);
                        gfx.drawRoundRect(82, 144, 56, 94, 4, COLOR_BORDER);
                        gfx.drawTextPartial(86, 148, "STAV", COLOR_BLUE_ACC, COLOR_CARD_BG, 1);

                        // Bottom Card 3: TLAČÍTKA (X: 140, Y: 144, W: 78, H: 94)
                        gfx.fillRoundRect(140, 144, 78, 94, 4, COLOR_CARD_BG);
                        gfx.drawRoundRect(140, 144, 78, 94, 4, COLOR_BORDER);
                        gfx.drawTextPartial(144, 148, "TLACITKA", COLOR_CYAN, COLOR_CARD_BG, 1);

                        // Bottom Card 4: BAREVNÝ SENZOR (X: 222, Y: 144, W: 96, H: 94)
                        gfx.fillRoundRect(222, 144, 96, 94, 4, COLOR_CARD_BG);
                        gfx.drawRoundRect(222, 144, 96, 94, 4, COLOR_BORDER);
                        gfx.drawTextPartial(226, 148, "BAREVNY SENZOR", COLOR_CYAN, COLOR_CARD_BG, 1);
                    }

                    // -------------------------------------------------------------
                    // 2. ŽIVÁ DATA A PŘEKRESLENÍ POUZE PŘI ZMĚNĚ
                    // -------------------------------------------------------------

                    // A) TOP BAR: Wi-Fi stav a počet klientů (čteme bezpečně ze SystemState bez křížení jader)
                    #ifdef ENABLE_WIFI_WEB
                        uint8_t stations = data.wifiStationsCount;
                    #else
                        uint8_t stations = 0;
                    #endif
                    if (needsFullRedraw || stations != lastStations) {
                        lastStations = stations;
                        uint16_t wifiColor = (stations > 0) ? COLOR_GREEN : COLOR_RED;
                        gfx.drawWifiIcon(14, 13, wifiColor, 0x08A4);
                        // Pouze ikona a stav ONLINE / OFFLINE s rozestupem (bez "AP:")
                        if (stations > 0) {
                            gfx.drawTextPartial(34, 7, "ONLINE  ", COLOR_GREEN, 0x08A4, 1);
                        } else {
                            gfx.drawTextPartial(34, 7, "OFFLINE ", COLOR_RED, 0x08A4, 1);
                        }
                    }

                    // B) TOP BAR: Teplota a Vlhkost
                    int tInt = (int)(data.temperature * 10);
                    int hInt = (int)(data.humidity);
                    if (needsFullRedraw || tInt != lastTempInt || hInt != lastHumInt) {
                        lastTempInt = tInt;
                        lastHumInt = hInt;
                        char bufClim[16];
                        snprintf(bufClim, sizeof(bufClim), "%.1fC  %d%% ", data.temperature, (int)data.humidity);
                        gfx.drawTextPartial(242, 7, bufClim, COLOR_YELLOW, 0x08A4, 1);
                    }

                    // C) Fotorezistory (L a R sloupce s dynamickým podbarvením 0-4095)
                    uint8_t grayL = map(constrain((int)data.photo1, 0, 4095), 0, 4095, 40, 255);
                    if (needsFullRedraw || abs((int)grayL - lastPhotoL) >= 3) {
                        lastPhotoL = grayL;
                        uint16_t colL = gfx.color565(grayL, grayL, grayL);
                        uint16_t textColL = (grayL > 130) ? ST77XX_BLACK : ST77XX_WHITE;
                        gfx.fillRect(1, 26, 34, 114, colL);
                        gfx.drawRect(0, 25, 36, 116, COLOR_CYAN);
                        // Estetický popisek senzoru s čistým písmem
                        gfx.drawTextPartial(6, 62, "FOTO", textColL, colL, 1);
                        gfx.drawTextPartial(14, 76, "L", textColL, colL, 1);
                        char bufPL[8];
                        snprintf(bufPL, sizeof(bufPL), "%-4d", (int)data.photo1);
                        gfx.drawTextPartial(5, 126, bufPL, textColL, colL, 1);
                    }

                    uint8_t grayR = map(constrain((int)data.photo2, 0, 4095), 0, 4095, 40, 255);
                    if (needsFullRedraw || abs((int)grayR - lastPhotoR) >= 3) {
                        lastPhotoR = grayR;
                        uint16_t colR = gfx.color565(grayR, grayR, grayR);
                        uint16_t textColR = (grayR > 130) ? ST77XX_BLACK : ST77XX_WHITE;
                        gfx.fillRect(285, 26, 34, 114, colR);
                        gfx.drawRect(284, 25, 36, 116, COLOR_CYAN);
                        // Estetický popisek senzoru s čistým písmem
                        gfx.drawTextPartial(290, 62, "FOTO", textColR, colR, 1);
                        gfx.drawTextPartial(298, 76, "R", textColR, colR, 1);
                        char bufPR[8];
                        snprintf(bufPR, sizeof(bufPR), "%-4d", (int)data.photo2);
                        gfx.drawTextPartial(287, 126, bufPR, textColR, colR, 1);
                    }

                    // D) JOYSTICK 2D Cartesian Pad (X: 38, Y: 26)
                    int jx = data.joyX;
                    int jy = data.joyY;
                    if (needsFullRedraw || abs(jx - lastJoyX) > 20 || abs(jy - lastJoyY) > 20) {
                        // Přepočet na normalizovaný vektor a omezení na kružnici o poloměru 34 px
                        float dx = (float)(jx - 2048) / 2048.0f;
                        float dy = (float)(jy - 2048) / 2048.0f;
                        float dist = sqrtf(dx * dx + dy * dy);
                        if (dist > 1.0f) {
                            dx /= dist;
                            dy /= dist;
                        }
                        int newPx = 98 + (int)(dx * 34.0f);
                        int newPy = 88 + (int)(dy * 34.0f);

                        // Přemazání starého bodu
                        float oldDx = (float)(lastJoyX - 2048) / 2048.0f;
                        float oldDy = (float)(lastJoyY - 2048) / 2048.0f;
                        float oldDist = sqrtf(oldDx * oldDx + oldDy * oldDy);
                        if (oldDist > 1.0f) {
                            oldDx /= oldDist;
                            oldDy /= oldDist;
                        }
                        int oldPx = 98 + (int)(oldDx * 34.0f);
                        int oldPy = 88 + (int)(oldDy * 34.0f);

                        if (!needsFullRedraw && lastJoyX != -1) {
                            gfx.fillCircle(oldPx, oldPy, 5, COLOR_CARD_BG);
                            gfx.drawLine(98, 88, oldPx, oldPy, COLOR_CARD_BG);
                            gfx.drawCircle(98, 88, 36, COLOR_BORDER);
                            gfx.drawLine(58, 88, 138, 88, COLOR_BORDER);
                            gfx.drawLine(98, 48, 98, 128, COLOR_BORDER);
                        }
                        lastJoyX = jx;
                        lastJoyY = jy;
                        gfx.drawLine(98, 88, newPx, newPy, COLOR_RED);
                        gfx.fillCircle(newPx, newPy, 4, ST77XX_WHITE);
                        gfx.drawCircle(newPx, newPy, 4, COLOR_RED);
                    }

                    // E) LASER & ULTRA DISTANCE (sjednoceno v cm, "---" mimo rozsah + missCount skluz ~320 ms)
                    static int mainFiltLaser = 0, mainMissLaser = 0;
                    static int mainFiltUltra = 0, mainMissUltra = 0;

                    int rawLaserCm = data.laserDistanceMm / 10;
                    if (rawLaserCm <= 0 || rawLaserCm > 125) rawLaserCm = 0;
                    if (rawLaserCm <= 0 && mainFiltLaser > 0 && mainMissLaser < 8) {
                        mainMissLaser++;
                    } else {
                        mainMissLaser = 0;
                        mainFiltLaser = rawLaserCm;
                    }
                    uint16_t laserVal = (uint16_t)mainFiltLaser;
                    if (needsFullRedraw || laserVal != lastLaser) {
                        lastLaser = laserVal;
                        char bufL[16];
                        if (laserVal > 0) snprintf(bufL, sizeof(bufL), "LASER: %3d cm ", (int)laserVal);
                        else              snprintf(bufL, sizeof(bufL), "LASER: ---    ");
                        gfx.drawTextPartial(168, 44, bufL, COLOR_RED, COLOR_CARD_BG, 1);
                        int fillW = constrain(map((int)laserVal, 0, 150, 0, 104), 0, 104);
                        gfx.fillRect(169, 55, fillW, 4, COLOR_RED);
                        gfx.fillRect(169 + fillW, 55, 104 - fillW, 4, COLOR_BG);
                    }

                    int rawUltraCm = (int)data.ultrasonicDistanceCm;
                    if (rawUltraCm <= 0 || rawUltraCm > 200) rawUltraCm = 0;
                    if (rawUltraCm <= 0 && mainFiltUltra > 0 && mainMissUltra < 8) {
                        mainMissUltra++;
                    } else {
                        mainMissUltra = 0;
                        mainFiltUltra = rawUltraCm;
                    }
                    int ultraVal = mainFiltUltra;
                    if (needsFullRedraw || ultraVal != lastUltra) {
                        lastUltra = ultraVal;
                        char bufU[16];
                        if (ultraVal > 0) snprintf(bufU, sizeof(bufU), "ULTRA: %3d cm ", ultraVal);
                        else              snprintf(bufU, sizeof(bufU), "ULTRA: ---    ");
                        gfx.drawTextPartial(168, 64, bufU, COLOR_CYAN, COLOR_CARD_BG, 1);
                        int fillU = constrain(map(ultraVal, 0, 150, 0, 104), 0, 104);
                        gfx.fillRect(169, 75, fillU, 4, COLOR_CYAN);
                        gfx.fillRect(169 + fillU, 75, 104 - fillU, 4, COLOR_BG);
                    }

                    // F) GYRO X, Y, Z & OTŘES
                    int gx = (int)(data.gyroX * 10.0f);
                    int gy = (int)(data.gyroY * 10.0f);
                    int gz = (int)(data.gyroZ * 10.0f);
                    if (needsFullRedraw || gx != lastGyroX) {
                        lastGyroX = gx;
                        char bufGx[18];
                        snprintf(bufGx, sizeof(bufGx), "GYRO X: %+.1f deg ", data.gyroX);
                        gfx.drawTextPartial(168, 88, bufGx, COLOR_GREEN, COLOR_CARD_BG, 1);
                    }
                    if (needsFullRedraw || gy != lastGyroY) {
                        lastGyroY = gy;
                        char bufGy[18];
                        snprintf(bufGy, sizeof(bufGy), "GYRO Y: %+.1f deg ", data.gyroY);
                        gfx.drawTextPartial(168, 100, bufGy, COLOR_GREEN, COLOR_CARD_BG, 1);
                    }
                    if (needsFullRedraw || gz != lastGyroZ) {
                        lastGyroZ = gz;
                        char bufGz[18];
                        snprintf(bufGz, sizeof(bufGz), "GYRO Z: %+.1f deg ", data.gyroZ);
                        gfx.drawTextPartial(168, 112, bufGz, COLOR_TEXT_MUT, COLOR_CARD_BG, 1);
                    }

                    int shock = data.imuShock ? 1 : 0;
                    if (needsFullRedraw || shock != lastShock) {
                        lastShock = shock;
                        if (shock) {
                            gfx.drawTextPartial(168, 124, "OTRES: DETEKOVAN", COLOR_RED, COLOR_CARD_BG, 1);
                        } else {
                            gfx.drawTextPartial(168, 124, "OTRES: ZADNY    ", COLOR_GREEN, COLOR_CARD_BG, 1);
                        }
                    }

                    // G) POTENCIOMETR (Budík / Pac-man gauge + procenta + raw ADC)
                    // Hystereze min. 25 raw ADC hodnot (nebo změna v procentech) pro eliminaci šumu a problikávání
                    int potVal = data.potentiometer;
                    int currentPotPct = (int)(((float)potVal / 4095.0f) * 100.0f);
                    int lastPotPct = (lastPot >= 0) ? (int)(((float)lastPot / 4095.0f) * 100.0f) : -1;
                    if (needsFullRedraw || abs(potVal - lastPot) >= 28 || currentPotPct != lastPotPct) {
                        lastPot = potVal;
                        float potPercent = constrain((float)potVal / 4095.0f, 0.0f, 1.0f);
                        gfx.drawPacmanGauge(40, 182, 21, potPercent, COLOR_YELLOW, 0x1947);
                        char bufPot[16];
                        snprintf(bufPot, sizeof(bufPot), "%3d%% (%-4d)", (int)(potPercent * 100), potVal);
                        gfx.drawTextPartial(10, 218, bufPot, COLOR_TEXT_MUT, COLOR_CARD_BG, 1);
                    }

                    // H) STAV (SW1, SW2, IR: BÍLÁ/ČERNÁ, SRV: 90°)
                    uint8_t swMask = (data.switch1 ? 1 : 0) | (data.switch2 ? 2 : 0);
                    if (needsFullRedraw || swMask != lastSwitches) {
                        lastSwitches = swMask;
                        gfx.drawTextPartial(86, 168, data.switch1 ? "SW1: ZAP" : "SW1: VYP", data.switch1 ? COLOR_GREEN : COLOR_RED, COLOR_CARD_BG, 1);
                        gfx.drawTextPartial(86, 184, data.switch2 ? "SW2: ZAP" : "SW2: VYP", data.switch2 ? COLOR_GREEN : COLOR_RED, COLOR_CARD_BG, 1);
                    }

                    int irState = data.irObstacle ? 1 : 0;
                    if (needsFullRedraw || irState != lastIrState) {
                        lastIrState = irState;
                        // IR: popisek a barevný obdélníček (bílá vs černá) nepřetékající z boxu
                        gfx.drawTextPartial(86, 200, "IR:", ST77XX_WHITE, COLOR_CARD_BG, 1);
                        uint16_t irColor = data.irObstacle ? ST77XX_BLACK : ST77XX_WHITE;
                        gfx.fillRect(106, 199, 26, 9, irColor);
                        gfx.drawRect(106, 199, 26, 9, COLOR_BORDER);
                    }

                    // Reálný fyzický úhel serva (ve výchozím stavu mapovaný z potenciometru 0..172 stupňů)
                    int srvAngle = map(constrain((int)data.potentiometer, 0, 4095), 0, 4095, 172, 0);
                    if (needsFullRedraw || srvAngle != lastServo) {
                        lastServo = srvAngle;
                        char bufSrv[16];
                        snprintf(bufSrv, sizeof(bufSrv), "SRV:%3d", srvAngle);
                        gfx.drawTextPartial(86, 216, bufSrv, COLOR_BLUE_ACC, COLOR_CARD_BG, 1);
                    }

                    // I) TLAČÍTKA (D-Pad visualizer podsvícený ŽLUTOU barvou #fce803 / TFT_YELLOW)
                    uint8_t btnMask = (data.btnDown[0] ? 1 : 0) |
                                      (data.btnDown[1] ? 2 : 0) |
                                      (data.btnDown[2] ? 4 : 0) |
                                      (data.btnDown[3] ? 8 : 0) |
                                      (data.btnDown[4] ? 16 : 0);
                    if (needsFullRedraw || btnMask != lastButtons) {
                        lastButtons = btnMask;
                        const int bx = 179, by = 192;
                        const uint16_t BTN_OFF_BG = 0x1165; // tmavá modrošedá

                        // UP (index 3)
                        gfx.fillCircle(bx, by - 18, 7, data.btnDown[BTN_DOWN_UP] ? COLOR_YELLOW : BTN_OFF_BG);
                        gfx.drawCircle(bx, by - 18, 7, COLOR_BORDER);

                        // LEFT (index 0)
                        gfx.fillCircle(bx - 18, by, 7, data.btnDown[BTN_DOWN_LEFT] ? COLOR_YELLOW : BTN_OFF_BG);
                        gfx.drawCircle(bx - 18, by, 7, COLOR_BORDER);

                        // CENTER (index 1)
                        gfx.fillCircle(bx, by, 8, data.btnDown[BTN_DOWN_CENTER] ? COLOR_YELLOW : BTN_OFF_BG);
                        gfx.drawCircle(bx, by, 8, COLOR_BORDER);

                        // RIGHT (index 2)
                        gfx.fillCircle(bx + 18, by, 7, data.btnDown[BTN_DOWN_RIGHT] ? COLOR_YELLOW : BTN_OFF_BG);
                        gfx.drawCircle(bx + 18, by, 7, COLOR_BORDER);

                        // DOWN (index 4)
                        gfx.fillCircle(bx, by + 18, 7, data.btnDown[BTN_DOWN_DOWN] ? COLOR_YELLOW : BTN_OFF_BG);
                        gfx.drawCircle(bx, by + 18, 7, COLOR_BORDER);
                    }

                    // J) BAREVNÝ SENZOR (čísla R/G/B = reálné hodnoty ze senzoru, čtverec náhledu = upravená barva)
                    uint8_t rawR8 = (data.colorR > 255) ? (data.colorR >> 8) : data.colorR;
                    uint8_t rawG8 = (data.colorG > 255) ? (data.colorG >> 8) : data.colorG;
                    uint8_t rawB8 = (data.colorB > 255) ? (data.colorB >> 8) : data.colorB;
                    uint8_t corrR = 0, corrG = 0, corrB = 0;
                    computeCorrectedRgb(data.colorR, data.colorG, data.colorB, corrR, corrG, corrB);
                    uint16_t curCol565 = correctedRgbToTft565(corrR, corrG, corrB);

                    if (needsFullRedraw || rawR8 != lastR || rawG8 != lastG || rawB8 != lastB || curCol565 != lastColor565) {
                        lastR = rawR8;
                        lastG = rawG8;
                        lastB = rawB8;
                        lastColor565 = curCol565;

                        // R, G, B hodnoty (0-255) zarovnané pod sebou vertikálně (X: 226)
                        char bufR[10], bufG[10], bufB[10];
                        snprintf(bufR, sizeof(bufR), "R: %-3d", rawR8);
                        snprintf(bufG, sizeof(bufG), "G: %-3d", rawG8);
                        snprintf(bufB, sizeof(bufB), "B: %-3d", rawB8);
                        gfx.drawTextPartial(226, 168, bufR, COLOR_RED, COLOR_CARD_BG, 1);
                        gfx.drawTextPartial(226, 186, bufG, COLOR_GREEN, COLOR_CARD_BG, 1);
                        gfx.drawTextPartial(226, 204, bufB, COLOR_BLUE_ACC, COLOR_CARD_BG, 1);

                        // Čtverec barevného náhledu vpravo (X: 270, Y: 164, W: 42, H: 64)
                        gfx.fillRoundRect(270, 164, 42, 64, 4, curCol565);
                        gfx.drawRoundRect(270, 164, 42, 64, 4, ST77XX_WHITE);
                    }
                }
                break;
            }

            // =======================================================
            // MÓD: GYROSKOP / IMU 3D OSY (Návrh 2)
            // =======================================================
            case MODE_GYRO: {
                delay = 40; // 25 fps
                SensorData data = globalState.getSensorData();
                static float lastAngleX = -999.0f;
                static float lastAngleY = -999.0f;
                static float lastAngleZ = -999.0f;
                static bool lastShock = false;
                static bool lastJoyBtnGyro = false;

                // Stisk tlačítka joysticku resetuje / vynuluje gyroskop
                if (data.joyBtn && !lastJoyBtnGyro) {
                    sensorManager.resetIMUAngles(0.0f, 0.0f, 0.0f);
                    data = globalState.getSensorData();
                    needsFullRedraw = true;
                    Serial.println("[GYRO] Uhly gyroskopu resetovany na nulu tlacitkem joysticku!");
                }
                lastJoyBtnGyro = data.joyBtn;
                
                // Relativní úhly natočení kufru v jednotlivých osách [stupně]
                float angX = data.gyroX; // Osa X (naklopení)
                float angY = data.gyroY; // Osa Y (otočení)
                float angZ = data.gyroZ; // Osa Z (náklon do stran)

                // A) STATICKÁ MASKA (překreslení rámu a popisků při přepnutí obrazovky)
                if (needsFullRedraw) {
                    lastAngleX = -999.0f;
                    lastAngleY = -999.0f;
                    lastAngleZ = -999.0f;
                    lastShock = !data.imuShock;

                    // Levý panel (oranžovo-béžový 0xFED7, přesně 0 až 119 px)
                    gfx.fillRect(0, 0, 120, 240, 0xFED7);
                    
                    // VELKÝ NADPIS GYROSKOP (Velikost 2)
                    gfx.drawTextPartial(12, 18, "GYROSKOP", ST77XX_BLACK, 0xFED7, 2);
                    
                    // Popisky os
                    gfx.drawTextPartial(8, 70, "X:", ST77XX_BLACK, 0xFED7, 2);
                    gfx.drawTextPartial(8, 115, "Y:", ST77XX_BLACK, 0xFED7, 2);
                    gfx.drawTextPartial(8, 160, "Z:", ST77XX_BLACK, 0xFED7, 2);

                    // Pravý panel (čistě bílý, 121 až 319 px)
                    gfx.fillRect(121, 0, 199, 240, ST77XX_WHITE);
                    
                    // Černá předělová a ohraničující čára
                    gfx.drawRect(0, 0, 320, 240, ST77XX_BLACK);
                    gfx.drawLine(120, 0, 120, 239, ST77XX_BLACK);
                }

                // B) DYNAMICKÁ ČÁST (Pouze při změně o více než 0.4 stupně)
                if (needsFullRedraw || abs(angX - lastAngleX) > 0.4f || abs(angY - lastAngleY) > 0.4f || abs(angZ - lastAngleZ) > 0.4f) {
                    lastAngleX = angX;
                    lastAngleY = angY;
                    lastAngleZ = angZ;

                    // 1. Čísla na levém panelu (vymezený obdélník, nepřeteče přes X=120)
                    // Symbol stupně vykreslený přesně nahoru jako horní index (kroužek r=3)
                    auto drawGyroAngle = [](int rowY, float val) {
                        gfx.fillRect(30, rowY - 3, 88, 22, 0xFED7);
                        String sVal = String(val, 1);
                        gfx.drawTextPartial(32, rowY, sVal, ST77XX_BLACK, 0xFED7, 2);
                        int degX = 32 + sVal.length() * 12 + 3;
                        if (degX <= 114) {
                            gfx.drawCircle(degX, rowY + 2, 3, ST77XX_BLACK);
                        }
                    };
                    drawGyroAngle(70, angX);
                    drawGyroAngle(115, angY);
                    drawGyroAngle(160, angZ);

                    // Vždy čistě obnovíme předělovou čáru
                    gfx.drawLine(120, 0, 120, 239, ST77XX_BLACK);

                    // 2. Překreslení 3D šipek na pravém panelu
                    int cx = 220, cy = 135;
                    gfx.fillRect(121, 1, 198, 238, ST77XX_WHITE); // Smazání pravého plátna

                    // Vyvážená délka šipek (přesně mezi původní a příliš dlouhou)
                    const int topLen = 72;
                    const int baseLen = 66;

                    // A) ČERVENÁ ŠIPKA (Osa X / víko kufru):
                    // - Při otáčení do boku (Yaw) zůstává 100% upevněná a míří kolmo nahoru bez kmitání.
                    // - Při zavírání kufru (angX) se přetáčí přes předek dolů k nám jako míč (z výšky cy-topLen až do cy+topLen).
                    // - Pokud je naklopena k nám a současně otočena do boku, vychyluje se do stran.
                    float radPitch = angX * 0.0174532925f;
                    float radYaw   = angY * 0.0174532925f;
                    float radRoll  = angZ * 0.0174532925f;

                    float pitchHeight = cos(radPitch);
                    float pitchFwd    = sin(radPitch);

                    // Boční složka vzniká náklonem víka k nám + otočením (nebo bočním roll náklonem).
                    // Při otočení kufru doleva se sklápěné víko sklápí mírně vlevo (-radYaw).
                    float redSideways = -pitchFwd * sin(radYaw) + pitchHeight * sin(radRoll);
                    int redX = cx + (int)(topLen * redSideways);
                    int redY = cy - (int)(topLen * pitchHeight * cos(radRoll));

                    // B) ZELENÁ ŠIPKA (Osa Y - vpravo dole, základna 35°)
                    // C) MODRÁ ŠIPKA   (Osa Z - vlevo dole, základna 145°)
                    // Představují základnu kufru na stole:
                    // - Úhel mezi sebou drží stabilní (žádné divné roztahování či přibližování při sklápění víka).
                    // - Dynamicky a svižně rotují 1:1 podle otočení kufru doleva/doprava (+angY) a náklonu (-angZ).
                    float radGreen = (35.0f  + angY - angZ) * 0.0174532925f;
                    float radBlue  = (145.0f + angY - angZ) * 0.0174532925f;

                    int greenX = cx + (int)(baseLen * cos(radGreen));
                    int greenY = cy + (int)(baseLen * sin(radGreen));

                    int blueX = cx + (int)(baseLen * cos(radBlue));
                    int blueY = cy + (int)(baseLen * sin(radBlue));

                    // Vykreslení spodních šipek (základna)
                    gfx.drawArrow(cx, cy, blueX, blueY, 14, 0x039F);   // Modrá Z (vlevo dole)
                    gfx.drawArrow(cx, cy, greenX, greenY, 14, 0x2444); // Zelená Y (vpravo dole)

                    // Vykreslení horní červené šipky (víko)
                    gfx.drawArrow(cx, cy, redX, redY, 15, 0xE986);     // Červená X (víko)

                    // Středový černý pivot
                    gfx.fillCircle(cx, cy, 10, 0x2124);
                    gfx.drawCircle(cx, cy, 10, ST77XX_BLACK);
                }

                // C) DETEKCE DRBNUTÍ / OTŘESU (v levém panelu dole Y: 194 až 234)
                if (needsFullRedraw || data.imuShock != lastShock) {
                    lastShock = data.imuShock;
                    if (data.imuShock) {
                        gfx.fillRect(4, 194, 112, 40, ST77XX_RED);
                        gfx.drawRect(4, 194, 112, 40, ST77XX_WHITE);
                        // "DRBNUTI" size 2 = 84x16 px -> vycentrované v boxu (4, 194, 112, 40)
                        gfx.drawTextPartial(18, 206, "DRBNUTI", ST77XX_WHITE, ST77XX_RED, 2);
                    } else {
                        gfx.fillRect(4, 194, 112, 40, 0x1AE4); // Tmavě tyrkysová
                        gfx.drawRect(4, 194, 112, 40, ST77XX_BLACK);
                        // "KLID" size 2 = 48x16 px -> vycentrované v boxu (4, 194, 112, 40)
                        gfx.drawTextPartial(36, 206, "KLID", ST77XX_WHITE, 0x1AE4, 2);
                    }
                    gfx.drawLine(120, 194, 120, 239, ST77XX_BLACK);
                }
                break;
            }

            // =======================================================
            // MÓD: VZDÁLENOSTNÍ SENZORY A GRAFY (ULT, Laser, IR)
            // =======================================================
            // MÓD: VZDÁLENOSTNÍ SENZORY A GRAFY (IR, ULT, Laser)
            // Fyzické pořadí zleva doprava: 1. IR (Vlevo), 2. Ultrazvuk (Střed), 3. Laser (Vpravo)
            // =======================================================
            case MODE_DISTANCE: {
                delay = 50; // 20 fps
                SensorData data = globalState.getSensorData();
                
                // Převod na cm a stejné rozsahy jako na 7-segmentovce (0 = mimo rozsah -> "---")
                int rawIrCm    = (int)data.irDistanceCm;
                if (rawIrCm <= 0 || rawIrCm > 10) rawIrCm = 0;

                int rawUltCm   = (int)data.ultrasonicDistanceCm;
                if (rawUltCm <= 0 || rawUltCm > 200) rawUltCm = 0;

                int rawLaserCm = data.laserDistanceMm / 10;
                if (rawLaserCm <= 0 || rawLaserCm > 125) rawLaserCm = 0;

                // Stejný skluz (missCount) proti problikávání na "---" jako u 7-segmentovky (~320 ms)
                static int filtIrCm    = 0, missIr    = 0;
                static int filtUltCm   = 0, missUlt   = 0;
                static int filtLaserCm = 0, missLaser = 0;

                auto applyMissHold = [](int rawVal, int& lastValid, int& missCnt) -> int {
                    if (rawVal <= 0 && lastValid > 0 && missCnt < 7) { // 7 × 50 ms ≈ 350 ms
                        missCnt++;
                        return lastValid;
                    }
                    missCnt = 0;
                    lastValid = rawVal;
                    return rawVal;
                };

                int irCm    = applyMissHold(rawIrCm, filtIrCm, missIr);
                int ultCm   = applyMissHold(rawUltCm, filtUltCm, missUlt);
                int laserCm = applyMissHold(rawLaserCm, filtLaserCm, missLaser);

                static int lastIrCm    = -999;
                static int lastUltCm   = -999;
                static int lastLaserCm = -999;

                // Obsluha tlačítek pro přepínání aktivního senzoru a LED nad senzory:
                // Tlačítko 1 Vlevo  (BTN_DOWN_LEFT)   -> IR LED (D1)
                // Tlačítko 2 Střed  (BTN_DOWN_CENTER) -> Ultrazvuk LED (D4)
                // Tlačítko 3 Vpravo (BTN_DOWN_RIGHT)  -> Laser LED (D5)
                if (data.btnDown[BTN_DOWN_LEFT]) {
                    globalState.updateLeds(true, false, false); // IR aktivní
                } else if (data.btnDown[BTN_DOWN_CENTER]) {
                    globalState.updateLeds(false, true, false); // Ultrazvuk aktivní
                } else if (data.btnDown[BTN_DOWN_RIGHT]) {
                    globalState.updateLeds(false, false, true); // Laser aktivní
                }

                // Měřítka pro grafy (v cm):
                // IR senzor: max 15 cm
                // ULT a Laser: max 150 cm (1.5 m)
                const int kIrMaxRange = 15;
                const int kOtherMaxRange = 150;

                // Historie hodnot pro 5sekundové grafy (25 vzorků po 200 ms = 5.0 s)
                static int histIr[25]    = {0};
                static int histUlt[25]   = {0};
                static int histLaser[25] = {0};
                static unsigned long lastGraphSampleTime = 0;
                static bool graphInitialized = false;

                // Barevná paleta pro tmavý moderní dashboard (styl herních módů a čáry)
                const uint16_t cBgDark      = 0x10A2; // Velmi tmavě modro-šedé pozadí
                const uint16_t cHeaderBg    = 0x01B2; // Hluboká modrá pro hlavičku
                const uint16_t cCardBg      = 0x18E5; // Tmavé karty senzorů
                const uint16_t cBorder      = 0x39E9; // Světlejší rámeček karet
                const uint16_t cGraphGrid   = 0x2126; // Diskrétní mřížka grafu

                // A) STATICKÁ MASKA (Vykreslí se při přepnutí módu)
                if (needsFullRedraw) {
                    lastIrCm    = -999;
                    lastUltCm   = -999;
                    lastLaserCm = -999;

                    if (!graphInitialized) {
                        for (int i = 0; i < 25; i++) {
                            histIr[i]    = constrain(irCm, 0, kIrMaxRange);
                            histUlt[i]   = constrain(ultCm, 0, kOtherMaxRange);
                            histLaser[i] = constrain(laserCm, 0, kOtherMaxRange);
                        }
                        graphInitialized = true;
                    }

                    // 1. Tmavé pozadí celého displeje
                    gfx.clearScreen(cBgDark);

                    // 2. Tři karty pro jednotlivé senzory roztažené odshora (Y: 6 až 108)
                    // Col 0: IR (X: 4..104, W=101)
                    // Col 1: ULT (X: 109..210, W=102)
                    // Col 2: Laser (X: 215..315, W=101)
                    for (int col = 0; col < 3; col++) {
                        int cardX = (col == 0) ? 4 : ((col == 1) ? 109 : 215);
                        int cardW = (col == 1) ? 102 : 101;
                        
                        // Karta pro hodnoty (Y: 6, H=98)
                        gfx.fillRoundRect(cardX, 6, cardW, 98, 5, cCardBg);
                        gfx.drawRoundRect(cardX, 6, cardW, 98, 5, cBorder);

                        // Karta / rámeček pro graf (Y: 108, H=126)
                        gfx.fillRoundRect(cardX, 108, cardW, 126, 5, 0x0841);
                        gfx.drawRoundRect(cardX, 108, cardW, 126, 5, cBorder);

                        // Vnitřní mřížka grafu (vodorovné čárkování)
                        gfx.drawLine(cardX + 2, 142, cardX + cardW - 2, 142, cGraphGrid);
                        gfx.drawLine(cardX + 2, 178, cardX + cardW - 2, 178, cGraphGrid);
                    }

                    // Záhlaví jednotlivých karet nahoře (pouze čisté názvy senzorů IR, ULT, LASER)
                    // IR karta (Vlevo)
                    gfx.fillRect(6, 8, 97, 18, 0x5000); // Tmavě červené záhlaví
                    gfx.drawTextPartial(48, 11, "IR", ST77XX_RED, 0x5000, 1);

                    // ULT karta (Střed)
                    gfx.fillRect(111, 8, 98, 18, 0x01B0); // Tmavě modré záhlaví
                    gfx.drawTextPartial(148, 11, "ULT", ST77XX_CYAN, 0x01B0, 1);

                    // Laser karta (Vpravo)
                    gfx.fillRect(217, 8, 97, 18, 0x5280); // Tmavě oranžové/žluté záhlaví
                    gfx.drawTextPartial(250, 11, "LASER", ST77XX_YELLOW, 0x5280, 1);
                }

                // B) DYNAMICKÁ ČÁST - ČÍSLA A SLOUPOVÉ UKAZATELE (PROGRESS BAR)
                if (needsFullRedraw || irCm != lastIrCm || ultCm != lastUltCm || laserCm != lastLaserCm) {
                    lastIrCm    = irCm;
                    lastUltCm   = ultCm;
                    lastLaserCm = laserCm;

                    // Sloupec 1: IR cm (nebo "---")
                    String sIr = (irCm > 0) ? (String(irCm) + " cm") : "---";
                    int wIr = sIr.length() * 12;
                    gfx.fillRect(8, 42, 93, 22, cCardBg);
                    gfx.drawTextPartial(54 - wIr / 2, 44, sIr, ST77XX_WHITE, cCardBg, 2);
                    // Mini bar pro IR (0 až 15 cm)
                    int barIr = map(constrain(irCm, 0, kIrMaxRange), 0, kIrMaxRange, 0, 85);
                    gfx.fillRect(12, 74, 85, 8, 0x2104);
                    gfx.fillRect(12, 74, barIr, 8, ST77XX_RED);

                    // Sloupec 2: ULT cm (nebo "---")
                    String sUlt = (ultCm > 0) ? (String(ultCm) + " cm") : "---";
                    int wUlt = sUlt.length() * 12;
                    gfx.fillRect(113, 42, 94, 22, cCardBg);
                    gfx.drawTextPartial(160 - wUlt / 2, 44, sUlt, ST77XX_WHITE, cCardBg, 2);
                    // Mini bar pro ULT (0 až 150 cm)
                    int barUlt = map(constrain(ultCm, 0, kOtherMaxRange), 0, kOtherMaxRange, 0, 85);
                    gfx.fillRect(117, 74, 85, 8, 0x2104);
                    gfx.fillRect(117, 74, barUlt, 8, ST77XX_CYAN);

                    // Sloupec 3: Laser cm (nebo "---")
                    String sLaser = (laserCm > 0) ? (String(laserCm) + " cm") : "---";
                    int wLaser = sLaser.length() * 12;
                    gfx.fillRect(219, 42, 93, 22, cCardBg);
                    gfx.drawTextPartial(265 - wLaser / 2, 44, sLaser, ST77XX_WHITE, cCardBg, 2);
                    // Mini bar pro Laser (0 až 150 cm)
                    int barLaser = map(constrain(laserCm, 0, kOtherMaxRange), 0, kOtherMaxRange, 0, 85);
                    gfx.fillRect(223, 74, 85, 8, 0x2104);
                    gfx.fillRect(223, 74, barLaser, 8, ST77XX_YELLOW);
                }

                // C) DYNAMICKÁ ČÁST - 5SEKUNDOVÉ KONTINUÁLNÍ GRAFY S PROSTOROVOU VÝPLNÍ
                unsigned long now = millis();
                if (needsFullRedraw || (now - lastGraphSampleTime >= 200)) {
                    lastGraphSampleTime = now;

                    // Posun vzorků v poli historie
                    for (int i = 0; i < 24; i++) {
                        histIr[i]    = histIr[i + 1];
                        histUlt[i]   = histUlt[i + 1];
                        histLaser[i] = histLaser[i + 1];
                    }
                    histIr[24]    = constrain(irCm, 0, kIrMaxRange);
                    histUlt[24]   = constrain(ultCm, 0, kOtherMaxRange);
                    histLaser[24] = constrain(laserCm, 0, kOtherMaxRange);

                    // Vykreslení grafů zleva doprava (0: IR, 1: ULT, 2: Laser)
                    for (int col = 0; col < 3; col++) {
                        int cardX = (col == 0) ? 4 : ((col == 1) ? 109 : 215);
                        int graphW = (col == 1) ? 96 : 95;
                        int xBase = cardX + 3;
                        int maxRange = (col == 0) ? kIrMaxRange : kOtherMaxRange;
                        int* hData = (col == 0) ? histIr : ((col == 1) ? histUlt : histLaser);
                        
                        // Barvy grafů v tmavém stylu:
                        uint16_t fillColor = (col == 0) ? 0x4800 : ((col == 1) ? 0x0210 : 0x5280);
                        uint16_t lineColor = (col == 0) ? ST77XX_RED : ((col == 1) ? ST77XX_CYAN : ST77XX_YELLOW);
                        const int yGraphBottom = 228;
                        const int yGraphTop = 114;
                        const int yGraphH = yGraphBottom - yGraphTop; // 114 px výška

                        for (int i = 0; i < 24; i++) {
                            int x1 = xBase + (i * graphW) / 24;
                            int x2 = xBase + ((i + 1) * graphW) / 24;
                            int y1 = yGraphBottom - map(hData[i], 0, maxRange, 0, yGraphH);
                            int y2 = yGraphBottom - map(hData[i + 1], 0, maxRange, 0, yGraphH);
                            y1 = constrain(y1, yGraphTop, yGraphBottom);
                            y2 = constrain(y2, yGraphTop, yGraphBottom);

                            for (int px = x1; px <= x2; px++) {
                                int py = y1 + (y2 - y1) * (px - x1) / (x2 - x1);
                                py = constrain(py, yGraphTop, yGraphBottom);

                                // 1. Tmavé pozadí nad křivkou (vnitřek grafu)
                                if (py > yGraphTop) {
                                    gfx.drawLine(px, yGraphTop, px, py - 1, 0x0841);
                                }
                                // 2. Zvýrazněná křivka grafu
                                gfx.drawLine(px, py, px, min(py + 1, yGraphBottom), lineColor);
                                // 3. Barevná výplň pod křivkou
                                if (py + 2 <= yGraphBottom) {
                                    gfx.drawLine(px, py + 2, px, yGraphBottom, fillColor);
                                }
                            }
                        }

                        // Jemná mřížka
                        gfx.drawLine(xBase, 142, xBase + graphW - 1, 142, cGraphGrid);
                        gfx.drawLine(xBase, 178, xBase + graphW - 1, 178, cGraphGrid);

                        // Popisky hodnot přímo u os grafu (na levém okraji)
                        if (col == 0) {
                            gfx.drawTextPartial(cardX + 4, 114, "15cm", 0xCE79, 0x0841, 1);
                            gfx.drawTextPartial(cardX + 4, 144, "10cm", 0x7BEF, 0x0841, 1);
                            gfx.drawTextPartial(cardX + 4, 180, "5cm", 0x7BEF, 0x0841, 1);
                        } else {
                            gfx.drawTextPartial(cardX + 4, 114, "1.5m", 0xCE79, 0x0841, 1);
                            gfx.drawTextPartial(cardX + 4, 144, "1.0m", 0x7BEF, 0x0841, 1);
                            gfx.drawTextPartial(cardX + 4, 180, "0.5m", 0x7BEF, 0x0841, 1);
                        }

                        // Časové značky "0s" a "5s" v dolní liště grafu
                        gfx.drawTextPartial(cardX + 5, 222, "0s", 0xAD55, fillColor, 1);
                        gfx.drawTextPartial(cardX + graphW - 14, 222, "5s", 0xAD55, fillColor, 1);
                    }
                }
                break;
            }

            // =======================================================
            // MÓD: BAREVNÝ SENZOR (Návrh 1)
            // =======================================================
            case MODE_COLOR: {
                delay = 50; // 20 fps
                SensorData data = globalState.getSensorData();
                static uint8_t lastR = 255, lastG = 255, lastB = 255;
                static int lastSx = -1, lastSy = -1, lastTx = -1, lastTy = -1;
                
                // Čísla R/G/B = reálné hodnoty ze senzoru, vzorek a šipka = upravená barva
                uint8_t rawR8 = data.colorR > 255 ? (data.colorR >> 8) : data.colorR;
                uint8_t rawG8 = data.colorG > 255 ? (data.colorG >> 8) : data.colorG;
                uint8_t rawB8 = data.colorB > 255 ? (data.colorB >> 8) : data.colorB;
                uint8_t r8 = 0, g8 = 0, b8 = 0;
                computeCorrectedRgb(data.colorR, data.colorG, data.colorB, r8, g8, b8);
                
                // Umístění kruhu nahoru a bez černé kružnice okolo
                const int cx = 220, cy = 68, radius = 45;
                const uint16_t rightPanelBg = 0xDEFB; // Klidné světle šedé pozadí

                // A) STATICKÁ MASKA
                if (needsFullRedraw) {
                    lastR = 255; lastG = 255; lastB = 255;
                    lastSx = -1; lastSy = -1; lastTx = -1; lastTy = -1;

                    // Levý panel (oranžovo-béžový 0xFED7, přesně 0 až 119 px)
                    gfx.fillRect(0, 0, 120, 240, 0xFED7);
                    
                    // VELKÝ DVOUŘÁDKOVÝ NADPIS (Velikost 2)
                    gfx.drawTextPartial(14, 14, "BAREVNY", ST77XX_BLACK, 0xFED7, 2);
                    gfx.drawTextPartial(20, 34, "SENZOR", ST77XX_BLACK, 0xFED7, 2);
                    
                    // Popisky složek R, G, B
                    gfx.drawTextPartial(10, 85, "R:", ST77XX_BLACK, 0xFED7, 2);
                    gfx.drawTextPartial(10, 135, "G:", ST77XX_BLACK, 0xFED7, 2);
                    gfx.drawTextPartial(10, 185, "B:", ST77XX_BLACK, 0xFED7, 2);

                    // Černá předělová a ohraničující čára
                    gfx.drawRect(0, 0, 320, 240, ST77XX_BLACK);
                    gfx.drawLine(120, 0, 120, 239, ST77XX_BLACK);

                    // Pravý horní panel - podklad pro kruh (Y: 1 až 129)
                    gfx.fillRect(121, 1, 198, 129, rightPanelBg);

                    // Předělová vodorovná linka mezi kruhem a velkým vzorkem
                    gfx.drawLine(120, 130, 319, 130, ST77XX_BLACK);

                    // Statický barevný kruh (Color Wheel) posunutý nahoru - BEZ černé obvodové kružnice!
                    gfx.drawColorWheel(cx, cy, radius, false);
                }

                // B) DYNAMICKÁ ČÁST
                if (needsFullRedraw || abs((int)rawR8 - lastR) > 2 || abs((int)rawG8 - lastG) > 2 || abs((int)rawB8 - lastB) > 2) {
                    lastR = rawR8;
                    lastG = rawG8;
                    lastB = rawB8;

                    // 1. Reálná naměřená čísla na levém panelu (vymezený obdélník, nepřeteče přes X=120)
                    gfx.fillRect(36, 82, 82, 22, 0xFED7);
                    gfx.drawTextPartial(38, 85, String(rawR8), ST77XX_BLACK, 0xFED7, 2);

                    gfx.fillRect(36, 132, 82, 22, 0xFED7);
                    gfx.drawTextPartial(38, 135, String(rawG8), ST77XX_BLACK, 0xFED7, 2);

                    gfx.fillRect(36, 182, 82, 22, 0xFED7);
                    gfx.drawTextPartial(38, 185, String(rawB8), ST77XX_BLACK, 0xFED7, 2);

                    // 2. Velký vzorek detekované barvy přes celou dolní pravou část (od X: 121 do 319, Y: 131 do 238)
                    uint16_t sampleColor = correctedRgbToTft565(r8, g8, b8);
                    gfx.fillRect(121, 131, 198, 108, sampleColor);

                    // 3. Výpočet Hue a aktualizace šipky (kruh je nahoře stabilní bez blikání)
                    float rf = r8 / 255.0f, gf = g8 / 255.0f, bf = b8 / 255.0f;
                    float maxV = max(rf, max(gf, bf));
                    float minV = min(rf, min(gf, bf));
                    float delta = maxV - minV;
                    float hue = 0.0f;

                    if (delta > 0.02f) {
                        if (maxV == rf) hue = 60.0f * fmod(((gf - bf) / delta), 6.0f);
                        else if (maxV == gf) hue = 60.0f * (((bf - rf) / delta) + 2.0f);
                        else hue = 60.0f * (((rf - gf) / delta) + 4.0f);
                        if (hue < 0.0f) hue += 360.0f;
                        
                        float hueRad = hue * 0.0174532925f;
                        int tx = cx + (int)(radius * cos(hueRad));
                        int ty = cy + (int)(radius * sin(hueRad));
                        
                        int sx = cx + (int)((radius + 16) * cos(hueRad));
                        int sy = cy + (int)((radius + 16) * sin(hueRad));

                        // Pokud se pozice šipky změnila, smažeme starou a nakreslíme novou
                        if (lastSx != sx || lastSy != sy || lastTx != tx || lastTy != ty) {
                            if (lastSx != -1) {
                                // Smazání staré šipky barvou podkladu
                                gfx.drawArrow(lastSx, lastSy, lastTx, lastTy, 7, rightPanelBg);
                            }

                            // Vykreslení nové šipky černou barvou
                            gfx.drawArrow(sx, sy, tx, ty, 7, ST77XX_BLACK);
                            lastSx = sx; lastSy = sy; lastTx = tx; lastTy = ty;
                        }
                    } else {
                        // Nízká saturace / černá / bílá -> šipku případně smažeme
                        if (lastSx != -1) {
                            gfx.drawArrow(lastSx, lastSy, lastTx, lastTy, 7, rightPanelBg);
                            lastSx = -1; lastSy = -1; lastTx = -1; lastTy = -1;
                        }
                    }
                }
                break;
            }

            // =======================================================
            // MÓD: SVĚTELNÝ MÓD (Varianta 1A: Klasický oblouk — Čistý)
            // =======================================================
            case MODE_LIGHT: {
                delay = 40; // ~25 fps plynulé vykreslování přes PSRAM double-buffer
                SensorData data = globalState.getSensorData();
                static float smoothL = 0.0f;
                static float smoothR = 0.0f;
                static bool lightEmaInit = false;

                float rawL = (float)constrain((int)data.photo1, 0, 4095);
                float rawR = (float)constrain((int)data.photo2, 0, 4095);
                if (modeJustChanged || needsFullRedraw || !lightEmaInit) {
                    smoothL = rawL;
                    smoothR = rawR;
                    lightEmaInit = true;
                } else {
                    const float kEmaAlpha = 0.25f;
                    smoothL += kEmaAlpha * (rawL - smoothL);
                    smoothR += kEmaAlpha * (rawR - smoothR);
                }

                gfx.drawLightMode(
                    (uint16_t)constrain((int)data.photo1, 0, 4095),
                    (uint16_t)constrain((int)data.photo2, 0, 4095),
                    smoothL,
                    smoothR,
                    millis(),
                    needsFullRedraw
                );
                break;
            }

            // =======================================================
            case MODE_LINE_FOLLOWER: {
                delay = 40;
                SensorData data = globalState.getSensorData();
                static int lastSurfaceState = -1; // -1: neznámo, 0: černá, 1: bílá
                static bool caraInitialized = false;

                // Odrazový IR senzor (IR2 - TCRT5000 na GPIO 38):
                // Podle zapojení / trimru:
                // Černá (absorpce) -> LOW  (data.irObstacle == true)
                // Bílá  (odraz)    -> HIGH (data.irObstacle == false)
                bool isWhiteSurface = !data.irObstacle;
                int currentSurface = isWhiteSurface ? 1 : 0;

                // 1. STATICKÁ MASKA (vykreslí se jednou)
                if (needsFullRedraw || !caraInitialized) {
                    caraInitialized = true;
                    lastSurfaceState = -1;
                    gfx.clearScreen(0x18E3); // Tmavé břidlicové pozadí

                    // Horní hlavička
                    gfx.fillRect(0, 0, 320, 32, 0x0A24);
                    gfx.drawTextPartial(40, 8, "SENZOR SLEDOVANI CARY", ST77XX_WHITE, 0x0A24, 2);
                    gfx.drawLine(0, 32, 319, 32, ST77XX_CYAN);

                    // --- VYKRESLENÍ MODULU SENZORU TCRT5000 ---
                    // Modrá deska plošného spoje senzoru (PCB)
                    gfx.fillRoundRect(110, 42, 100, 68, 6, 0x01B3);
                    gfx.drawRoundRect(110, 42, 100, 68, 6, ST77XX_WHITE);
                    gfx.drawTextPartial(125, 46, "TCRT5000", ST77XX_YELLOW, 0x01B3, 1);

                    // Dvě optické čočky senzoru: Vysílač (IR LED - tmavě modrá/černá) a Přijímač (Fototranzistor - černá)
                    gfx.fillCircle(138, 80, 14, 0x2124);
                    gfx.drawCircle(138, 80, 14, ST77XX_WHITE);
                    gfx.fillCircle(138, 80, 8, 0x4215);

                    gfx.fillCircle(182, 80, 14, 0x0841);
                    gfx.drawCircle(182, 80, 14, ST77XX_WHITE);
                    gfx.fillCircle(182, 80, 8, 0x18C3);

                    // Vývody / piny modulu nahoře
                    gfx.fillRect(145, 36, 6, 6, 0xC618);
                    gfx.fillRect(157, 36, 6, 6, 0xC618);
                    gfx.fillRect(169, 36, 6, 6, 0xC618);

                    // Ohraničení podkladu dráhy (Y: 135 až 195)
                    gfx.drawRoundRect(18, 134, 284, 52, 6, 0x632C);

                    // Spodní diagnostika
                    gfx.drawTextPartial(25, 202, "GPIO 38 (IR2)", 0x8410, 0x18E3, 1);
                    gfx.drawTextPartial(25, 218, "Cerna = Absorpce (LOW)", 0xAD55, 0x18E3, 1);
                    gfx.drawTextPartial(170, 218, "Bila = Odraz (HIGH)", 0xAD55, 0x18E3, 1);
                }

                // 2. DYNAMICKÉ PŘEKRESLENÍ PŘI ZMĚNĚ POVRCHU
                if (needsFullRedraw || currentSurface != lastSurfaceState) {
                    lastSurfaceState = currentSurface;

                    if (isWhiteSurface) {
                        // --- BÍLÝ POVRCH (Plný odraz světla) ---
                        // Podklad pod senzorem je bílá plocha
                        gfx.fillRoundRect(20, 136, 280, 48, 5, ST77XX_WHITE);
                        // Kontrastní zelený nápis
                        gfx.drawTextPartial(48, 148, "BILY POVRCH [ODRAZ]", 0x03E0, ST77XX_WHITE, 2);

                        // Infračervené paprsky odražené zpět do senzoru (zelené šipky / paprsky)
                        gfx.drawLine(138, 96, 138, 134, ST77XX_GREEN);
                        gfx.drawLine(182, 96, 182, 134, ST77XX_GREEN);
                        gfx.fillTriangle(138, 96, 134, 106, 142, 106, ST77XX_GREEN);
                        gfx.fillTriangle(182, 96, 178, 106, 186, 106, ST77XX_GREEN);

                        // Indikační stavová LEDka na desce senzoru (rozsvícená zelená)
                        gfx.fillCircle(160, 64, 5, ST77XX_GREEN);
                        gfx.drawCircle(160, 64, 5, ST77XX_WHITE);

                        // Horní LED pásek svítí čistě bíle (plný odraz, jemná poloviční intenzita)
                        sensorManager.setLedStripColor(0xFFFFFF, 18);
                    } else {
                        // --- ČERNÁ ČÁRA (Světlo je pohlceno) ---
                        // Podklad pod senzorem je černá čára
                        gfx.fillRoundRect(20, 136, 280, 48, 5, ST77XX_BLACK);
                        // Výstražný červený nápis
                        gfx.drawTextPartial(45, 148, "CERNA CARA [POHLCA]", ST77XX_RED, ST77XX_BLACK, 2);

                        // Paprsky zmizely v černé (pohlceno) - přebarvíme na barvu pozadí
                        gfx.fillRect(132, 96, 14, 39, 0x18E3);
                        gfx.fillRect(176, 96, 14, 39, 0x18E3);
                        // Jen slabý vysílaný červený paprsek dolů
                        gfx.drawLine(138, 96, 138, 120, ST77XX_RED);
                        gfx.fillTriangle(138, 120, 134, 112, 142, 112, ST77XX_RED);

                        // Indikační stavová LEDka zhasnutá (tmavá)
                        gfx.fillCircle(160, 64, 5, 0x2104);
                        gfx.drawCircle(160, 64, 5, 0x632C);

                        // Horní LED pásek zhasne (černá)
                        uint32_t offStrip[8] = {0};
                        sensorManager.setLedStrip(offStrip, 0);
                    }
                }
                break;
            }

            // =======================================================
            // MÓD: ROBOTICKÁ PAŽE / SERVA (3D Industriální robot podle předlohy)
            // Základna (0..172°): Řízena potenciometrem i joystickem X / tlačítky doleva/doprava
            // Zdvih ramene (15..75°): 1 plynulý kloub řízený joystickem Y / tlačítky nahoru/dolů
            // Nástroj (Chytré servo LX-16A): Přepínač Switch 2 nebo stisk joysticku (SW)
            // =======================================================
            case MODE_SERVOS: {
                delay = 30; // ~33 fps plynulý běh
                SensorData data = globalState.getSensorData();

                static float currentArmAngleDeg = 45.0f; // Výška ramene (15° až 75°)
                static float currentBaseAngleDeg = 86.0f; // Úhel základny (0° až 172°)
                static int lastPotRaw = -999;
                static int lastBaseDeg = -999;
                static int lastArmDeg = -999;
                static int lastGripperDeg = -999;

                // 1. Čtení a mapování vstupů:
                // Potenciometr: 0 = vlevo (0°), 4095 = vpravo (172°)
                int potRaw = constrain((int)data.potentiometer, 0, 4095);
                if (lastPotRaw == -999) {
                    lastPotRaw = potRaw;
                    currentBaseAngleDeg = map(potRaw, 0, 4095, 0, 172);
                } else if (abs(potRaw - lastPotRaw) > 25) {
                    lastPotRaw = potRaw;
                    currentBaseAngleDeg = map(potRaw, 0, 4095, 0, 172);
                }

                // Joystick X a tlačítka doleva/doprava: otáčení základny
                if (data.joyX < 1500) {
                    float spd = map(1500 - data.joyX, 0, 1500, 1, 5);
                    currentBaseAngleDeg -= spd;
                } else if (data.joyX > 2500) {
                    float spd = map(data.joyX - 2500, 0, 1595, 1, 5);
                    currentBaseAngleDeg += spd;
                }
                if (data.btnDown[BTN_DOWN_LEFT]) currentBaseAngleDeg -= 2.5f;
                if (data.btnDown[BTN_DOWN_RIGHT]) currentBaseAngleDeg += 2.5f;
                currentBaseAngleDeg = constrain(currentBaseAngleDeg, 0.0f, 172.0f);

                // Joystick Y a tlačítka nahoru/dolů: zdvih ramene (1 kloub)
                if (data.joyY < 1500) {
                    float step = map(1500 - data.joyY, 0, 1500, 1, 4);
                    currentArmAngleDeg += step;
                } else if (data.joyY > 2500) {
                    float step = map(data.joyY - 2500, 0, 1595, 1, 4);
                    currentArmAngleDeg -= step;
                }
                if (data.btnDown[BTN_DOWN_UP]) currentArmAngleDeg += 2.5f;
                if (data.btnDown[BTN_DOWN_DOWN]) currentArmAngleDeg -= 2.5f;
                currentArmAngleDeg = constrain(currentArmAngleDeg, 15.0f, 75.0f);
                int armDegInt = (int)currentArmAngleDeg;

                // Určení hodnot: Vzdálené Wi-Fi řízení vs. Fyzický hardware
                int baseAngleDeg;
                bool isToolActive;
                if (globalState.isRemoteServoOverride()) {
                    baseAngleDeg = constrain((int)data.servoAngle, 0, 172);
                    currentBaseAngleDeg = (float)baseAngleDeg;
                    isToolActive = (data.smartServoAngle > 100);
                } else {
                    baseAngleDeg = (int)currentBaseAngleDeg;
                    isToolActive = data.switch2 || data.joyBtn;
                }
                int gripperAngleDeg = isToolActive ? 70 : 0;

                // Barevná paleta vycházející z referenčního obrázku:
                const uint16_t cBg          = 0x0842; // Tmavý břidlicový grafit (pro čistý kontrast)
                const uint16_t cGrid        = 0x18E5; // Perspektivní rastr podlahy
                const uint16_t cPanelBg     = 0x10A3; // Podklad karet
                const uint16_t cPanelBorder = 0x2967; // Rámečky karet

                // Barvy dílů robotické paže z předlohy:
                const uint16_t cCobotBlue   = 0x4CEE; // Svěží průmyslová modrá z obrázku
                const uint16_t cCobotLight  = 0x7E3F; // Odlesk hrany nosníku
                const uint16_t cCobotDark   = 0x1972; // Zastíněná 3D bočnice
                const uint16_t cJointOrange = 0xFD00; // Výrazný zlatavě oranžový střed kloubů a čelistí klepeta
                const uint16_t cTurretWhite = ST77XX_WHITE; // Bílý obloukový stojan

                // 2. STATICKÁ MASKA (Vykreslí se při přepnutí módu)
                if (needsFullRedraw) {
                    lastBaseDeg = -999;
                    lastArmDeg = -999;
                    lastGripperDeg = -999;

                    gfx.clearScreen(cBg);

                    // Dělící linka nad kartami
                    gfx.drawLine(0, 194, 319, 194, cPanelBorder);

                    // 3 spodní přehledné karty stavu (Y: 196 až 238, výška 42 px)
                    // Karta 0: ZÁKLADNA / MG996R
                    gfx.fillRoundRect(6, 196, 98, 41, 4, cPanelBg);
                    gfx.drawRoundRect(6, 196, 98, 41, 4, cPanelBorder);
                    gfx.drawTextPartial(31, 199, "ZAKLADNA", ST77XX_CYAN, cPanelBg, 1);

                    // Karta 1: RAMENO [JOY]
                    gfx.fillRoundRect(111, 196, 98, 41, 4, cPanelBg);
                    gfx.drawRoundRect(111, 196, 98, 41, 4, cPanelBorder);
                    gfx.drawTextPartial(124, 199, "RAMENO [JOY]", ST77XX_YELLOW, cPanelBg, 1);

                    // Karta 2: NÁSTROJ [SW2]
                    gfx.fillRoundRect(216, 196, 100, 41, 4, cPanelBg);
                    gfx.drawRoundRect(216, 196, 100, 41, 4, cPanelBorder);
                    gfx.drawTextPartial(227, 199, "KLEPETO [SW2]", 0xFD20, cPanelBg, 1);
                }

                // 3. DYNAMICKÉ PŘEKRESLENÍ MODELU RAMENE
                if (needsFullRedraw || abs(baseAngleDeg - lastBaseDeg) >= 2 || abs(armDegInt - lastArmDeg) >= 1 || gripperAngleDeg != lastGripperDeg) {
                    lastBaseDeg = baseAngleDeg;
                    lastArmDeg = armDegInt;
                    lastGripperDeg = gripperAngleDeg;

                    // 1. Přesné vycentrování textových hodnot na spodních kartách
                    String sBase = String(baseAngleDeg) + " deg";
                    gfx.fillRect(8, 212, 94, 22, cPanelBg);
                    int xBase = 55 - (sBase.length() * 12) / 2;
                    gfx.drawTextPartial(xBase, 215, sBase, ST77XX_WHITE, cPanelBg, 2);

                    String sArm = String(armDegInt) + " deg";
                    gfx.fillRect(113, 212, 94, 22, cPanelBg);
                    int xArm = 160 - (sArm.length() * 12) / 2;
                    gfx.drawTextPartial(xArm, 215, sArm, ST77XX_WHITE, cPanelBg, 2);

                    gfx.fillRect(218, 212, 96, 22, cPanelBg);
                    if (isToolActive) {
                        gfx.drawTextPartial(225, 215, "SEVRENO", ST77XX_GREEN, cPanelBg, 2);
                    } else {
                        gfx.drawTextPartial(219, 215, "OTEVRENO", 0x7BEF, cPanelBg, 2);
                    }

                    // 2. Smazání výhradně pracovní plochy pro 3D model (Y: 0 až 193)
                    gfx.fillRect(0, 0, 320, 194, cBg);

                    // Perspektivní podlaha (industriální dílna)
                    for (int x = 20; x <= 300; x += 40) {
                        gfx.drawLine(x, 145, 160 + (x - 160) * 1.35f, 190, cGrid);
                    }
                    gfx.drawLine(20, 145, 300, 145, cGrid);
                    gfx.drawLine(10, 165, 310, 165, cGrid);
                    gfx.drawLine(0, 190, 319, 190, cGrid);

                    // =========================================================
                    // 3D KINEMATIKA & PROJEKCE JEDNOKLOUBOVÉHO RAMENE S HLAVICÍ
                    // =========================================================
                    const int bx = 160;
                    const int by = 165;

                    // Úhel natočení základny (-60° až +60°)
                    float phi = ((float)baseAngleDeg - 86.0f) * 0.012f;
                    // Úhel zdvihu jediného hlavního ramene (15° až 75°)
                    float armRad = (float)currentArmAngleDeg * 0.0174533f;

                    // Délka ramene
                    const float L1 = 80.0f;

                    // Kloub 0 (Rameno na vrchu bílého stojanu)
                    int j0x = bx;
                    int j0y = by - 36; // 129

                    // Poloha kloubu 1 (Zápěstí / uchycení nástroje)
                    float r = L1 * cosf(armRad);
                    float h = L1 * sinf(armRad);
                    int j1x = j0x + (int)(r * sinf(phi) * 1.35f);
                    int j1y = j0y - (int)h + (int)(r * cosf(phi) * 0.38f);

                    // 1. DYNAMICKÝ VRŽENÝ STÍN NA PODLAHU (zůstává striktně na podlaze, nikdy nepřekryje karty)
                    int s1x = bx + (int)(r * sinf(phi) * 1.35f);
                    int s1y = constrain(by + (int)(r * cosf(phi) * 0.38f), 145, 189);
                    gfx.drawLine(bx, by, s1x, s1y, 0x0000);
                    gfx.fillCircle(s1x, s1y, 3, 0x0000);

                    // 2. PODSTAVEC (Modrý blok s černým obrysem podle obrázku)
                    gfx.fillRoundRect(bx - 36, by - 4, 72, 14, 4, cCobotDark);
                    gfx.drawRoundRect(bx - 36, by - 4, 72, 14, 4, ST77XX_BLACK);
                    gfx.fillRoundRect(bx - 36, by - 8, 72, 12, 4, cCobotBlue);
                    gfx.drawRoundRect(bx - 36, by - 8, 72, 12, 4, ST77XX_BLACK);
                    gfx.fillRect(bx - 32, by - 6, 64, 2, cCobotLight);

                    // 3. BÍLÝ OBLOUKOVÝ STOJAN (Arch Pedestal z obrázku)
                    // 3D stínová hrana vpravo
                    gfx.fillRoundRect(j0x - 17 + 3, j0y - 17 + 2, 34, by - j0y + 15, 17, 0x5ACB);
                    // Hlavní bílé tělo s obloukem nahoře
                    gfx.fillRoundRect(j0x - 17, j0y - 17, 34, by - j0y + 15, 17, cTurretWhite);
                    gfx.drawRoundRect(j0x - 17, j0y - 17, 34, by - j0y + 15, 17, ST77XX_BLACK);

                    // Ložiskový kroužek uprostřed stojanu (z obrázku)
                    gfx.fillCircle(j0x, j0y + 14, 9, cCobotBlue);
                    gfx.drawCircle(j0x, j0y + 14, 9, ST77XX_BLACK);
                    gfx.fillCircle(j0x, j0y + 14, 4, 0x18C3);
                    gfx.drawCircle(j0x, j0y + 14, 4, ST77XX_BLACK);

                    // Pomocná lambda pro vykreslení 3D masivního nosníku
                    auto drawBeam = [&](int x0, int y0, int x1, int y1, int width, int depth, uint16_t topCol, uint16_t sideCol) {
                        float dx = (float)(x1 - x0);
                        float dy = (float)(y1 - y0);
                        float len = sqrtf(dx * dx + dy * dy);
                        if (len < 1.0f) return;
                        float nx = -dy / len * (width * 0.5f);
                        float ny =  dx / len * (width * 0.5f);

                        int t1x = (int)(x0 + nx), t1y = (int)(y0 + ny);
                        int t2x = (int)(x0 - nx), t2y = (int)(y0 - ny);
                        int t3x = (int)(x1 - nx), t3y = (int)(y1 - ny);
                        int t4x = (int)(x1 + nx), t4y = (int)(y1 + ny);

                        if (depth > 0) {
                            int b2x = t2x, b2y = t2y + depth;
                            int b3x = t3x, b3y = t3y + depth;
                            gfx.fillTriangle(t2x, t2y, b2x, b2y, b3x, b3y, sideCol);
                            gfx.fillTriangle(t2x, t2y, b3x, b3y, t3x, t3y, sideCol);
                            gfx.drawLine(b2x, b2y, b3x, b3y, ST77XX_BLACK);
                            gfx.drawLine(t2x, t2y, b2x, b2y, ST77XX_BLACK);
                            gfx.drawLine(t3x, t3y, b3x, b3y, ST77XX_BLACK);
                        }
                        gfx.fillTriangle(t1x, t1y, t2x, t2y, t3x, t3y, topCol);
                        gfx.fillTriangle(t1x, t1y, t3x, t3y, t4x, t4y, topCol);
                        gfx.drawLine(t1x, t1y, t2x, t2y, ST77XX_BLACK);
                        gfx.drawLine(t2x, t2y, t3x, t3y, ST77XX_BLACK);
                        gfx.drawLine(t3x, t3y, t4x, t4y, ST77XX_BLACK);
                        gfx.drawLine(t4x, t4y, t1x, t1y, ST77XX_BLACK);
                    };

                    // Pomocná lambda pro vykreslení 3D válcového kloubu (KUKA/Cobot joint)
                    auto drawJoint = [&](int cx, int cy, int radius, int depth, uint16_t outerCol, uint16_t innerCol) {
                        if (depth > 0) {
                            gfx.fillCircle(cx + 2, cy + depth, radius, cCobotDark);
                            gfx.drawCircle(cx + 2, cy + depth, radius, ST77XX_BLACK);
                            gfx.fillRect(cx - radius, cy, radius * 2 + 1, depth, cCobotDark);
                            gfx.drawLine(cx - radius, cy, cx - radius, cy + depth, ST77XX_BLACK);
                            gfx.drawLine(cx + radius + 1, cy, cx + radius + 1, cy + depth, ST77XX_BLACK);
                        }
                        gfx.fillCircle(cx, cy, radius, outerCol);
                        gfx.drawCircle(cx, cy, radius, ST77XX_BLACK);

                        int innerR = (int)(radius * 0.52f);
                        if (innerR >= 3) {
                            gfx.fillCircle(cx, cy, innerR, innerCol);
                            gfx.drawCircle(cx, cy, innerR, ST77XX_BLACK);
                            gfx.fillCircle(cx, cy, 2, ST77XX_BLACK);
                        }
                    };

                    // 4. HLAVNÍ NOSNÍK RAMENE (Modrý masivní profil s bílým jádrem z předlohy)
                    drawBeam(j0x, j0y, j1x, j1y, 16, 4, cCobotBlue, cCobotDark);
                    // Bílý středový kanál z referenčního obrázku
                    drawBeam(j0x, j0y, j1x, j1y, 6, 0, ST77XX_WHITE, ST77XX_WHITE);
                    // Odlesk horní hrany
                    gfx.drawLine((j0x * 3 + j1x) / 4, (j0y * 3 + j1y) / 4, (j0x + j1x * 3) / 4, (j0y + j1y * 3) / 4, cCobotLight);

                    // 5. KLOUB 0 (Ramenní kloub - modrý kotouč s oranžovým středem)
                    drawJoint(j0x, j0y, 13, 3, cCobotBlue, cJointOrange);

                    // 6. KLOUB 1 (Zápěstní kloub na konci nosníku)
                    drawJoint(j1x, j1y, 14, 3, cCobotBlue, cJointOrange);

                    // 7. MECHANICKÉ KLEPETO (Dvě oranžové čelisti / páčky podle přání uživatele)
                    float bdx = (float)(j1x - j0x);
                    float bdy = (float)(j1y - j0y);
                    float blen = sqrtf(bdx * bdx + bdy * bdy);
                    if (blen < 1.0f) blen = 1.0f;
                    float bux = bdx / blen;
                    float buy = bdy / blen;
                    float bnx = -buy;
                    float bny = bux;

                    // Přirozený sklon klepeta mírně vpřed/dolů (~25°)
                    const float toolTilt = 0.44f;
                    float tux = bux * cosf(toolTilt) + bnx * sinf(toolTilt);
                    float tuy = buy * cosf(toolTilt) + bny * sinf(toolTilt);
                    float tnx = -tuy;
                    float tny = tux;

                    // Základna a tělo serva klepeta (uchycené na kloubu J1)
                    int palmX = j1x + (int)(tux * 9);
                    int palmY = j1y + (int)(tuy * 9);
                    drawBeam(j1x, j1y, palmX, palmY, 10, 2, cCobotBlue, cCobotDark);

                    // Příčný montážní blok klepeta (pouzdro serva LX-16A)
                    int pm1x = (int)(palmX - tnx * 8);
                    int pm1y = (int)(palmY - tny * 8);
                    int pm2x = (int)(palmX + tnx * 8);
                    int pm2y = (int)(palmY + tny * 8);
                    int pm3x = (int)(pm2x + tux * 5);
                    int pm3y = (int)(pm2y + tuy * 5);
                    int pm4x = (int)(pm1x + tux * 5);
                    int pm4y = (int)(pm1y + tuy * 5);

                    gfx.fillTriangle(pm1x, pm1y, pm2x, pm2y, pm3x, pm3y, 0x2124);
                    gfx.fillTriangle(pm1x, pm1y, pm3x, pm3y, pm4x, pm4y, 0x2124);
                    gfx.drawLine(pm1x, pm1y, pm2x, pm2y, ST77XX_BLACK);
                    gfx.drawLine(pm2x, pm2y, pm3x, pm3y, ST77XX_BLACK);
                    gfx.drawLine(pm3x, pm3y, pm4x, pm4y, ST77XX_BLACK);
                    gfx.drawLine(pm4x, pm4y, pm1x, pm1y, ST77XX_BLACK);

                    // Čepy obou čelistí
                    int p1x = (int)(palmX - tnx * 6 + tux * 4);
                    int p1y = (int)(palmY - tny * 6 + tuy * 4);
                    int p2x = (int)(palmX + tnx * 6 + tux * 4);
                    int p2y = (int)(palmY + tny * 6 + tuy * 4);

                    // Geometrie obou oranžových čelistí
                    const float fingerLen = 20.0f;
                    const uint16_t cJawOrange = 0xFD00; // Výrazná oranžová
                    const uint16_t cJawLight  = 0xFFE0; // Žlutý odlesk hrany
                    const uint16_t cJawDark   = 0xA280; // Tmavě jantarový stín

                    float l_fx, l_fy, r_fx, r_fy;
                    if (isToolActive) {
                        // SEVŘENO: Čelisti jsou rovnoběžné a pevně svírají kostku
                        float ang = 0.05f;
                        l_fx = tux * cosf(-ang) - tnx * sinf(-ang);
                        l_fy = tuy * cosf(-ang) - tny * sinf(-ang);
                        r_fx = tux * cosf(ang) + tnx * sinf(ang);
                        r_fy = tuy * cosf(ang) + tny * sinf(ang);
                    } else {
                        // OTEVŘENO: Čelisti jsou rozevřené do V (~28°)
                        float ang = 0.48f;
                        l_fx = tux * cosf(ang) - tnx * sinf(ang);
                        l_fy = tuy * cosf(ang) - tny * sinf(ang);
                        r_fx = tux * cosf(ang) + tnx * sinf(ang);
                        r_fy = tuy * cosf(ang) + tny * sinf(ang);
                    }

                    int tip1_x = p1x + (int)(l_fx * fingerLen);
                    int tip1_y = p1y + (int)(l_fy * fingerLen);
                    int tip2_x = p2x + (int)(r_fx * fingerLen);
                    int tip2_y = p2y + (int)(r_fy * fingerLen);

                    // Zahnuté špičky klepet směřující dovnitř
                    int hook1_x = tip1_x + (int)(tnx * 4);
                    int hook1_y = tip1_y + (int)(tny * 4);
                    int hook2_x = tip2_x - (int)(tnx * 4);
                    int hook2_y = tip2_y - (int)(tny * 4);

                    // 8. TECHNOLOGICKÁ KOSTKA (Pokud jsou klepeta sevřená, sedí přesně v nich)
                    if (isToolActive) {
                        int cubeX = palmX + (int)(tux * 14);
                        int cubeY = palmY + (int)(tuy * 14);

                        // 3D Technologická kostka s modro-azurovým tělem a bílým technologickým symbolem
                        gfx.fillRoundRect(cubeX - 6, cubeY - 6, 13, 13, 2, 0x05BF);
                        gfx.fillRect(cubeX - 5, cubeY - 5, 11, 4, 0x6E7F);
                        gfx.drawRoundRect(cubeX - 6, cubeY - 6, 13, 13, 2, ST77XX_WHITE);
                        gfx.drawRoundRect(cubeX - 7, cubeY - 7, 15, 15, 3, ST77XX_BLACK);
                        gfx.drawLine(cubeX - 3, cubeY, cubeX + 3, cubeY, ST77XX_WHITE);
                        gfx.drawLine(cubeX, cubeY - 3, cubeX, cubeY + 3, ST77XX_WHITE);
                    }

                    // Vykreslení obou oranžových ramen klepeta (překrývají boky kostky, takže kostka reálně sedí uvnitř)
                    drawBeam(p1x, p1y, tip1_x, tip1_y, 4, 2, cJawOrange, cJawDark);
                    drawBeam(tip1_x, tip1_y, hook1_x, hook1_y, 4, 1, cJawOrange, cJawDark);
                    gfx.drawLine(p1x, p1y, tip1_x, tip1_y, cJawLight);

                    drawBeam(p2x, p2y, tip2_x, tip2_y, 4, 2, cJawOrange, cJawDark);
                    drawBeam(tip2_x, tip2_y, hook2_x, hook2_y, 4, 1, cJawOrange, cJawDark);
                    gfx.drawLine(p2x, p2y, tip2_x, tip2_y, cJawLight);

                    // Čepy na těle klepeta
                    gfx.fillCircle(p1x, p1y, 3, cCobotLight);
                    gfx.drawCircle(p1x, p1y, 3, ST77XX_BLACK);
                    gfx.fillCircle(p2x, p2y, 3, cCobotLight);
                    gfx.drawCircle(p2x, p2y, 3, ST77XX_BLACK);
                }
                break;
            }

            // =======================================================
            case MODE_GAME_SNAKE: {
                static GameAudioTracker snakeAudio;
                if (needsFullRedraw) {
                    snake.reset();
                    snakeAudio.sync(snake.getScore(), snake.isGameOver());
                    g_demoGameIsOver = false;
                    g_demoGameRestartRequested = false;
                }
                if (g_demoGameRestartRequested) {
                    g_demoGameRestartRequested = false;
                    snake.reset();
                    snakeAudio.triggerRestart(snake.getScore(), snake.isGameOver());
                }
                unsigned long aktualniCas = millis();
                delay = 10;
                bool boost = false;
                SensorData data = globalState.getSensorData();
                static bool snake_lastBtn[5] = {false, false, false, false, false};
                static bool snake_lastJoyBtn = false;
                static unsigned long lastSnakeAction = 0;
                static unsigned long inputHoldStartTime = 0;
                static unsigned long snake_joyBtnHoldTime = 0;
                static bool snake_resetTriggered = false;

                // Podržením joysticku (>= 400 ms) se kdykoliv resetuje hra
                if (data.joyBtn) {
                    if (snake_joyBtnHoldTime == 0) {
                        snake_joyBtnHoldTime = aktualniCas;
                        snake_resetTriggered = false;
                    } else if (!snake_resetTriggered && !data.btnDown[BTN_DOWN_CENTER] && (aktualniCas - snake_joyBtnHoldTime >= 400)) {
                        snake.reset();
                        snakeAudio.triggerRestart(snake.getScore(), snake.isGameOver());
                        snake_resetTriggered = true;
                        lastSnakeAction = aktualniCas;
                    }
                } else {
                    snake_joyBtnHoldTime = 0;
                    snake_resetTriggered = false;
                }

                if (!data.switch1) {

                    bool snakeUserMove = false;
                    // Ovládání směru hada tlačítky (D-Pad / 5 tlačítek): UP, DOWN, LEFT, RIGHT
                    if (data.btnDown[BTN_DOWN_UP] && !snake_lastBtn[BTN_DOWN_UP])          { snake.goUp();    snakeUserMove = true; }
                    if (data.btnDown[BTN_DOWN_DOWN] && !snake_lastBtn[BTN_DOWN_DOWN])      { snake.goDown();  snakeUserMove = true; }
                    if (data.btnDown[BTN_DOWN_LEFT] && !snake_lastBtn[BTN_DOWN_LEFT])      { snake.goLeft();  snakeUserMove = true; }
                    if (data.btnDown[BTN_DOWN_RIGHT] && !snake_lastBtn[BTN_DOWN_RIGHT])    { snake.goRight(); snakeUserMove = true; }

                    // Ovládání joystickem: Y < 1200 = Nahoru, Y > 2800 = Dolů, X < 1200 = Vlevo, X > 2800 = Vpravo
                    if (data.joyY < 1200)      { snake.goUp();    snakeUserMove = true; }
                    else if (data.joyY > 2800) { snake.goDown();  snakeUserMove = true; }
                    if (data.joyX < 1200)      { snake.goLeft();  snakeUserMove = true; }
                    else if (data.joyX > 2800) { snake.goRight(); snakeUserMove = true; }

                    // Detekce aktivního držení směru pro BOOST (tlačítka i joystick):
                    bool anyInputHeld = (data.btnDown[BTN_DOWN_UP] || data.btnDown[BTN_DOWN_DOWN] ||
                                        data.btnDown[BTN_DOWN_LEFT] || data.btnDown[BTN_DOWN_RIGHT] ||
                                        data.joyX < 1200 || data.joyX > 2800 ||
                                        data.joyY < 1200 || data.joyY > 2800);

                    if (anyInputHeld) {
                        if (inputHoldStartTime == 0) {
                            inputHoldStartTime = aktualniCas; // Zaznamenáme čas začátku držení
                        } else if (aktualniCas - inputHoldStartTime >= 300) {
                            boost = true; // Držíme směr déle než 300 ms -> aktivujeme Boost!
                        }
                    } else {
                        inputHoldStartTime = 0; // Uvolněno -> reset časovače Boostu
                    }

                    if (snakeUserMove) {
                        lastSnakeAction = aktualniCas;
                    }
                }
                // Restart hry po Game Over stiskem středového tlačítka (CENTER / BTN2) nebo joysticku
                // Reset rekordu při současném stisku CENTER a JOYSTICKU:
                bool comboSnake = data.btnDown[BTN_DOWN_CENTER] && data.joyBtn;
                if (snakeAudio.handleHighScoreReset(comboSnake, "snake", bestScoreSnake)) {
                    // Rekord vynulovan (NVS i zvuk)
                } else if (!comboSnake && ((data.btnDown[BTN_DOWN_CENTER] && !snake_lastBtn[BTN_DOWN_CENTER]) || (data.joyBtn && !snake_lastJoyBtn))) {
                    lastSnakeAction = aktualniCas;
                    if (snake.isGameOver()) {
                        snake.reset();
                        snakeAudio.triggerRestart(snake.getScore(), snake.isGameOver());
                    }
                }
                snake_lastJoyBtn = data.joyBtn;
                for (int i = 0; i < 5; i++) snake_lastBtn[i] = data.btnDown[i];


                if (aktualniCas - casPoslednihoKroku >= (boost ? 80 : 150)) {
                    if(data.switch1){
                        snake.autoStep(); // Autonomní mód
                    }
                    casPoslednihoKroku = aktualniCas;
                    snake.update();
                    snakeAudio.update(snake.getScore(), snake.isGameOver(),
                                      data.switch1, GameAudioTracker::SCORE_SNAKE);
                    if(!data.switch1){
                        checkAndUpdateHighScore("snake", snake.getScore(), bestScoreSnake);
                    }
                    snake.draw();
                }
                g_demoGameIsOver = snake.isGameOver();
                break;
            }
            
            // =======================================================
            case MODE_GAME_FLAPPY: {
                static GameAudioTracker flappyAudio;
                if (needsFullRedraw) {
                    flappy.reset();
                    flappy.setBestScore(bestScoreFlappy);
                    flappyAudio.sync(flappy.getScore(), flappy.getGameOver());
                    g_demoGameIsOver = false;
                    g_demoGameRestartRequested = false;
                    flappy.draw();
                }
                if (g_demoGameRestartRequested) {
                    g_demoGameRestartRequested = false;
                    flappy.reset();
                    flappy.setBestScore(bestScoreFlappy);
                    flappyAudio.triggerRestart(flappy.getScore(), flappy.getGameOver());
                    flappy.draw();
                }
                unsigned long aktualniCasFlappy = millis();
                delay = 10;
                SensorData data = globalState.getSensorData();
                static bool flappy_lastBtn = false;
                static unsigned long lastFlappyAction = 0;
                static unsigned long flappy_joyBtnHoldTime = 0;
                static bool flappy_resetTriggered = false;

                // Podržením joysticku (>= 400 ms) se kdykoliv resetuje hra Flappy Bird
                if (data.joyBtn) {
                    if (flappy_joyBtnHoldTime == 0) {
                        flappy_joyBtnHoldTime = aktualniCasFlappy;
                        flappy_resetTriggered = false;
                    } else if (!flappy_resetTriggered && !data.btnDown[BTN_DOWN_CENTER] && (aktualniCasFlappy - flappy_joyBtnHoldTime >= 400)) {
                        flappy.reset();
                        flappy.setBestScore(bestScoreFlappy);
                        flappyAudio.triggerRestart(flappy.getScore(), flappy.getGameOver());
                        flappy_resetTriggered = true;
                        lastFlappyAction = aktualniCasFlappy;
                        flappy.draw();
                    }
                } else {
                    flappy_joyBtnHoldTime = 0;
                    flappy_resetTriggered = false;
                }

                // Skok nebo restart hry při stisku kteréhokoliv tlačítka D-Padu, joysticku nebo horního tlačítka
                bool comboFlappy = data.btnDown[BTN_DOWN_CENTER] && data.joyBtn;
                if (flappyAudio.handleHighScoreReset(comboFlappy, "flappy", bestScoreFlappy)) {
                    flappy.setBestScore(bestScoreFlappy);
                    flappy.draw();
                }
                bool jumpPress = (data.btnDown[BTN_DOWN_UP] || data.btnDown[BTN_DOWN_CENTER] ||
                                  data.btnDown[BTN_DOWN_LEFT] || data.btnDown[BTN_DOWN_RIGHT] ||
                                  data.btnDown[BTN_DOWN_DOWN] || data.joyBtn || data.btnTop);
                if (!comboFlappy && jumpPress && !flappy_lastBtn) {
                    lastFlappyAction = aktualniCasFlappy;
                    if (flappy.getGameOver()) {
                        flappy.reset();
                        flappy.setBestScore(bestScoreFlappy);
                        flappyAudio.triggerRestart(flappy.getScore(), flappy.getGameOver());
                    } else {
                        flappy.jump();
                    }
                }
                flappy_lastBtn = jumpPress;

                if (aktualniCasFlappy - casPoslednihoKroku >= 40) {
                    casPoslednihoKroku = aktualniCasFlappy;
                    if (data.switch1) {
                        flappy.autoStep(); // AI Autopilot na Switch 1
                    }
                    flappy.update();
                    flappyAudio.update(flappy.getScore(), flappy.getGameOver(),
                                       data.switch1, GameAudioTracker::SCORE_POINT);
                    if (!data.switch1) {
                        checkAndUpdateHighScore("flappy", flappy.getScore(), bestScoreFlappy);
                    }
                    flappy.setBestScore(bestScoreFlappy);
                    flappy.draw();
                }
                g_demoGameIsOver = flappy.getGameOver();
                break;
            }
            // =======================================================
            case MODE_GAME_2048: {
                delay = 50;
                SensorData data = globalState.getSensorData();
                static bool g2048_lastBtn[5] = {false, false, false, false, false};
                static bool g2048_lastJoyBtn = false;
                static unsigned long lastG2048Action = 0;
                static unsigned long lastAuto2048 = 0;
                static unsigned long g2048_joyBtnHoldTime = 0;
                static bool g2048_resetTriggered = false;
                static GameAudioTracker g2048Audio;
                unsigned long now2048 = millis();

                if (needsFullRedraw) {
                    g2048.reset();
                    g2048.setBestScore(bestScore2048);
                    g2048.pohyb = true; // Vynutíme první vykreslení po startu hry
                    g2048Audio.sync(g2048.getScore(), g2048.getState() == G2048_GAME_OVER);
                    g_demoGameIsOver = false;
                    g_demoGameRestartRequested = false;
                    lastG2048Action = now2048;
                }
                if (g_demoGameRestartRequested) {
                    g_demoGameRestartRequested = false;
                    g2048.reset();
                    g2048.setBestScore(bestScore2048);
                    g2048Audio.triggerRestart(g2048.getScore(), g2048.getState() == G2048_GAME_OVER);
                    g2048.pohyb = true;
                }

                bool userAction = false;

                // Podržením joysticku (>= 400 ms) se kdykoliv resetuje hra 2048
                if (data.joyBtn) {
                    if (g2048_joyBtnHoldTime == 0) {
                        g2048_joyBtnHoldTime = now2048;
                        g2048_resetTriggered = false;
                    } else if (!g2048_resetTriggered && !data.btnDown[BTN_DOWN_CENTER] && (now2048 - g2048_joyBtnHoldTime >= 400)) {
                        g2048.reset();
                        g2048Audio.triggerRestart(g2048.getScore(), g2048.getState() == G2048_GAME_OVER);
                        g2048.pohyb = true;
                        g2048_resetTriggered = true;
                        lastG2048Action = now2048;
                    }
                } else {
                    g2048_joyBtnHoldTime = 0;
                    g2048_resetTriggered = false;
                }

                // Reset rekordu 2048 při současném stisku CENTER a JOYSTICKU:
                bool combo2048 = data.btnDown[BTN_DOWN_CENTER] && data.joyBtn;
                if (g2048Audio.handleHighScoreReset(combo2048, "2048", bestScore2048)) {
                    g2048.setBestScore(bestScore2048);
                    g2048.pohyb = true;
                } else if (!combo2048 && data.joyBtn && !g2048_lastJoyBtn) {
                    // Stisk samotného joysticku restartuje hru
                    g2048.reset();
                    g2048Audio.triggerRestart(g2048.getScore(), g2048.getState() == G2048_GAME_OVER);
                    g2048.pohyb = true;
                }
                g2048_lastJoyBtn = data.joyBtn;

                // AI Autopilot na přepínači Switch 1 (krok každých 180 ms)
                if (data.switch1) {
                    if (now2048 - lastAuto2048 >= 180) {
                        lastAuto2048 = now2048;
                        g2048.autoStep();
                        g2048.pohyb = true;
                    }
                } else {
                    // Ovládání tlačítky (D-Pad / 5 tlačítek): UP, DOWN, LEFT, RIGHT, a CENTER (Reset)
                    if (data.btnDown[BTN_DOWN_UP] && !g2048_lastBtn[BTN_DOWN_UP])          { g2048.moveUp();    userAction = true; }
                    if (data.btnDown[BTN_DOWN_DOWN] && !g2048_lastBtn[BTN_DOWN_DOWN])      { g2048.moveDown();  userAction = true; }
                    if (data.btnDown[BTN_DOWN_LEFT] && !g2048_lastBtn[BTN_DOWN_LEFT])      { g2048.moveLeft();  userAction = true; }
                    if (data.btnDown[BTN_DOWN_RIGHT] && !g2048_lastBtn[BTN_DOWN_RIGHT])    { g2048.moveRight(); userAction = true; }
                    if (data.btnDown[BTN_DOWN_CENTER] && !g2048_lastBtn[BTN_DOWN_CENTER] && !data.joyBtn) {
                        g2048.reset();
                        g2048Audio.triggerRestart(g2048.getScore(), g2048.getState() == G2048_GAME_OVER);
                        userAction = true;
                    }

                    // Ovládání analogovým joystickem: Y < 1200 = Nahoru, Y > 2800 = Dolů, X < 1200 = Vlevo, X > 2800 = Vpravo
                    static bool joyMoved = false;
                    if (data.joyY < 1200 && !joyMoved)      { g2048.moveUp();    joyMoved = true; userAction = true; }
                    else if (data.joyY > 2800 && !joyMoved) { g2048.moveDown();  joyMoved = true; userAction = true; }
                    else if (data.joyX < 1200 && !joyMoved) { g2048.moveLeft();  joyMoved = true; userAction = true; }
                    else if (data.joyX > 2800 && !joyMoved) { g2048.moveRight(); joyMoved = true; userAction = true; }
                    else if (data.joyX >= 1200 && data.joyX <= 2800 && data.joyY >= 1200 && data.joyY <= 2800) {
                        joyMoved = false;
                    }

                    if (userAction) {
                        lastG2048Action = now2048;
                    }

                    for (int i = 0; i < 5; i++) g2048_lastBtn[i] = data.btnDown[i];
                }
                
                // Překreslí se POUZE když si hra vyžádá překreslení (tzn. změnil se stav)
                if (g2048.pohyb) {
                    if (!data.switch1) {
                        checkAndUpdateHighScore("2048", g2048.getScore(), bestScore2048);
                    }
                    g2048.setBestScore(bestScore2048);
                    g2048.draw();
                    g2048.pohyb = false; // Sníme flag, abychom nekreslili pořád
                }
                g2048Audio.update(g2048.getScore(), g2048.getState() == G2048_GAME_OVER,
                                  data.switch1, GameAudioTracker::SCORE_NONE);
                g_demoGameIsOver = (g2048.getState() == G2048_GAME_OVER);
                break;
            }

            // =======================================================
            // MÓD: HRA TETRIS (Následuje po 2048)
            // =======================================================
            case MODE_GAME_TETRIS: {
                delay = 20; // 50 Hz smyčka pro plynulé čtení tlačítek
                SensorData data = globalState.getSensorData();
                static bool tetris_lastBtn[5] = {false, false, false, false, false};
                static bool tetris_lastJoyBtn = false;
                static unsigned long casPoslednihoKroku = 0;
                static unsigned long lastMoveXTime = 0;
                static int lastDirX = 0;
                static unsigned long lastDownTime = 0;
                static bool wasDownHeld = false;
                static bool lastUpState = false;
                static unsigned long tetris_joyBtnHoldTime = 0;
                static bool tetris_resetTriggered = false;
                static GameAudioTracker tetrisAudio;
                unsigned long aktualniCas = millis();

                if (needsFullRedraw) {
                    tetris.reset();
                    casPoslednihoKroku = aktualniCas;
                    lastMoveXTime = 0;
                    lastDirX = 0;
                    lastDownTime = 0;
                    wasDownHeld = false;
                    lastUpState = false;
                    tetrisAudio.sync(tetris.getScore(), tetris.isGameOver());
                    g_demoGameIsOver = false;
                    g_demoGameRestartRequested = false;
                    tetris.draw();
                }
                if (g_demoGameRestartRequested) {
                    g_demoGameRestartRequested = false;
                    tetris.reset();
                    casPoslednihoKroku = aktualniCas;
                    tetrisAudio.triggerRestart(tetris.getScore(), tetris.isGameOver());
                    tetris.draw();
                }

                // Podržením joysticku (>= 400 ms) se kdykoliv resetuje hra Tetris
                if (data.joyBtn) {
                    if (tetris_joyBtnHoldTime == 0) {
                        tetris_joyBtnHoldTime = aktualniCas;
                        tetris_resetTriggered = false;
                    } else if (!tetris_resetTriggered && !data.btnDown[BTN_DOWN_CENTER] && (aktualniCas - tetris_joyBtnHoldTime >= 400)) {
                        tetris.reset();
                        casPoslednihoKroku = aktualniCas;
                        tetris_resetTriggered = true;
                        tetrisAudio.triggerRestart(tetris.getScore(), tetris.isGameOver());
                        tetris.draw();
                    }
                } else {
                    tetris_joyBtnHoldTime = 0;
                    tetris_resetTriggered = false;
                }

                // Reset rekordu při současném stisku tlačítka CENTER a JOYSTICKU
                bool comboTetris = data.btnDown[BTN_DOWN_CENTER] && data.joyBtn;
                if (tetrisAudio.handleHighScoreReset(comboTetris, "tetris", bestScoreTetris)) {
                    tetris.draw();
                } else if (!comboTetris && data.joyBtn && !tetris_lastJoyBtn) {
                    // Pouze stisk joysticku samotného restartuje hru
                    tetris.reset();
                    casPoslednihoKroku = aktualniCas;
                    tetrisAudio.triggerRestart(tetris.getScore(), tetris.isGameOver());
                    tetris.draw();
                }
                tetris_lastJoyBtn = data.joyBtn;

                bool userMove = false;

                // 1. Horizontální pohyb (Doleva / Doprava) - plynulé opakování při držení (DAS)
                int currentDirX = 0;
                if (data.joyX < 1200 || data.btnDown[BTN_DOWN_LEFT]) {
                    currentDirX = -1;
                } else if (data.joyX > 2800 || data.btnDown[BTN_DOWN_RIGHT]) {
                    currentDirX = 1;
                }

                if (currentDirX != 0) {
                    if (currentDirX != lastDirX) {
                        // Okamžitý první krok při vychýlení
                        if (currentDirX == -1) tetris.moveLeft();
                        else tetris.moveRight();
                        userMove = true;
                        lastDirX = currentDirX;
                        lastMoveXTime = aktualniCas + 170; // Úvodní zpoždění před opakováním
                    } else if (aktualniCas >= lastMoveXTime) {
                        // Plynulý posun během držení každých 75 ms bez nutnosti vracet joystick do nuly
                        if (currentDirX == -1) tetris.moveLeft();
                        else tetris.moveRight();
                        userMove = true;
                        lastMoveXTime = aktualniCas + 75;
                    }
                } else {
                    lastDirX = 0;
                }

                // 2. Vertikální pohyb dolů (Zrychlený pád / Soft drop) - plynulé opakování při držení
                bool isDown = (data.joyY > 2800 || data.btnDown[BTN_DOWN_DOWN]);
                if (isDown) {
                    if (!wasDownHeld) {
                        tetris.update();
                        userMove = true;
                        wasDownHeld = true;
                        casPoslednihoKroku = aktualniCas;
                        lastDownTime = aktualniCas + 140; // Prodleva před sérií pádu
                    } else if (aktualniCas >= lastDownTime) {
                        tetris.update();
                        userMove = true;
                        casPoslednihoKroku = aktualniCas;
                        lastDownTime = aktualniCas + 55;  // Plynulý pád každých 55 ms při držení
                    }
                } else {
                    wasDownHeld = false;
                }

                // 3. Rotace (Nahoru) - 1 otočení na jedno vychýlení/stisk
                bool isUp = (data.joyY < 1200 || data.btnDown[BTN_DOWN_UP]);
                if (isUp && !lastUpState) {
                    tetris.rotate();
                    userMove = true;
                }
                lastUpState = isUp;

                // 4. Hard drop (okamžitý dopad na středové tlačítko D-Padu)
                if (data.btnDown[BTN_DOWN_CENTER] && !tetris_lastBtn[BTN_DOWN_CENTER] && !data.joyBtn) {
                    tetris.boost();
                    userMove = true;
                }

                // Pokud hráč pohnul kostkou, hned překreslíme a aktualizujeme skóre
                if (userMove) {
                    if (!data.switch1) {
                        checkAndUpdateHighScore("tetris", tetris.getScore(), bestScoreTetris);
                    }
                    tetris.draw();
                }

                // 5. Automatický gravitační krok (každých 400 ms), pokud hráč nedrží pád dolů
                int krokDelay = 400;
                if (!isDown) {
                    if (data.switch1) {
                        // AI Autopilot na přepínači Switch 1 (krok každých 150 ms)
                        if (aktualniCas - casPoslednihoKroku >= 150) {
                            casPoslednihoKroku = aktualniCas;
                            tetris.autoStep();
                            tetris.draw();
                        }
                    } else if (aktualniCas - casPoslednihoKroku >= (unsigned long)krokDelay) {
                        casPoslednihoKroku = aktualniCas;
                        tetris.update();
                        checkAndUpdateHighScore("tetris", tetris.getScore(), bestScoreTetris);
                        tetris.draw();
                    }
                }

                tetrisAudio.update(tetris.getScore(), tetris.isGameOver(),
                                   data.switch1, GameAudioTracker::SCORE_TETRIS);
                g_demoGameIsOver = tetris.isGameOver();
                for (int i = 0; i < 5; i++) tetris_lastBtn[i] = data.btnDown[i];
                break;
            }

            // =======================================================
            // MÓD: WI-FI PŘIPOJENÍ & QR KÓD (Návrh Wi-Fi 1)
            // =======================================================
            case MODE_WIFI_CONNECT: {
                delay = 100; // 10 fps
                SensorData data = globalState.getSensorData();
                uint8_t stations = data.wifiStationsCount;
                static uint8_t lastStations = 255;
                static int lastDistTenths[SensorData::MAX_WIFI_STATIONS] = {-999, -999, -999, -999};
                static int8_t lastRssi[SensorData::MAX_WIFI_STATIONS] = {-120, -120, -120, -120};
                static bool lastStale[SensorData::MAX_WIFI_STATIONS] = {false, false, false, false};
                static int lastCalib1m = -1;

                // A) STATICKÁ MASKA (Vykreslí se pouze 1x při vstupu do módu)
                if (needsFullRedraw) {
                    lastStations = 255;
                    lastCalib1m = -1;
                    for (uint8_t i = 0; i < SensorData::MAX_WIFI_STATIONS; i++) {
                        lastDistTenths[i] = -999;
                        lastRssi[i] = -120;
                        lastStale[i] = false;
                    }

                    // 1. Levý panel (béžovo-oranžový 0xFED7, 0..105 px)
                    gfx.fillRect(0, 0, 106, 240, 0xFED7);

                    // 2. Pravý panel (ztlumená bílá proti oslnění, 106..319 px)
                    gfx.fillRect(106, 0, 214, 240, gfx.color565(180, 180, 180));

                    // 3. Rámečky a svislá předělová linka
                    gfx.drawRect(0, 0, 320, 240, ST77XX_BLACK);
                    gfx.drawLine(106, 0, 106, 239, ST77XX_BLACK);

                    // 4. Titulek "WIFI"
                    gfx.drawTextPartial(29, 16, "WIFI", ST77XX_BLACK, 0xFED7, 2);

                    // 5. Statické popisky
                    gfx.drawTextPartial(26, 110, "zarizeni:", ST77XX_BLACK, 0xFED7, 1);
                    gfx.drawTextPartial(16, 152, "VZDALENOST:", ST77XX_BLACK, 0xFED7, 1);

                    // 6. QR kód vycentrovaný na pravém panelu (29x29 modulů, scale=6 -> 174x174 px)
                    gfx.drawQRCode(140, 45, 5);
                }

                // B) DYNAMICKÁ ČÁST (Individuální vzdálenost pro každé připojené zařízení)
                int curDistTenths[SensorData::MAX_WIFI_STATIONS];
                int8_t curRssi[SensorData::MAX_WIFI_STATIONS];
                bool curStale[SensorData::MAX_WIFI_STATIONS];
                bool curCalib1m = data.wifiRssi1mCalibrating;
                bool infoChanged = needsFullRedraw || (stations != lastStations);

                for (uint8_t i = 0; i < SensorData::MAX_WIFI_STATIONS; i++) {
                    if (i < stations && data.wifiStationActive[i] && data.wifiStationDistM[i] > 0.1f) {
                        float dM = data.wifiStationDistM[i];
                        if (lastDistTenths[i] <= 0 || fabsf(dM - (lastDistTenths[i] / 10.0f)) >= 0.08f) {
                            curDistTenths[i] = (int)lroundf(dM * 10.0f);
                        } else {
                            curDistTenths[i] = lastDistTenths[i];
                        }
                        curRssi[i] = data.wifiStationRssi[i];
                        curStale[i] = data.wifiStationStale[i];
                    } else {
                        curDistTenths[i] = 0;
                        curRssi[i] = -100;
                        curStale[i] = false;
                    }

                    if (curDistTenths[i] != lastDistTenths[i] ||
                        abs((int)curRssi[i] - (int)lastRssi[i]) >= 2 ||
                        curStale[i] != lastStale[i]) {
                        infoChanged = true;
                    }
                }

                if (infoChanged) {
                    bool countChanged = needsFullRedraw || (stations != lastStations);
                    lastStations = stations;
                    for (uint8_t i = 0; i < SensorData::MAX_WIFI_STATIONS; i++) {
                        lastDistTenths[i] = curDistTenths[i];
                        lastRssi[i] = curRssi[i];
                        lastStale[i] = curStale[i];
                    }

                    uint16_t wifiColor = (stations > 0) ? 0x07E0 : 0xF800; // Zelená při připojení, červená při 0

                    if (countChanged) {
                        // 1. Překreslení Wi-Fi ikony a počtu zařízení
                        gfx.fillRect(20, 46, 66, 48, 0xFED7);
                        gfx.drawWifiIcon(53, 65, wifiColor, 0xFED7);

                        String sCount = String(stations);
                        int wCount = sCount.length() * 12;
                        gfx.fillRect(20, 124, 66, 22, 0xFED7);
                        gfx.drawTextPartial(53 - wCount / 2, 126, sCount, wifiColor, 0xFED7, 2);
                    }

                    // 2. Zobrazení vzdáleností pro 0 / 1 / 2 / 3-4 telefony (horní část y=162..220)
                    gfx.fillRect(2, 162, 103, 59, 0xFED7);

                    auto formatDist = [](int tenths, bool stale, bool allowLongDec) -> String {
                        if (tenths <= 0) return "---";
                        if (tenths >= 150) return stale ? ">15m?" : ">15m";
                        if (!allowLongDec && tenths >= 100 && stale) {
                            return "~" + String((int)((tenths + 5) / 10)) + "m?";
                        }
                        String s = "~" + String(tenths / 10.0f, 1) + "m";
                        if (stale) s += "?";
                        return s;
                    };

                    if (stations == 0) {
                        String sNone = "---";
                        int wNone = sNone.length() * 12;
                        gfx.drawTextPartial(53 - wNone / 2, 184, sNone, ST77XX_BLACK, 0xFED7, 2);
                    } else if (stations == 1) {
                        String sDist = formatDist(curDistTenths[0], curStale[0], true);
                        int wDist = sDist.length() * 12;
                        uint16_t txtCol = curStale[0] ? 0x8410 : ST77XX_BLACK;
                        gfx.drawTextPartial(53 - wDist / 2, 172, sDist, txtCol, 0xFED7, 2);

                        if (curRssi[0] < 0 && curRssi[0] > -98) {
                            String sRssi = String((int)curRssi[0]) + (curStale[0] ? " dBm?" : " dBm");
                            int wRssi = sRssi.length() * 6;
                            gfx.drawTextPartial(53 - wRssi / 2, 198, sRssi, 0x4208, 0xFED7, 1);
                        }
                    } else if (stations == 2) {
                        for (uint8_t i = 0; i < 2; i++) {
                            String row = String(i + 1) + ":" + formatDist(curDistTenths[i], curStale[i], false);
                            int wRow = row.length() * 12;
                            uint16_t txtCol = curStale[i] ? 0x8410 : ST77XX_BLACK;
                            gfx.drawTextPartial(53 - wRow / 2, 164 + i * 22, row, txtCol, 0xFED7, 2);
                        }
                        if (curRssi[0] > -98 && curRssi[1] > -98) {
                            String rssiLine = String((int)curRssi[0]) + "/" + String((int)curRssi[1]) + "dBm";
                            int wRssi = rssiLine.length() * 6;
                            gfx.drawTextPartial(53 - wRssi / 2, 210, rssiLine, 0x4208, 0xFED7, 1);
                        }
                    } else {
                        for (uint8_t i = 0; i < stations && i < SensorData::MAX_WIFI_STATIONS; i++) {
                            String row = String(i + 1) + ":" + formatDist(curDistTenths[i], curStale[i], true);
                            if (curRssi[i] > -98 && curRssi[i] < 0) {
                                row += " " + String((int)curRssi[i]) + "dB";
                            }
                            uint16_t txtCol = curStale[i] ? 0x8410 : ST77XX_BLACK;
                            gfx.drawTextPartial(8, 163 + i * 15, row, txtCol, 0xFED7, 1);
                        }
                    }

                    // Obnova oddělovací linky a spodního okraje
                    gfx.drawLine(106, 0, 106, 239, ST77XX_BLACK);
                }

                // Spodní nápověda / stav 1m kalibrace (y=223..237)
                if (needsFullRedraw || (int)curCalib1m != lastCalib1m) {
                    lastCalib1m = (int)curCalib1m;
                    gfx.fillRect(2, 223, 103, 15, 0xFED7);
                    const char *hint = curCalib1m ? "KALIB. 1m..." : "[Joy:Kal.1m]";
                    uint16_t hintCol = curCalib1m ? 0x001F : 0x4208;
                    int wHint = (int)strlen(hint) * 6;
                    gfx.drawTextPartial(53 - wHint / 2, 226, hint, hintCol, 0xFED7, 1);
                    gfx.drawRect(0, 0, 320, 240, ST77XX_BLACK);
                    gfx.drawLine(106, 0, 106, 239, ST77XX_BLACK);
                }
                break;
            }

            // =======================================================
            // MÓD: WI-FI CSI RADAR & DETEKCE POHYBU (Návrh Wi-Fi 2)
            // =======================================================
            case MODE_WIFI_RADAR: {
                delay = 50; // 20 fps
                SensorData data = globalState.getSensorData();

                static float histCsi[60]; // 60 vzorků (1 vzorek za sekundu = 1 minuta historie)
                static float periodPeakCsi = 1.0f;
                static unsigned long lastCsiSampleTime = 0;
                static bool csiGraphInit = false;
                static int lastStateBox = -1; // 0 = kalibrace, 1 = klid, 2 = pohyb, 3 = odpojeno
                static uint8_t lastCalibSec = 255;
                static bool lastHasClient = false;
                static uint8_t lastDetStations = 255;

                bool hasClient = (data.wifiStationsCount > 0);
                unsigned long now = millis();

                if (!csiGraphInit || modeJustChanged || !hasClient) {
                    for (int i = 0; i < 60; i++) histCsi[i] = 1.0f;
                    csiGraphInit = true;
                    periodPeakCsi = 1.0f;
                    lastCsiSampleTime = now;
                }

                if (hasClient && data.wifiMotionMetric > periodPeakCsi) {
                    periodPeakCsi = data.wifiMotionMetric;
                }

                bool clientAppeared = (hasClient && !lastHasClient);

                // A) STATICKÁ MASKA
                if (needsFullRedraw || hasClient != lastHasClient) {
                    lastHasClient = hasClient;
                    lastDetStations = 255;
                    lastStateBox = -1;
                    lastCalibSec = 255;

                    // 1. Bílé pozadí
                    gfx.fillRect(0, 0, 320, 240, ST77XX_WHITE);

                    // 2. Levá horní část: Titulek
                    gfx.drawTextPartial(16, 38, "WIFI -->", ST77XX_BLACK, ST77XX_WHITE, 2);
                    gfx.drawTextPartial(16, 62, "Detection", ST77XX_BLACK, ST77XX_WHITE, 2);

                    // 3. Rámečky a dělící linky
                    gfx.drawRect(0, 0, 320, 240, ST77XX_BLACK);
                    gfx.drawLine(140, 0, 140, 120, ST77XX_BLACK);
                    gfx.drawLine(0, 120, 319, 120, ST77XX_BLACK);

                    // Pokud NENÍ připojen žádný mobil, zobrazíme velkou informativní obrazovku
                    if (!hasClient) {
                        gfx.fillRect(1, 121, 318, 118, 0xF7BE); // Jemné šedobílé pozadí
                        gfx.drawTextPartial(22, 145, "CEKAM NA PRIPOJENI...", 0xF800, 0xF7BE, 2);
                        gfx.drawTextPartial(18, 178, "CSI radar potrebuje telefon pro odraz vln.", ST77XX_BLACK, 0xF7BE, 1);
                        gfx.drawTextPartial(18, 198, "1. Pripoj se k Wi-Fi: ESP-Demo-Box", 0x001F, 0xF7BE, 1);
                        gfx.drawTextPartial(18, 216, "2. Nebo naskenuj QR kod v modu Wi-Fi QR.", ST77XX_DARKGREY, 0xF7BE, 1);
                        gfx.drawRect(0, 0, 320, 240, ST77XX_BLACK);
                        gfx.drawLine(0, 120, 319, 120, ST77XX_BLACK);
                    }
                }

                // B) DYNAMICKÁ ČÁST 0 - Stav připojených telefonů v levém horním poli
                if (needsFullRedraw || data.wifiStationsCount != lastDetStations) {
                    lastDetStations = data.wifiStationsCount;
                    gfx.fillRect(10, 86, 124, 30, ST77XX_WHITE);
                    String sCnt = "Zarizeni: " + String(data.wifiStationsCount);
                    gfx.drawTextPartial(16, 88, sCnt, hasClient ? 0x03E0 : 0xF800, ST77XX_WHITE, 1);
                    gfx.drawTextPartial(16, 102, "[Joy: Kalib.]", hasClient ? 0x001F : 0x8410, ST77XX_WHITE, 1);
                }

                // B) DYNAMICKÁ ČÁST 1 - HORNÍ VÝSTRAŽNÝ / STAVOVÝ BOX (Vpravo nahoře)
                int currentStateBox;
                if (!hasClient) {
                    currentStateBox = 3; // ODPOJENO
                } else if (data.wifiCsiCalibrating) {
                    currentStateBox = 0; // KALIBRACE
                } else if (data.wifiMotionDetected) {
                    currentStateBox = 2; // POHYB
                } else {
                    currentStateBox = 1; // KLID
                }

                if (needsFullRedraw || currentStateBox != lastStateBox) {
                    int prevStateBox = lastStateBox;
                    lastStateBox = currentStateBox;

                    if (currentStateBox == 3) { // ODPOJENO (Žádný mobil)
                        gfx.fillRect(141, 1, 178, 118, 0xFED7); // Světle oranžová
                        gfx.drawTextPartial(158, 38, "ZADNY MOBIL", 0xF800, 0xFED7, 2);
                        gfx.drawTextPartial(170, 68, "Odpojeno", ST77XX_BLACK, 0xFED7, 2);
                    } else if (currentStateBox == 0) { // KALIBRACE
                        lastCalibSec = data.wifiCsiCalibSecLeft;
                        gfx.fillRect(141, 1, 178, 118, 0xFED7); // Světle oranžová/žlutá
                        gfx.drawTextPartial(168, 38, "KALIBRACE...", ST77XX_BLACK, 0xFED7, 2);
                        String sLeft = "Zbyva: " + String(data.wifiCsiCalibSecLeft) + "s";
                        gfx.drawTextPartial(180, 68, sLeft, ST77XX_BLACK, 0xFED7, 2);
                    } else if (currentStateBox == 2) { // POHYB DETEKOVÁN! (Červený box + ! ! !)
                        if (prevStateBox == 0 || prevStateBox == 1) {
                            #ifdef ENABLE_BUZZER
                            sensorManager.playMotionAlertSound();
                            #endif
                        }
                        gfx.fillRect(141, 1, 178, 118, 0xFCD3); // Lososová/růžovo-červená
                        gfx.drawTextPartial(172, 42, "! ! !", 0xF800, 0xFCD3, 4); // Velké červené vykřičníky (vycentrované)
                    } else { // KLID / OK
                        gfx.fillRect(141, 1, 178, 118, 0xCE79); // Světle zelená
                        gfx.drawTextPartial(159, 50, "[ KLID ]", 0x03E0, 0xCE79, 3); // Vycentrované uvnitř pravého boxu
                    }
                    gfx.drawLine(140, 0, 140, 120, ST77XX_BLACK);
                    gfx.drawLine(0, 120, 319, 120, ST77XX_BLACK);
                } else if (currentStateBox == 0 && data.wifiCsiCalibSecLeft != lastCalibSec) {
                    lastCalibSec = data.wifiCsiCalibSecLeft;
                    gfx.fillRect(142, 62, 174, 30, 0xFED7);
                    String sLeft = "Zbyva: " + String(data.wifiCsiCalibSecLeft) + "s";
                    gfx.drawTextPartial(180, 68, sLeft, ST77XX_BLACK, 0xFED7, 2);
                }

                // C) DYNAMICKÁ ČÁST 2 - 60SEKUNDOVÝ DVOJBAREVNÝ GRAF (Peak-hold 1 s vzorky, bez extra posunu při překreslení)
                if (hasClient) {
                    bool drawGraphNow = needsFullRedraw || clientAppeared;
                    if (now - lastCsiSampleTime >= 1000) { // 1 vzorek za sekundu = 60s graf
                        lastCsiSampleTime = now;

                        // Posun historie
                        for (int i = 0; i < 59; i++) {
                            histCsi[i] = histCsi[i + 1];
                        }
                        histCsi[59] = (periodPeakCsi > data.wifiMotionMetric) ? periodPeakCsi : data.wifiMotionMetric;
                        periodPeakCsi = data.wifiMotionMetric;
                        drawGraphNow = true;
                    }

                    if (drawGraphNow) {
                        float thresh = (data.wifiThreshold > 0.1f) ? data.wifiThreshold : 2.4f;
                        int yThresh = 236 - (int)(constrain(thresh, 0.0f, 8.0f) * 11.0f);
                        yThresh = constrain(yThresh, 128, 234);

                        int xBase = 2;
                        int totalW = 316;

                        for (int i = 0; i < 59; i++) {
                            int x1 = xBase + (i * totalW) / 59;
                            int x2 = xBase + ((i + 1) * totalW) / 59;

                            int y1 = 236 - (int)(constrain(histCsi[i], 0.0f, 8.0f) * 11.0f);
                            int y2 = 236 - (int)(constrain(histCsi[i + 1], 0.0f, 8.0f) * 11.0f);
                            y1 = constrain(y1, 126, 236);
                            y2 = constrain(y2, 126, 236);

                            for (int px = x1; px <= x2; px++) {
                                int py = y1 + (y2 - y1) * (px - x1) / (x2 - x1);
                                py = constrain(py, 126, 236);

                                // 1. Bílé pozadí nad křivkou
                                if (py > 122) {
                                    gfx.drawLine(px, 122, px, py - 1, ST77XX_WHITE);
                                }
                                // 2. Tmavá křivka
                                gfx.drawLine(px, py, px, min(py + 1, 236), ST77XX_BLACK);

                                // 3. Výplň pod křivkou:
                                // Nad prahem (py < yThresh) -> Červená výplň (POHYB)
                                // Pod prahem (py >= yThresh) -> Zelená výplň (KLID)
                                if (py + 2 <= yThresh) {
                                    gfx.drawLine(px, py + 2, px, yThresh, 0xFCD3); // Červená horní zóna poplachu
                                    if (yThresh + 1 <= 237) {
                                        gfx.drawLine(px, yThresh + 1, px, 237, 0xCE79); // Zelená spodní klidová zóna
                                    }
                                } else if (py + 2 <= 237) {
                                    gfx.drawLine(px, py + 2, px, 237, 0xCE79); // Zelená klidová zóna
                                }
                            }
                        }

                        // Prahová horizontální čára přes graf
                        for (int px = 4; px < 316; px += 4) {
                            gfx.drawLine(px, yThresh, px + 2, yThresh, 0x7BEF); // Šedá čárkovaná linie prahu
                        }

                        // Časové značky 60s, 30s, 0s
                        gfx.drawTextPartial(6, 227, "60s", ST77XX_BLACK, 0xCE79, 1);
                        gfx.drawTextPartial(150, 227, "30s", ST77XX_BLACK, 0xCE79, 1);
                        gfx.drawTextPartial(296, 227, "0s", ST77XX_BLACK, 0xCE79, 1);

                        // Obnova oddělovacích linek
                        gfx.drawRect(0, 0, 320, 240, ST77XX_BLACK);
                        gfx.drawLine(0, 120, 319, 120, ST77XX_BLACK);
                    }
                }
                break;
            }

            // =======================================================
            case MODE_DOCS: {
                delay = 50;
                static int docPage = 0;
                static int lastDocPage = -1;
                static bool lastBtnDownL = false;
                static bool lastBtnDownR = false;

                SensorData data = globalState.getSensorData();

                // Listování stránkami dokumentace:
                // Dolní tlačítka SW1 (vlevo) a SW3 (vpravo), případně joystick X
                bool btnL = data.btnDown[0] || (data.joyX < 1000);
                bool btnR = data.btnDown[2] || (data.joyX > 3000);

                if (btnL && !lastBtnDownL) {
                    if (docPage > 0) docPage--;
                }
                if (btnR && !lastBtnDownR) {
                    if (docPage < 2) docPage++;
                }
                lastBtnDownL = btnL;
                lastBtnDownR = btnR;

                if (needsFullRedraw || docPage != lastDocPage) {
                    lastDocPage = docPage;
                    gfx.clearScreen(0x000F); // Tmavě modrá

                    // Horní lišta
                    gfx.fillRect(0, 0, 320, 30, 0x01B1);
                    char header[32];
                    snprintf(header, sizeof(header), "DOKUMENTACE [%d/3]", docPage + 1);
                    gfx.drawTextPartial(45, 7, header, ST77XX_YELLOW, 0x01B1, 2);
                    gfx.drawLine(0, 30, 319, 30, ST77XX_CYAN);

                    // Spodní navigační lišta
                    gfx.drawLine(0, 215, 319, 215, 0x4208);
                    gfx.drawTextPartial(15, 222, "[< SW1 / Joy]  Listovat  [SW3 / Joy >]", ST77XX_WHITE, 0x000F, 1);

                    // Obsah stránek dokumentace
                    switch (docPage) {
                        case 0: // Úvod a autor
                            gfx.drawTextPartial(15, 45, "Maturitni prace: ESP-DEMO-BOX", ST77XX_GREEN, 0x000F, 2);
                            gfx.drawTextPartial(15, 75, "Autor: Nik", ST77XX_WHITE, 0x000F, 1);
                            gfx.drawTextPartial(15, 95, "Platforma: 2x ESP32 (S3 + WROOM)", ST77XX_WHITE, 0x000F, 1);
                            gfx.drawTextPartial(15, 115, "Komunikace: Obousmerny UART s CRC", ST77XX_WHITE, 0x000F, 1);
                            gfx.drawTextPartial(15, 135, "Vybaveni: 2x Displej, IMU, Lasery,", ST77XX_WHITE, 0x000F, 1);
                            gfx.drawTextPartial(15, 155, "  barevny RGB senzor, serva, hry.", ST77XX_WHITE, 0x000F, 1);
                            gfx.drawTextPartial(15, 185, "-> Dalsi stranka: Hardwarove bloky", 0xFD20, 0x000F, 1);
                            break;

                        case 1: // Hardwarové bloky
                            gfx.drawTextPartial(15, 45, "HARDWARE & PERIFERIE", ST77XX_CYAN, 0x000F, 2);
                            gfx.drawTextPartial(15, 75, "Horni panel (ESP32-S3):", ST77XX_YELLOW, 0x000F, 1);
                            gfx.drawTextPartial(15, 92, "- TFT 320x240, LCD 1602, 7-seg", ST77XX_WHITE, 0x000F, 1);
                            gfx.drawTextPartial(15, 107, "- IMU LSM6DS3, VL53L0X, HC-SR04", ST77XX_WHITE, 0x000F, 1);
                            gfx.drawTextPartial(15, 122, "- TCS34725, DHT11, IR senzory", ST77XX_WHITE, 0x000F, 1);
                            gfx.drawTextPartial(15, 142, "Dolni panel (ESP32-WROOM):", ST77XX_YELLOW, 0x000F, 1);
                            gfx.drawTextPartial(15, 159, "- Smart Servo LX-16A, MG996R", ST77XX_WHITE, 0x000F, 1);
                            gfx.drawTextPartial(15, 174, "- OLED SSD1306, Joystick, Enkoder", ST77XX_WHITE, 0x000F, 1);
                            break;

                        case 2: // Filesystém a fotky
                            gfx.drawTextPartial(15, 45, "FOTKY A PODKLADY", ST77XX_MAGENTA, 0x000F, 2);
                            gfx.drawTextPartial(15, 75, "Pripraveno pro LittleFS / JPEG:", ST77XX_WHITE, 0x000F, 1);
                            gfx.drawTextPartial(15, 100, "- Pamet Flash: 16 MB celkem", ST77XX_WHITE, 0x000F, 1);
                            gfx.drawTextPartial(15, 120, "- Volny prostor pro data: 7 MB", ST77XX_GREEN, 0x000F, 1);
                            gfx.drawTextPartial(15, 145, "- Moznost nahrat schemata,", ST77XX_WHITE, 0x000F, 1);
                            gfx.drawTextPartial(15, 165, "  fotografie konstrukce i texty.", ST77XX_WHITE, 0x000F, 1);
                            break;
                    }
                }
                break;
            }
            
            // =======================================================
            case MODE_SLEEP: {
                Serial.println("\n[SYSTEM] Pozadavek na rezim Light Sleep...");

                // 1. Zhasneme TFT displej a vypneme jeho podsvícení
                gfx.clearScreen(ST77XX_BLACK);
                #if defined(PIN_TFT_LED) && (PIN_TFT_LED >= 0)
                    digitalWrite(PIN_TFT_LED, LOW);
                #endif

                // 2. Vypneme 3x LED diody na horním panelu
                #ifdef ENABLE_LEDS
                    sensorManager.setLeds(false, false, false);
                #endif

                // 3. Zhasneme 8-LED WS2812B pásek a vestavěnou RGB LED na desce ESP32 (GPIO 38)
                #ifdef ENABLE_WS2812B
                    uint32_t offLeds[8] = {0};
                    sensorManager.setLedStrip(offLeds, 0);
                    sensorManager.setBuiltinRgb(0, 0, 0);
                #endif

                // 4. Vypneme a bezpečně zajistíme bzučák před spánkem (HIGH = TICHO)
                #ifdef ENABLE_BUZZER
                    sensorManager.prepareBuzzerForSleep();
                #endif

                // 5. Zhasneme 7-segmentový displej (3 mezery místo "---")
                #ifdef ENABLE_74HC595
                    sensorManager.set7SegmentText("   ");
                    globalState.update7Segment(-1);
                #endif

                // 6. Zhasneme I2C LCD 1602 displej a jeho podsvícení
                #ifdef ENABLE_LCD1602
                    sensorManager.setLCDBacklight(false);
                #endif

                // 7. Zhasneme LED osvětlení barevného senzoru TCS34725
                #if defined(PIN_TCS_LED) && (PIN_TCS_LED >= 0)
                    sensorManager.setColorSensorLed(false);
                #endif

                // 8. Vyčkáme na uvolnění horního tlačítka!
                // (Uživatel ho před chvílí 1s držel pro uspání, takže pin 47 je v této chvíli stále LOW.
                // Kdybychom hned povolili wake-up na LOW úroveň, procesor by se v tu stejnou mikrosekundu okamžitě probudil!)
                Serial.println("[SYSTEM] Cekam na uvolneni tlacitka TOP...");
                unsigned long waitBtn = millis();
                #ifdef PIN_BTN1
                while (digitalRead(PIN_BTN1) == LOW && (millis() - waitBtn < 3000)) {
                    vTaskDelay(pdMS_TO_TICKS(40));
                }
                #endif
                vTaskDelay(pdMS_TO_TICKS(200)); // Debounce prodleva pro naprostý klid kontaktů

                // 8. Uvedeme přerušení gyroskopu LSM6DS3 do klidu:
                // Při mačkání tlačítka nebo držení kufru došlo k pohybu, takže pin INT1 (GPIO 45)
                // mohl sepnout do HIGH. Přečtením registru 0x1B (WAKE_UP_SRC) vyčistíme příznak a shodíme pin do LOW.
                #ifdef ENABLE_LSM6DS3
                Wire.beginTransmission(0x6B);
                Wire.write(0x1B);
                Wire.endTransmission(false);
                Wire.requestFrom((uint8_t)0x6B, (uint8_t)1);
                if (Wire.available()) Wire.read();

                Wire.beginTransmission(0x6A);
                Wire.write(0x1B);
                Wire.endTransmission(false);
                Wire.requestFrom((uint8_t)0x6A, (uint8_t)1);
                if (Wire.available()) Wire.read();

                #ifdef PIN_IMU_INT
                int gyroClearTries = 10;
                while (digitalRead(PIN_IMU_INT) == HIGH && gyroClearTries-- > 0) {
                    Wire.beginTransmission(0x6B);
                    Wire.write(0x1B);
                    Wire.endTransmission(false);
                    Wire.requestFrom((uint8_t)0x6B, (uint8_t)1);
                    if (Wire.available()) Wire.read();
                    vTaskDelay(pdMS_TO_TICKS(10));
                }
                g_imuHwInterruptFired = false;
                #endif
                #endif

                // 9. Počkáme na bezpečné pozastavení CSI/promiskuitního RX v Core 0 a vypneme Wi-Fi před spánkem
                #ifdef ENABLE_WIFI_WEB
                for (int w = 0; w < 30 && !globalState.isWifiSleepPaused(); w++) {
                    vTaskDelay(pdMS_TO_TICKS(10));
                }
                esp_wifi_set_csi(false);
                esp_wifi_set_promiscuous(false);
                esp_wifi_stop();
                vTaskDelay(pdMS_TO_TICKS(50));
                #endif

                // 10. Vyprázdníme sériové buffery
                Serial.println("[SYSTEM] Vstupuji do Light Sleep (probuzeni tuknutim prstem do kufru nebo stiskem tlacitka)...");
                Serial.flush();
                #ifdef ENABLE_UART_ESP
                    SerialESP.flush();
                #endif


                // Odeslání informace spodnímu panelu, že přecházíme do spánku
                TopToBottomPacket sleepPkt;
                memset(&sleepPkt, 0, sizeof(sleepPkt));
                sleepPkt.startByte = UART_FRAME_START_TOP_TO_BOTTOM; // 0xAA
                sleepPkt.currentMode = (uint8_t)MODE_SLEEP;
                sleepPkt.endByte = UART_FRAME_END; // 0xFE
                sleepPkt.checksum = calculateChecksum((const uint8_t*)&sleepPkt, sizeof(TopToBottomPacket) - 2);

                SerialESP.write((const uint8_t*)&sleepPkt, sizeof(TopToBottomPacket));
                SerialESP.flush(); // Počkáme, až všechny bajty fyzicky odejdou z TX pinu do drátu
                vTaskDelay(pdMS_TO_TICKS(150)); // Krátká pauza, aby to spodní panel stihl zpracovat

                while (SerialESP.available()) {
                    SerialESP.read();
                }

                // 11. Nastavení hardwarových zdrojů probuzení:
                // A) Horní tlačítko (stisk spojí na GND = LOW úroveň)
                #ifdef PIN_BTN1
                    gpio_wakeup_enable((gpio_num_t)PIN_BTN1, GPIO_INTR_LOW_LEVEL);
                #endif

                // B) Gyroskop LSM6DS3 (INT1 – puls HIGH při otřesu/ťuknutí prstem)
                #ifdef PIN_IMU_INT
                    gpio_wakeup_enable((gpio_num_t)PIN_IMU_INT, GPIO_INTR_HIGH_LEVEL);
                #endif

                // C) UART linka (RX) - probuzení od spodního panelu při stisku tlačítka dole
                #if defined(ENABLE_UART_ESP) && defined(UART_ESP_RX)
                if (digitalRead(UART_ESP_RX) == HIGH) {
                    gpio_wakeup_enable((gpio_num_t)UART_ESP_RX, GPIO_INTR_LOW_LEVEL);
                }
                #endif

                esp_sleep_enable_gpio_wakeup();

                // 12. VSTUP DO SKUTEČNÉHO LEHKÉHO SPÁNKU
                esp_light_sleep_start();

                // ===================================================
                // 13. PROBUZENÍ! (Kód pokračuje okamžitě zde)
                // ===================================================
                esp_sleep_wakeup_cause_t duvod = esp_sleep_get_wakeup_cause();

                // Okamžitě odečteme stav pinů a periferií PŘED jakýmikoliv prodlevami:
                #ifdef PIN_BTN1
                bool btn1Pressed = (digitalRead(PIN_BTN1) == LOW);
                #else
                bool btn1Pressed = false;
                #endif

                #ifdef PIN_IMU_INT
                bool imuPinActive = (digitalRead(PIN_IMU_INT) == HIGH);
                bool imuIsrFired = g_imuHwInterruptFired;
                // Přečteme registr WAKE_UP_SRC (0x1B) z gyroskopu LSM6DS3
                uint8_t lsmWakeSrc = 0;
                Wire.beginTransmission(0x6B);
                Wire.write(0x1B);
                Wire.endTransmission(false);
                Wire.requestFrom((uint8_t)0x6B, (uint8_t)1);
                if (Wire.available()) lsmWakeSrc = Wire.read();
                if (lsmWakeSrc == 0) {
                    Wire.beginTransmission(0x6A);
                    Wire.write(0x1B);
                    Wire.endTransmission(false);
                    Wire.requestFrom((uint8_t)0x6A, (uint8_t)1);
                    if (Wire.available()) lsmWakeSrc = Wire.read();
                }
                bool gyroWoke = imuIsrFired || imuPinActive || ((lsmWakeSrc & 0x0F) != 0);
                #else
                bool gyroWoke = false;
                uint8_t lsmWakeSrc = 0;
                bool imuIsrFired = false;
                bool imuPinActive = false;
                #endif

                #if defined(ENABLE_UART_ESP) && defined(UART_ESP_RX)
                bool uartActive = (digitalRead(UART_ESP_RX) == LOW) || (SerialESP.available() > 0);
                #else
                bool uartActive = false;
                #endif

                // Okamžitě deaktivujeme wake-up, aby se neopakovalo
                esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);
                #ifdef PIN_BTN1
                    gpio_wakeup_disable((gpio_num_t)PIN_BTN1);
                #endif
                #ifdef PIN_IMU_INT
                    gpio_wakeup_disable((gpio_num_t)PIN_IMU_INT);
                #endif
                #if defined(ENABLE_UART_ESP) && defined(UART_ESP_RX)
                    gpio_wakeup_disable((gpio_num_t)UART_ESP_RX);
                #endif

                #ifdef ENABLE_UART_ESP
                // Okamžitě pošleme probouzecí puls pro spodní panel (probudí ho na GPIO 16)
                SerialESP.write((uint8_t)0x00);
                SerialESP.flush();
                #endif

                // Pokud byl probuzen tlačítkem, počkáme na jeho uvolnění, aby neprokliklo v Menu
                #ifdef PIN_BTN1
                if (btn1Pressed) {
                    while (digitalRead(PIN_BTN1) == LOW) {
                        vTaskDelay(pdMS_TO_TICKS(20));
                    }
                    vTaskDelay(pdMS_TO_TICKS(50));
                }
                #endif

                // Znovu zapneme Wi-Fi
                #ifdef ENABLE_WIFI_WEB
                esp_wifi_start();
                #endif

                #if defined(PIN_TFT_LED) && (PIN_TFT_LED >= 0)
                    digitalWrite(PIN_TFT_LED, HIGH);
                #endif

                #ifdef ENABLE_BUZZER
                    sensorManager.restoreBuzzerAfterSleep();
                #endif

                #ifdef ENABLE_LCD1602
                    sensorManager.setLCDBacklight(true);
                #endif

                // Znovu rozsvítíme LED osvětlení barevného senzoru TCS34725
                #if defined(PIN_TCS_LED) && (PIN_TCS_LED >= 0)
                    sensorManager.setColorSensorLed(true);
                #endif

                sensorManager.setLeds(0,1,0);

                Serial.printf("\n[SYSTEM] Probudil jsem se z Light Sleep! (Duvod kod: %d) -> ", (int)duvod);
                if (gyroWoke) {
                    Serial.printf("PROBUZENO OTRESEM / TUKNUTIM DO GYROSKOPU! (src=0x%02X, isr=%d, pin=%d)\n",
                                  lsmWakeSrc, (int)imuIsrFired, (int)imuPinActive);
                } else if (uartActive || (!btn1Pressed && !gyroWoke)) {
                    Serial.printf("PROBUZENO ZE SPODNIHO PANELU (UART)! (dostupno bajtu: %d)\n",
                                  SerialESP.available());
                } else if (btn1Pressed) {
                    Serial.println("PROBUZENO STISKEM HORNIHO TLACITKA (GPIO 47)!");
                } else {
                    Serial.printf("PROBUZENO JINYM ZDROJEM: %d\n", (int)duvod);
                }

                // Krátká prodleva na stabilizaci po probuzení
                vTaskDelay(pdMS_TO_TICKS(100));

                // Vrátíme se do Hlavního Menu
                globalState.setMode(MODE_MAIN);
                break;
            }

            // =======================================================
        }

        // Čekáme 50 ms (kreslíme max 20 fps)
        vTaskDelay(pdMS_TO_TICKS(delay));
    }
}


// ---------------------------------------------------------
// Hlavní SETUP (pouze pro vytvoření vláken)
// ---------------------------------------------------------
void setup() {
    Serial.begin(115200);
    delay(1000);
    Serial.println("\n--- ESP-Demo-Box: Boot systemu ---");

    // Zde se zavolá setup všech modulů
    if (!initializeAllHardware()) {
        Serial.println("[VAROVANI] Nektery modul selhal, presto pokracuji ve startu systemu...");
    }

    loadHighScores();

    snake.reset();
    flappy.reset();

    // Vytváření úloh (Tasks) pro FreeRTOS.
    // Argumenty: Funkce, Název pro debug, Velikost paměti (Stack), Parametry, Priorita, Zvláštní Handle, ID Jádra

    xTaskCreatePinnedToCore(Task_WiFi_Web, "WiFi_Web", 8192, NULL, 1, NULL, 0); // Core 0
    xTaskCreatePinnedToCore(Task_Demo_Autopilot, "Demo_Autopilot", 4096, NULL, 1, NULL, 0); // Demo režim na Switch 1 (60 s / hry na 2x Game Over)
    
#ifdef ENABLE_UART_ESP
    xTaskCreatePinnedToCore(Task_UART, "UART_Top", 4096, NULL, 2, NULL, 0); // Core 0 (Reálná UART komunikace se spodním panelem)
#endif
    
    xTaskCreatePinnedToCore(Task_Display_UI, "Display_UI", 8192, NULL, 1, NULL, 1); // Core 1
    xTaskCreatePinnedToCore(Task_Sensors, "Sensors", 4096, NULL, 2, NULL, 1); // Core 1 (Priorita 2 pro presne casovani vzorkovani IMU)

    Serial.println("Vsechna vlakna spustena!");
}

// ---------------------------------------------------------
// Smyčka loop()
// ---------------------------------------------------------
void loop() {
    vTaskDelay(pdMS_TO_TICKS(1000));
}
