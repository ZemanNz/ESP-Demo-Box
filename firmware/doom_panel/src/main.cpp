/**
 * @file main.cpp
 * @brief ESP-Demo-Box DOOM Panel (ota_1) — Fáze 5: Celoobrazovkový 320x240 DMA DOOM
 *        (bez lišt, 60 MHz SPI, 4:3 škálování 200->240), plynulý analogový joystick,
 *        INFO krátký stisk = ESC (Menu/Zpět) | podržení 1s = Návrat do Demo-Boxu.
 */

#include <Arduino.h>
#include <math.h>
#include <esp_ota_ops.h>
#include <esp_partition.h>
#include <esp_heap_caps.h>
#include <esp_system.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include "panel_config.h"
#include "UartProtocol.h"
#include "DoomDisplay.h"
#include "DoomPeripherals.h"
#include "DoomWadStore.h"

// C rozhraní doomgeneric + náš C můstek
extern "C" {
#include "doom/doomgeneric.h"
#include "doom/doomkeys.h"

typedef struct {
    int in_level;
    int in_intermission;
    int menu_active;
    int health;
    int armor;
    int ammo;
    int weapon;
} doom_hud_state_t;

void doom_esp_get_hud_state(doom_hud_state_t *out);
int  doom_esp_sync_palette_swap565(uint16_t *out_lut_256);
}

// =============================================================================
//  KONSTANTY PRO CELOOBRAZOVKOVÝ 320x240 DMA RENDERING A OVLÁDÁNÍ
// =============================================================================
static constexpr int      kDoomW             = 320;
static constexpr int      kDoomH             = 200;
static constexpr int      kSrcStripRows      = 20;   // 20 vstupních řádků (4 x 5)
static constexpr int      kDstStripRows      = 24;   // 24 výstupních řádků (4 x 6 -> 10 x 24 = 240 px!)

// Kalibrace plynulého analogového joysticku
static constexpr int      kJoyCenter         = 2048;
static constexpr int      kJoyDeadzone       = 460;  // Mrtvá zóna kolem středu
static constexpr int      kJoyMenuLow        = 1250; // Práh pro krokování v menu
static constexpr int      kJoyMenuHigh       = 2850;
static constexpr float    kMaxAnalogForward  = 21.0f;  // Klidná, přesná chůze (orig. chůze=25, běh=50)
static constexpr float    kMaxAnalogTurn     = 520.0f; // Plynulé míření (orig. chůze=640, běh=1280)

// Tlačítko INFO: krátký stisk (< 350 ms) = ESC (Menu / Zpět), dlouhý stisk (1000 ms) = Exit
static constexpr uint32_t kInfoShortTapMaxMs = 350;
static constexpr uint32_t kInfoExitHoldMs    = 1000;

// =============================================================================
//  GLOBÁLNÍ INSTANCE
// =============================================================================
static DoomLGFX        g_tft;
static DoomPeripherals g_periph;
static HardwareSerial  g_serialBottom(1);

// Dvojitý DMA pruhový buffer v rychlé interní SRAM (320 x 24 x 2 B = 15 360 B každý)
static uint16_t*       g_dmaStrip[2]     = {nullptr, nullptr};
static uint16_t        g_lutSwap565[256] = {0};

// Synchronizace mezi Core 0 (UART/Periferie/Vstupy) a Core 1 (DOOM + SPI DMA)
static portMUX_TYPE    g_keyMux          = portMUX_INITIALIZER_UNLOCKED;
static volatile bool   g_exitRequested   = false;
static volatile float  g_exitProgress    = 0.0f;
static volatile float  g_currentFps      = 0.0f;
static volatile bool   g_doomStarted     = false;

// Plynulé analogové hodnoty a přepínání zbraní pro G_BuildTiccmd() v g_game.c
static volatile int    g_analogForward     = 0;
static volatile int    g_analogTurn        = 0;
static volatile int    g_pendingWeaponStep = 0;

// =============================================================================
//  KRUHOVÁ FRONTA KLÁVES PRO DG_GetKey()
// =============================================================================
struct KeyEvent {
    uint8_t pressed;
    uint8_t key;
};

static constexpr size_t kKeyQueueSize = 64;
static KeyEvent         g_keyQueue[kKeyQueueSize];
static volatile size_t  g_keyHead = 0;
static volatile size_t  g_keyTail = 0;

