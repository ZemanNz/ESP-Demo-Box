#ifndef SYSTEM_STATE_H
#define SYSTEM_STATE_H

#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include "UartProtocol.h"

// ---------------------------------------------------------
// 1. Struktury pro data spodního panelu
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
#define MODE_SENSORS MODE_GYRO

struct BottomInputs {
    // Joystick
    int16_t  joyX;
    int16_t  joyY;
    bool     joyBtn;

    // 5x Tlačítka
    bool     btnDown[5];

    // Rotační enkodér
    int32_t  encoderPos;
    int16_t  encoderDelta;
    bool     encoderBtn;

    // Potenciometr
    uint16_t potentiometer;

    // Páčkové přepínače
    bool     switch1;
    bool     switch2;

    // Koncové spínače lineárního posuvu
    bool     limitMin;
    bool     limitMax;

    // Reálný stav/zpětná vazba z akčních členů
    int16_t  currentSmartServoAngle;
    uint8_t  currentServoAngle;
    int8_t   currentContinuousServo;
    int16_t  currentMotorSpeed;
};

struct BottomOutputs {
    uint8_t  currentMode;
    bool     overrideAutonomy;

    // Požadované stavy z horního panelu
    int16_t  targetSmartServoAngle;
    uint8_t  targetServoAngle;
    int8_t   targetContinuousServo;
    int16_t  targetMotorSpeed;

    // LED pásek
    uint32_t ledStrip[8];
    uint8_t  ledBrightness;

    // 0.96" OLED displej
    char     oledLine1[17];
    char     oledLine2[17];
};

// ---------------------------------------------------------
// 2. Hlavní sdílená třída (Globální stav spodního panelu)
// ---------------------------------------------------------
class SystemState {
private:
    AppMode       Mode;
    volatile uint8_t cachedMode;
    BottomInputs  inputs;
    BottomOutputs outputs;
    bool          needsTx;
    bool         needsUiUpdate;
    SemaphoreHandle_t stateMutex;

public:
    SystemState() {
        memset(&inputs, 0, sizeof(BottomInputs));
        memset(&outputs, 0, sizeof(BottomOutputs));
        outputs.targetServoAngle = 90;
        outputs.ledBrightness = 50;
        needsTx = true;
        needsUiUpdate = true;
        Mode = (AppMode)outputs.currentMode;
        cachedMode = outputs.currentMode;
        stateMutex = xSemaphoreCreateMutex();
    }

    AppMode getMode() {
        AppMode copy = (AppMode)cachedMode;
        if (xSemaphoreTake(stateMutex, pdMS_TO_TICKS(20)) == pdTRUE) {
            copy = Mode;
            cachedMode = (uint8_t)Mode;
            xSemaphoreGive(stateMutex);
        }
        return copy;
    }

    void setMode(AppMode m) {
        if (xSemaphoreTake(stateMutex, pdMS_TO_TICKS(20)) == pdTRUE) {
            Mode = m;
            cachedMode = (uint8_t)m;
            outputs.currentMode = (uint8_t)m;
            needsUiUpdate = true;
            needsTx = true;
            xSemaphoreGive(stateMutex);
        }
    }

    // -----------------------------------------------------
    // VSTUPY (Čtení a zápis ze senzorů do stavu)
    // -----------------------------------------------------
    void updateJoystick(int16_t x, int16_t y, bool btn) {
        if (xSemaphoreTake(stateMutex, (TickType_t)10) == pdTRUE) {
            if (abs(inputs.joyX - x) > 15 || abs(inputs.joyY - y) > 15 || inputs.joyBtn != btn) {
                inputs.joyX = x;
                inputs.joyY = y;
                inputs.joyBtn = btn;
                needsTx = true;
            }
            xSemaphoreGive(stateMutex);
        }
    }

    void updateButtons(const bool btns[5]) {
        if (xSemaphoreTake(stateMutex, (TickType_t)10) == pdTRUE) {
            bool changed = false;
            for (int i = 0; i < 5; i++) {
                if (inputs.btnDown[i] != btns[i]) {
                    inputs.btnDown[i] = btns[i];
                    changed = true;
                }
            }
            if (changed) needsTx = true;
            xSemaphoreGive(stateMutex);
        }
    }

    void updateButton(uint8_t index, bool pressed) {
        if (index >= 5) return;
        if (xSemaphoreTake(stateMutex, (TickType_t)10) == pdTRUE) {
            if (inputs.btnDown[index] != pressed) {
                inputs.btnDown[index] = pressed;
                needsTx = true;
            }
            xSemaphoreGive(stateMutex);
        }
    }

    void updateEncoder(int32_t pos, int16_t delta, bool btn) {
        if (xSemaphoreTake(stateMutex, (TickType_t)10) == pdTRUE) {
            if (inputs.encoderPos != pos || inputs.encoderBtn != btn || delta != 0) {
                inputs.encoderPos = pos;
                inputs.encoderDelta = delta;
                inputs.encoderBtn = btn;
                needsTx = true;
            }
            xSemaphoreGive(stateMutex);
        }
    }

