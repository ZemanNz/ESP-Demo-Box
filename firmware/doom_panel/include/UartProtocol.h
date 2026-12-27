#ifndef UART_PROTOCOL_H
#define UART_PROTOCOL_H

#include <Arduino.h>

// =============================================================================
//  DEFINICE MAGICKÝCH BAJTŮ PRO SYNCHRONIZACI RÁMCŮ (shodné s horni_panel / spodni_panel)
// =============================================================================
#define UART_FRAME_START_TOP_TO_BOTTOM    0xAA
#define UART_FRAME_START_BOTTOM_TO_TOP    0x55
#define UART_FRAME_END                    0xFE

// Kódy módů (shodné s AppMode ve spodni_panel/include/SystemState.h)
#define APP_MODE_MAIN                     0
#define APP_MODE_SERVOS                   6
#define APP_MODE_GAME_SNAKE               7

#pragma pack(push, 1)

struct TopToBottomPacket {
    uint8_t  startByte;              // 0xAA
    uint8_t  currentMode;            // AppMode
    bool     overrideAutonomy;       // true = horní panel plně zamkne serva/motor

    int16_t  targetSmartServoAngle;  // 0 až 240°
    uint8_t  targetServoAngle;       // 0 až 180°
    int8_t   targetContinuousServo;  // -100 až +100 %
    int16_t  targetMotorSpeed;       // 0 až 255 PWM

    uint32_t ledStrip[8];            // 24-bitové RGB barvy
    uint8_t  ledBrightness;          // 0 až 255

    char     oledLine1[17];
    char     oledLine2[17];

    uint8_t  checksum;               // XOR všech předchozích bajtů
    uint8_t  endByte;                // 0xFE
};

struct BottomToTopPacket {
    uint8_t  startByte;              // 0x55

    int16_t  joyX;                   // 0 až 4095
    int16_t  joyY;                   // 0 až 4095
    bool     joyBtn;                 // true = stisknuto

    bool     btnDown[5];             // 0=LEFT, 1=CENTER, 2=RIGHT, 3=UP, 4=DOWN

    int32_t  encoderPos;
    int16_t  encoderDelta;
    bool     encoderBtn;

    uint16_t potentiometer;          // 0 až 4095

    int16_t  currentSmartServoAngle;
    uint8_t  currentServoAngle;
    int8_t   currentContinuousServo;
    int16_t  currentMotorSpeed;

    uint32_t ledStrip[8];
    uint8_t  ledBrightness;

    bool     switch1;                // Autopilot
    bool     switch2;                // Chytré servo

    uint8_t  confirmedMode;          // Aktuální AppMode běžící na spodním panelu

    uint8_t  checksum;               // XOR všech předchozích bajtů
    uint8_t  endByte;                // 0xFE
};

#pragma pack(pop)

inline uint8_t calculateChecksum(const uint8_t *data, size_t length) {
    uint8_t crc = 0;
    for (size_t i = 0; i < length; i++) {
        crc ^= data[i];
    }
    return crc;
}

#endif // UART_PROTOCOL_H