static void pushKeyEvent(bool pressed, uint8_t key) {
    portENTER_CRITICAL(&g_keyMux);
    size_t next = (g_keyHead + 1) % kKeyQueueSize;
    if (next != g_keyTail) {
        g_keyQueue[g_keyHead].pressed = pressed ? 1 : 0;
        g_keyQueue[g_keyHead].key     = key;
        g_keyHead                     = next;
    }
    portEXIT_CRITICAL(&g_keyMux);
}

static void pushKeyPulse(uint8_t key) {
    pushKeyEvent(true, key);
    pushKeyEvent(false, key);
}

// =============================================================================
//  STAV UART A ZAMČENÍ SERV SPODNÍHO PANELU (Core 0)
// =============================================================================
static BottomToTopPacket g_rxPacket       = {};
static bool              g_rxValid        = false;
static bool              g_servosLocked   = false;
static uint8_t           g_lockedClassic  = 90;
static int16_t           g_lockedSmart    = SMART_SERVO_MIN_DEG;
static uint32_t          g_lastTxMs       = 0;

struct VirtualKeyState {
    bool up      = false;
    bool down    = false;
    bool left    = false;
    bool right   = false;
    bool fire    = false;
    bool use     = false;
    bool strafeL = false;
    bool strafeR = false;
    bool enter   = false;
    bool back    = false;
    bool escape  = false;
    bool mapTab  = false;
};

static VirtualKeyState g_vk;
static bool            g_encInitialized = false;
static int32_t         g_lastEncPos     = 0;
static uint32_t        g_lastWpnSwitchMs = 0;

static void updateHeldKey(bool& stateSlot, bool nowHeld, uint8_t doomKey) {
    if (nowHeld != stateSlot) {
        stateSlot = nowHeld;
        pushKeyEvent(nowHeld, doomKey);
    }
}

// Výpočet plynulé nelineární křivky joysticku (-1.0 .. +1.0)
static float computeAnalogAxis(int rawVal) {
    int delta = rawVal - kJoyCenter;
    int absD  = abs(delta);
    if (absD <= kJoyDeadzone) {
        return 0.0f;
    }
    float norm = (float)(absD - kJoyDeadzone) / (float)(2048 - kJoyDeadzone);
    if (norm > 1.0f) norm = 1.0f;
    // Jemná křivka: kolem středu velmi přesná pro míření, ke kraji plynule zrychlí
    float curved = 0.30f * norm + 0.70f * norm * norm;
    return (delta < 0) ? -curved : curved;
}

// =============================================================================
//  1. FAIL-SAFE DUAL-BOOT (OKAMŽITĚ NASTAVIT BOOT ZPĚT NA ota_0)
// =============================================================================
static void setFailSafeBootToOta0() {
    const esp_partition_t* ota0 = esp_partition_find_first(
        ESP_PARTITION_TYPE_APP,
        ESP_PARTITION_SUBTYPE_APP_OTA_0,
        nullptr
    );
    if (ota0 != nullptr) {
        esp_err_t err = esp_ota_set_boot_partition(ota0);
        Serial.printf("[BOOT] Fail-Safe boot -> ota_0: %s\n", esp_err_to_name(err));
    }
}

// =============================================================================
//  2. ČISTÝ NÁVRAT DO ESP-DEMO-BOXU (VOLAT Z CORE 1 / VLASTNÍKA SPI)
// =============================================================================
static void performCleanExitToDemoBox(const char* title, const char* detail = nullptr) {
    g_tft.waitDMA();
    g_periph.beep(580, 90, 50);
    delay(110);
    g_periph.shutdown();

    g_tft.fillScreen(TFT_BLACK);
    g_tft.fillRect(0, 86, 320, 68, 0x8000);
    g_tft.drawFastHLine(0, 86, 320, TFT_RED);
    g_tft.drawFastHLine(0, 154, 320, TFT_RED);
    g_tft.setTextDatum(middle_center);
    g_tft.setTextColor(TFT_YELLOW, 0x8000);
    g_tft.setTextSize(2);
    g_tft.drawString(title ? title : "NAVRAT DO DEMO-BOXU", 160, detail ? 110 : 120);
    if (detail) {
        g_tft.setTextColor(TFT_WHITE, 0x8000);
        g_tft.setTextSize(1);
        g_tft.drawString(detail, 160, 136);
    }

    setFailSafeBootToOta0();
    Serial.flush();
    delay(detail ? 1800 : 250);
    esp_restart();
}