    void updatePotentiometer(uint16_t val) {
        if (xSemaphoreTake(stateMutex, (TickType_t)10) == pdTRUE) {
            if (abs((int)inputs.potentiometer - (int)val) > 15) {
                inputs.potentiometer = val;
                needsTx = true;
            }
            xSemaphoreGive(stateMutex);
        }
    }

    void updateSwitches(bool s1, bool s2) {
        if (xSemaphoreTake(stateMutex, (TickType_t)10) == pdTRUE) {
            if (inputs.switch1 != s1 || inputs.switch2 != s2) {
                inputs.switch1 = s1;
                inputs.switch2 = s2;
                needsTx = true;
            }
            xSemaphoreGive(stateMutex);
        }
    }

    void updateLimitSwitches(bool lMin, bool lMax) {
        if (xSemaphoreTake(stateMutex, (TickType_t)10) == pdTRUE) {
            if (inputs.limitMin != lMin || inputs.limitMax != lMax) {
                inputs.limitMin = lMin;
                inputs.limitMax = lMax;
                needsTx = true;
            }
            xSemaphoreGive(stateMutex);
        }
    }

    void updateActuatorFeedback(int16_t smartAngle, uint8_t servoAngle, int8_t contSpeed, int16_t motorSpd, uint32_t ledStrip[8] = nullptr, uint8_t ledBrightness = 0) {
        if (xSemaphoreTake(stateMutex, pdMS_TO_TICKS(20)) == pdTRUE) {
            if (inputs.currentSmartServoAngle != smartAngle ||
                inputs.currentServoAngle != servoAngle ||
                inputs.currentContinuousServo != contSpeed ||
                inputs.currentMotorSpeed != motorSpd) {
                inputs.currentSmartServoAngle = smartAngle;
                inputs.currentServoAngle = servoAngle;
                inputs.currentContinuousServo = contSpeed;
                inputs.currentMotorSpeed = motorSpd;
                needsTx = true;
            }

            xSemaphoreGive(stateMutex);
        }
    }

    BottomInputs getInputs() {
        BottomInputs copy{};
        if (xSemaphoreTake(stateMutex, pdMS_TO_TICKS(20)) == pdTRUE) {
            copy = inputs;
            xSemaphoreGive(stateMutex);
        }
        return copy;
    }

    bool popNeedsTx() {
        bool res = false;
        if (xSemaphoreTake(stateMutex, (TickType_t)10) == pdTRUE) {
            res = needsTx;
            needsTx = false;
            xSemaphoreGive(stateMutex);
        }
        return res;
    }

    bool popNeedsUiUpdate() {
        bool res = false;
        if (xSemaphoreTake(stateMutex, (TickType_t)10) == pdTRUE) {
            res = needsUiUpdate;
            needsUiUpdate = false;
            xSemaphoreGive(stateMutex);
        }
        return res;
    }

    // -----------------------------------------------------
    // VÝSTUPY (Příkazy z UARTu od horního panelu)
    // -----------------------------------------------------
    void applyTopPacket(const TopToBottomPacket& packet) {
        if (xSemaphoreTake(stateMutex, pdMS_TO_TICKS(20)) == pdTRUE) {
            if (outputs.currentMode != packet.currentMode || (uint8_t)Mode != packet.currentMode) {
                Mode = (AppMode)packet.currentMode;
                cachedMode = packet.currentMode;
                needsUiUpdate = true;
            }
            outputs.currentMode = packet.currentMode;
            outputs.overrideAutonomy = packet.overrideAutonomy;
            outputs.targetSmartServoAngle = packet.targetSmartServoAngle;
            outputs.targetServoAngle = packet.targetServoAngle;
            outputs.targetContinuousServo = packet.targetContinuousServo;
            outputs.targetMotorSpeed = packet.targetMotorSpeed;

            for (int i = 0; i < 8; i++) {
                outputs.ledStrip[i] = packet.ledStrip[i];
            }
            outputs.ledBrightness = packet.ledBrightness;

            strncpy(outputs.oledLine1, packet.oledLine1, 16);
            outputs.oledLine1[16] = '\0';
            strncpy(outputs.oledLine2, packet.oledLine2, 16);
            outputs.oledLine2[16] = '\0';

            xSemaphoreGive(stateMutex);
        }
    }

    BottomOutputs getOutputs() {
        BottomOutputs copy{};
        if (xSemaphoreTake(stateMutex, pdMS_TO_TICKS(20)) == pdTRUE) {
            copy = outputs;
            xSemaphoreGive(stateMutex);
        }
        return copy;
    }
};

extern SystemState globalState;

#endif // SYSTEM_STATE_H