// =============================================================================
//  3. UART KOMUNIKACE + MAPOVÁNÍ OVLÁDÁNÍ DOOMU (Core 0)
// =============================================================================
static void pollBottomUart() {
    while (g_serialBottom.available() >= (int)sizeof(BottomToTopPacket)) {
        if (g_serialBottom.peek() != UART_FRAME_START_BOTTOM_TO_TOP) {
            g_serialBottom.read();
            continue;
        }

        BottomToTopPacket pkt;
        g_serialBottom.readBytes(reinterpret_cast<uint8_t*>(&pkt), sizeof(pkt));

        uint8_t crc = calculateChecksum(reinterpret_cast<const uint8_t*>(&pkt), sizeof(pkt) - 2);
        if (pkt.endByte == UART_FRAME_END && pkt.checksum == crc) {
            g_rxPacket = pkt;
            g_rxValid  = true;

            if (!g_servosLocked) {
                int pot = constrain((int)pkt.potentiometer, 0, 4095);
                g_lockedClassic = static_cast<uint8_t>(map(pot, 0, 4095, 172, 0));
                g_lockedSmart   = pkt.switch2 ? SMART_SERVO_MAX_DEG : SMART_SERVO_MIN_DEG;
                g_servosLocked  = true;
                Serial.printf("[UART] Serva zamcena na miste: Classic=%u deg, Smart=%d deg, Cont=0\n",
                              g_lockedClassic, g_lockedSmart);
            }
        }
    }
}

static void sendLockPacketToBottom() {
    if (!g_servosLocked) return;

    uint32_t now = millis();
    if (now - g_lastTxMs < 150) return;
    g_lastTxMs = now;

    TopToBottomPacket tx = {};
    tx.startByte             = UART_FRAME_START_TOP_TO_BOTTOM;
    tx.currentMode           = APP_MODE_MAIN;
    tx.overrideAutonomy      = true;
    tx.targetServoAngle      = g_lockedClassic;
    tx.targetSmartServoAngle = g_lockedSmart;
    tx.targetContinuousServo = 0;
    tx.targetMotorSpeed      = 0;

    for (int i = 0; i < 8; i++) tx.ledStrip[i] = 0xAA0000;
    tx.ledBrightness = 20;
    strncpy(tx.oledLine1, "DOOM  ESP32-S3", 16);
    strncpy(tx.oledLine2, "INFO = EXIT", 16);

    tx.checksum = calculateChecksum(reinterpret_cast<const uint8_t*>(&tx), sizeof(tx) - 2);
    tx.endByte  = UART_FRAME_END;

    g_serialBottom.write(reinterpret_cast<const uint8_t*>(&tx), sizeof(tx));
}

enum class DoomInputMode {
    TitleDemo,
    Menu,
    Intermission,
    Gameplay
};

static void mapInputsToDoomKeys(DoomInputMode mode) {
    if (!g_rxValid) return;

    const bool bLeft   = g_rxPacket.btnDown[BTN_DOWN_LEFT];
    const bool bCenter = g_rxPacket.btnDown[BTN_DOWN_CENTER];
    const bool bRight  = g_rxPacket.btnDown[BTN_DOWN_RIGHT];
    const bool bUp     = g_rxPacket.btnDown[BTN_DOWN_UP];
    const bool bDown   = g_rxPacket.btnDown[BTN_DOWN_DOWN];
    const bool bJoy    = g_rxPacket.joyBtn;

    if (mode == DoomInputMode::Menu) {
        // V OTEVŘENÉM MENU:
        // Joystick nebo D-Pad = pohyb v menu & posuvníky
        // CENTER = ENTER (potvrdit položku / potvrdit Y/N dialog!)
        // JOY_BTN = BACKSPACE (krok zpět v podmenu / odmítnout Y/N / zavřít hlavní menu!)
        g_analogForward = 0;
        g_analogTurn    = 0;

        const bool joyUp    = (g_rxPacket.joyY < kJoyMenuLow);
        const bool joyDown  = (g_rxPacket.joyY > kJoyMenuHigh);
        const bool joyLeft  = (g_rxPacket.joyX < kJoyMenuLow);
        const bool joyRight = (g_rxPacket.joyX > kJoyMenuHigh);

        updateHeldKey(g_vk.up,      joyUp   || bUp,     KEY_UPARROW);
        updateHeldKey(g_vk.down,    joyDown || bDown,   KEY_DOWNARROW);
        updateHeldKey(g_vk.left,    joyLeft || bLeft,   KEY_LEFTARROW);
        updateHeldKey(g_vk.right,   joyRight || bRight, KEY_RIGHTARROW);
        updateHeldKey(g_vk.enter,   bCenter,            KEY_ENTER);
        updateHeldKey(g_vk.back,    bJoy,               KEY_BACKSPACE);
        updateHeldKey(g_vk.escape,  false,              KEY_ESCAPE);

        updateHeldKey(g_vk.fire,    false, KEY_FIRE);
        updateHeldKey(g_vk.use,     false, KEY_USE);
        updateHeldKey(g_vk.strafeL, false, KEY_STRAFE_L);
        updateHeldKey(g_vk.strafeR, false, KEY_STRAFE_R);
        updateHeldKey(g_vk.mapTab,  false, KEY_TAB);
    } else if (mode == DoomInputMode::Intermission) {
        // MEZILEVELOVÁ OBRAZOVKA (statistiky KILLS/ITEMS/SECRET + vstup do dalšího levelu):
        // WI_checkForAccelerate() čeká na BT_USE nebo BT_ATTACK!
        // Takže MID / UP / JOY_BTN okamžitě posune do další úrovně!
        g_analogForward = 0;
        g_analogTurn    = 0;

        updateHeldKey(g_vk.use,     bCenter || bUp || bJoy, KEY_USE);
        updateHeldKey(g_vk.fire,    bCenter || bJoy,        KEY_FIRE);
        updateHeldKey(g_vk.up,      false, KEY_UPARROW);
        updateHeldKey(g_vk.down,    false, KEY_DOWNARROW);
        updateHeldKey(g_vk.left,    false, KEY_LEFTARROW);
        updateHeldKey(g_vk.right,   false, KEY_RIGHTARROW);
        updateHeldKey(g_vk.enter,   false, KEY_ENTER);
        updateHeldKey(g_vk.back,    false, KEY_BACKSPACE);
        updateHeldKey(g_vk.escape,  false, KEY_ESCAPE);
        updateHeldKey(g_vk.strafeL, false, KEY_STRAFE_L);
        updateHeldKey(g_vk.strafeR, false, KEY_STRAFE_R);
        updateHeldKey(g_vk.mapTab,  false, KEY_TAB);
    } else if (mode == DoomInputMode::TitleDemo) {
        // TITULNÍ OBRAZOVKA / ÚVODNÍ DEMO (menu ještě není otevřené):
        // Stisk MID nebo JOY_BTN okamžitě otevře hlavní DOOM menu (ESC)!
        g_analogForward = 0;
        g_analogTurn    = 0;

        updateHeldKey(g_vk.escape,  bCenter || bJoy, KEY_ESCAPE);
        updateHeldKey(g_vk.up,      false, KEY_UPARROW);
        updateHeldKey(g_vk.down,    false, KEY_DOWNARROW);
        updateHeldKey(g_vk.left,    false, KEY_LEFTARROW);
        updateHeldKey(g_vk.right,   false, KEY_RIGHTARROW);
        updateHeldKey(g_vk.enter,   false, KEY_ENTER);
        updateHeldKey(g_vk.back,    false, KEY_BACKSPACE);
        updateHeldKey(g_vk.fire,    false, KEY_FIRE);
        updateHeldKey(g_vk.use,     false, KEY_USE);
        updateHeldKey(g_vk.strafeL, false, KEY_STRAFE_L);
        updateHeldKey(g_vk.strafeR, false, KEY_STRAFE_R);
        updateHeldKey(g_vk.mapTab,  false, KEY_TAB);
    } else {
        // BĚHEM HRANÍ (GS_LEVEL):
        // Plynulý analogový joystick (Y < střed = vpřed, X < střed = otáčení vlevo)
        float axisY = computeAnalogAxis(g_rxPacket.joyY);
        float axisX = computeAnalogAxis(g_rxPacket.joyX);

        g_analogForward = (int)lroundf(-axisY * kMaxAnalogForward);
        g_analogTurn    = (int)lroundf(-axisX * kMaxAnalogTurn);

        updateHeldKey(g_vk.up,      false, KEY_UPARROW);
        updateHeldKey(g_vk.down,    false, KEY_DOWNARROW);
        updateHeldKey(g_vk.left,    false, KEY_LEFTARROW);
        updateHeldKey(g_vk.right,   false, KEY_RIGHTARROW);
        updateHeldKey(g_vk.enter,   false, KEY_ENTER);
        updateHeldKey(g_vk.back,    false, KEY_BACKSPACE);
        updateHeldKey(g_vk.escape,  false, KEY_ESCAPE);

        // 5 tlačítek + stisk joysticku:
        // CENTER nebo JOY_BTN = Střelba | UP = Dveře/Spínače (USE) / Oživení po smrti
        // LEFT/RIGHT = Úkrok do strany  | DOWN = Automapa (TAB)
        updateHeldKey(g_vk.fire,    bCenter || bJoy, KEY_FIRE);
        updateHeldKey(g_vk.use,     bUp,             KEY_USE);
        updateHeldKey(g_vk.strafeL, bLeft,           KEY_STRAFE_L);
        updateHeldKey(g_vk.strafeR, bRight,          KEY_STRAFE_R);
        updateHeldKey(g_vk.mapTab,  bDown,           KEY_TAB);

        // Otáčení enkodéru -> přepnutí na další / předchozí dostupnou zbraň (G_NextWeapon)
        if (!g_encInitialized) {
            g_lastEncPos     = g_rxPacket.encoderPos;
            g_encInitialized = true;
        } else if (g_rxPacket.encoderPos != g_lastEncPos) {
            int32_t diff = g_rxPacket.encoderPos - g_lastEncPos;
            g_lastEncPos = g_rxPacket.encoderPos;
            uint32_t now = millis();
            if (now - g_lastWpnSwitchMs >= 160) {
                g_lastWpnSwitchMs = now;
                portENTER_CRITICAL(&g_keyMux);
                g_pendingWeaponStep = (diff > 0) ? 1 : -1;
                portEXIT_CRITICAL(&g_keyMux);
                g_periph.beep(900, 15, 25);
            }
        }
    }
}

// =============================================================================
//  4. CORE 0 TASK: UART, ZAMČENÍ SERV, PERIFERIE A INFO (ESC / STOPKA)
// =============================================================================
static void Task_ControlAndPeriph(void* /*pvParameters*/) {
    uint32_t      infoStartMs = 0;
    bool          infoWasDown = false;
    uint32_t      lastHudPoll = 0;
    DoomInputMode inputMode   = DoomInputMode::TitleDemo;

    for (;;) {
        pollBottomUart();
        sendLockPacketToBottom();

        // Tlačítko INFO (GPIO 47, Active LOW):
        // - Krátké ťuknutí (< 350 ms):
        //     * v menu   -> BACKSPACE (krok zpět / zrušit dialog / zavřít hlavní menu)
        //     * mimo menu -> ESC (otevřít hlavní DOOM menu)
        // - Podržení 1,0 s -> STOPKA (návrat do ESP-Demo-Boxu)
        bool infoDown = (digitalRead(PIN_BTN_INFO) == LOW);
        if (infoDown) {
            if (!infoWasDown) {
                infoStartMs = millis();
                infoWasDown = true;
            }
            uint32_t held = millis() - infoStartMs;
            if (held >= kInfoExitHoldMs) {
                g_exitProgress  = 1.0f;
                g_exitRequested = true;
            } else if (held >= 250) {
                g_exitProgress = (float)(held - 250) / (float)(kInfoExitHoldMs - 250);
            } else {
                g_exitProgress = 0.0f;
            }
        } else {
            if (infoWasDown) {
                uint32_t held = millis() - infoStartMs;
                if (held >= 25 && held <= kInfoShortTapMaxMs) {
                    pushKeyPulse(inputMode == DoomInputMode::Menu ? KEY_BACKSPACE : KEY_ESCAPE);
                    g_periph.beep(620, 20, 30);
                }
            }
            infoWasDown    = false;
            infoStartMs    = 0;
            g_exitProgress = 0.0f;
        }

        // Čtení živého stavu DOOMu pro horní periferie a kontext ovládání (každých 50 ms)
        uint32_t now = millis();
        if (g_doomStarted && (now - lastHudPoll >= 50)) {
            lastHudPoll = now;
            doom_hud_state_t hud = {};
            doom_esp_get_hud_state(&hud);

            if (hud.menu_active) {
                inputMode = DoomInputMode::Menu;
            } else if (hud.in_intermission) {
                inputMode = DoomInputMode::Intermission;
            } else if (hud.in_level) {
                inputMode = DoomInputMode::Gameplay;
            } else {
                inputMode = DoomInputMode::TitleDemo;
            }

            g_periph.updateDoomTelemetry(hud.in_level != 0, hud.health, hud.armor, hud.ammo, g_currentFps);
        }

        mapInputsToDoomKeys(inputMode);
        g_periph.update();

        vTaskDelay(pdMS_TO_TICKS(5));
    }
}

// =============================================================================
//  5. IMPLEMENTACE CALLBACKŮ DOOMGENERIC + ANALOGOVÝ POHYB (Core 1)
// =============================================================================
extern "C" {

void doom_esp_get_analog_move(int* out_forward, int* out_angleturn) {
    if (out_forward)   *out_forward   = g_analogForward;
    if (out_angleturn) *out_angleturn = g_analogTurn;
}

int doom_esp_consume_weapon_step(void) {
    int step = 0;
    portENTER_CRITICAL(&g_keyMux);
    step                = g_pendingWeaponStep;
    g_pendingWeaponStep = 0;
    portEXIT_CRITICAL(&g_keyMux);
    return step;
}

void DG_Init(void) {
    Serial.println("[DOOM] DG_Init() -> celoobrazovkovy 320x240 DMA (2 x 15 KB SRAM)...");
    for (int i = 0; i < 2; i++) {
        if (!g_dmaStrip[i]) {
            g_dmaStrip[i] = static_cast<uint16_t*>(
                heap_caps_malloc(kDoomW * kDstStripRows * sizeof(uint16_t), MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL)
            );
        }
    }

    if (!g_dmaStrip[0] || !g_dmaStrip[1]) {
        Serial.println("[DOOM] CHYBA: Nepodarilo se alokovat DMA buffery v SRAM!");
    }

    g_tft.fillScreen(TFT_BLACK);
}

void DG_DrawFrame(void) {
    static uint32_t frameCounter    = 0;
    static uint32_t fpsWindowStart  = 0;
    static uint32_t lastSerialLogMs = 0;

    if (g_exitRequested) {
        performCleanExitToDemoBox("NAVRAT DO DEMO-BOXU");
    }

    if (!DG_ScreenBuffer || !g_dmaStrip[0] || !g_dmaStrip[1]) {
        return;
    }

    // 1. Přepočet 256-položkové byte-swapped RGB565 LUT jen při změně palety
    doom_esp_sync_palette_swap565(g_lutSwap565);

    // 2. Celoobrazovkový 320x240 DMA přenos (10 pruhů: 20 vstupních řádků -> 24 výstupních)
    //    Každých 5 vstupních řádků DOOMu vytvoří 6 výstupních řádků (autentický poměr 4:3)
    const uint8_t* srcBase = reinterpret_cast<const uint8_t*>(DG_ScreenBuffer);
    const float    exitProg = g_exitProgress;
    int bufIdx = 0;

    g_tft.startWrite();
    for (int block = 0; block < 10; block++) {
        uint16_t* dst    = g_dmaStrip[bufIdx];
        int       srcRow = block * kSrcStripRows;
        int       dstRow = 0;

        for (int g = 0; g < 4; g++) {
            // 5 vstupních řádků -> přelož přes LUT do 5 výstupních řádků
            for (int r = 0; r < 5; r++) {
                const uint8_t* s = srcBase + (srcRow + r) * kDoomW;
                uint16_t*      d = dst + dstRow * kDoomW;
                for (int x = 0; x < kDoomW; x += 4) {
                    d[x]     = g_lutSwap565[s[x]];
                    d[x + 1] = g_lutSwap565[s[x + 1]];
                    d[x + 2] = g_lutSwap565[s[x + 2]];
                    d[x + 3] = g_lutSwap565[s[x + 3]];
                }
                dstRow++;
            }
            // 6. výstupní řádek = rychlá SRAM kopie předchozího řádku (640 B)
            memcpy(dst + dstRow * kDoomW, dst + (dstRow - 1) * kDoomW, kDoomW * sizeof(uint16_t));
            dstRow++;
            srcRow += 5;
        }

        // Tenký 6px červený proužek na samém spodku obrazovky JEN při držení tlačítka INFO
        if (block == 9 && exitProg > 0.01f) {
            int barW = (int)(kDoomW * constrain(exitProg, 0.0f, 1.0f));
            constexpr uint16_t kRedSwap  = 0x00F8; // RGB565 0xF800 byte-swapped
            constexpr uint16_t kDarkSwap = 0x0020;
            for (int r = kDstStripRows - 6; r < kDstStripRows; r++) {
                uint16_t* d = dst + r * kDoomW;
                for (int x = 0; x < kDoomW; x++) {
                    d[x] = (x < barW) ? kRedSwap : kDarkSwap;
                }
            }
        }

        // Asynchronní DMA přenos 320x24 na displej (zatímco SPI vysílá, CPU skládá další pruh)
        g_tft.pushImageDMA(0, block * kDstStripRows, kDoomW, kDstStripRows,
                           reinterpret_cast<const lgfx::swap565_t*>(dst));
        bufIdx ^= 1;
    }
    g_tft.waitDMA();
    g_tft.endWrite();

    // 3. Měření reálných FPS (vypisuje se na horní LCD 1602 + Serial každých 5 s)
    uint32_t now = millis();
    if (fpsWindowStart == 0) fpsWindowStart = now;
    frameCounter++;
    uint32_t elapsed = now - fpsWindowStart;
    if (elapsed >= 500) {
        g_currentFps   = (frameCounter * 1000.0f) / (float)elapsed;
        frameCounter   = 0;
        fpsWindowStart = now;
    }

    if (now - lastSerialLogMs >= 5000) {
        lastSerialLogMs = now;
        Serial.printf("[PERF] Fullscreen 320x240 @ 60MHz | FPS: %.1f | SRAM: %u KB | PSRAM: %u KB\n",
                      g_currentFps,
                      (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
                      (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
    }
}

void DG_SleepMs(uint32_t ms) {
    if (g_exitRequested) {
        performCleanExitToDemoBox("NAVRAT DO DEMO-BOXU");
    }
    if (ms == 0) {
        taskYIELD();
    } else {
        vTaskDelay(pdMS_TO_TICKS(ms));
    }
}

uint32_t DG_GetTicksMs(void) {
    return millis();
}

int DG_GetKey(int* pressed, unsigned char* doomKey) {
    int hasKey = 0;
    portENTER_CRITICAL(&g_keyMux);
    if (g_keyHead != g_keyTail) {
        *pressed  = g_keyQueue[g_keyTail].pressed;
        *doomKey  = g_keyQueue[g_keyTail].key;
        g_keyTail = (g_keyTail + 1) % kKeyQueueSize;
        hasKey    = 1;
    }
    portEXIT_CRITICAL(&g_keyMux);
    return hasKey;
}

void DG_SetWindowTitle(const char* title) {
    if (title) {
        Serial.printf("[DOOM] Title: %s\n", title);
    }
}

void doom_esp_on_quit(void) {
    Serial.println("[DOOM] I_Quit() -> vracim se do ESP-Demo-Boxu!");
    performCleanExitToDemoBox("UKONCENI DOOMU");
}

void doom_esp_on_fatal_error(const char* msg) {
    Serial.printf("[DOOM] FATAL I_Error: %s\n", msg ? msg : "(null)");
    performCleanExitToDemoBox("CHYBA DOOMU!", msg ? msg : "Neznama chyba");
}

} // extern "C"

// =============================================================================
//  6. CORE 1 TASK: SAMOTNÝ DOOM ENGINE (32 KB STACK)
// =============================================================================
static void Task_Doom(void* /*pvParameters*/) {
    Serial.printf("[DOOM] Task_Doom startuje na Core %d (PSRAM: %u KB, SRAM: %u KB)\n",
                  xPortGetCoreID(),
                  (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024),
                  (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024));

    char arg0[] = "doom";
    char arg1[] = "-iwad";
    char arg2[] = "doom1.wad";
    char* argv[] = {arg0, arg1, arg2};

    g_doomStarted = true;
    doomgeneric_Create(3, argv);

    for (;;) {
        if (g_exitRequested) {
            performCleanExitToDemoBox("NAVRAT DO DEMO-BOXU");
        }
        doomgeneric_Tick();
    }
}

// =============================================================================
//  SETUP & LOOP
// =============================================================================
void setup() {
    // 1. ABSOLUTNÍ PRIORITA: Ztišit bzučák + Fail-Safe boot zpět na ota_0!
    g_periph.silenceBuzzerImmediate();
    pinMode(PIN_BTN_INFO, INPUT_PULLUP);

    Serial.begin(115200);
    delay(60);
    Serial.println("\n=============================================");
    Serial.println("  ESP-DEMO-BOX: DOOM ESP32-S3 (FAZE 5 FULL)  ");
    Serial.println("=============================================");

    setFailSafeBootToOta0();

    // 2. Horní periferie (WS2812B, LCD 1602, 7-segment, bzučák)
    g_periph.begin();
    g_periph.set7Segment(666);
    g_periph.setLcdText("DOOM  NACITAM...", "INFO=ESC / 1s=EX");
    g_periph.beep(440, 55, 45);

    // 3. Displej ST7789 (DMA 60 MHz, rotace 3 = správně na šířku)
    g_tft.init();
    g_tft.setRotation(3);
    g_tft.fillScreen(TFT_BLACK);
    g_tft.setTextDatum(middle_center);
    g_tft.setTextColor(TFT_RED, TFT_BLACK);
    g_tft.setTextSize(3);
    g_tft.drawString("DOOM", 160, 100);
    g_tft.setTextColor(TFT_YELLOW, TFT_BLACK);
    g_tft.setTextSize(1);
    g_tft.drawString("Nacitam doom1.wad...", 160, 140);

    // 4. UART1 se spodním panelem + spuštění Core 0 řídicího tasku
    g_serialBottom.begin(UART_ESP_BAUD, SERIAL_8N1, UART_ESP_RX, UART_ESP_TX);
    xTaskCreatePinnedToCore(Task_ControlAndPeriph, "DOOM_CTRL", 4096, nullptr, 2, nullptr, 0);

    // 5. Připojení zero-copy doom1.wad z oddílu 'doomwad' (0x550000)
    if (!doom_wad_mount()) {
        const DoomWadInfo& wi = doom_wad_get_info();
        g_periph.setLcdText("CHYBI DOOM1.WAD!", "INFO = EXIT");

        g_tft.fillScreen(TFT_BLACK);
        g_tft.setTextColor(TFT_RED, TFT_BLACK);
        g_tft.setTextSize(2);
        g_tft.drawString("CHYBI doom1.wad!", 160, 70);
        g_tft.setTextColor(TFT_WHITE, TFT_BLACK);
        g_tft.setTextSize(1);
        g_tft.drawString(wi.errorMsg ? wi.errorMsg : "Oddil doomwad prazdny", 160, 108);
        g_tft.setTextColor(TFT_YELLOW, TFT_BLACK);
        g_tft.drawString("Nahraj doom1.wad na 0x550000", 160, 134);
        g_tft.setTextColor(TFT_CYAN, TFT_BLACK);
        g_tft.drawString("Podrz INFO (1s) pro navrat do Demo-Boxu", 160, 178);

        for (;;) {
            if (g_exitRequested) {
                performCleanExitToDemoBox("NAVRAT DO DEMO-BOXU");
            }
            delay(20);
        }
    }

    // 6. Spuštění samotného DOOM enginu na Core 1 s 32 KB stacku!
    xTaskCreatePinnedToCore(Task_Doom, "DOOM_ENGINE", 32768, nullptr, 2, nullptr, 1);
}

void loop() {
    vTaskDelay(pdMS_TO_TICKS(1000));
}
