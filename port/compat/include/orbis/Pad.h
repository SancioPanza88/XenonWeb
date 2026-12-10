// XenonWeb compat: the PS4's controller library, read from an Xbox 360 controller
// (port/compat/src/input.cpp). The fields are the ones OrbisWeb reads.
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    ORBIS_PAD_BUTTON_L3 = 0x0002, ORBIS_PAD_BUTTON_R3 = 0x0004, ORBIS_PAD_BUTTON_OPTIONS = 0x0008,
    ORBIS_PAD_BUTTON_UP = 0x0010, ORBIS_PAD_BUTTON_RIGHT = 0x0020, ORBIS_PAD_BUTTON_DOWN = 0x0040,
    ORBIS_PAD_BUTTON_LEFT = 0x0080, ORBIS_PAD_BUTTON_L2 = 0x0100, ORBIS_PAD_BUTTON_R2 = 0x0200,
    ORBIS_PAD_BUTTON_L1 = 0x0400, ORBIS_PAD_BUTTON_R1 = 0x0800, ORBIS_PAD_BUTTON_TRIANGLE = 0x1000,
    ORBIS_PAD_BUTTON_CIRCLE = 0x2000, ORBIS_PAD_BUTTON_CROSS = 0x4000, ORBIS_PAD_BUTTON_SQUARE = 0x8000,
    ORBIS_PAD_BUTTON_TOUCH_PAD = 0x100000,
};

typedef struct OrbisPadStick { uint8_t x, y; } OrbisPadStick;
typedef struct OrbisPadAnalogButtons { uint8_t l2, r2; uint8_t padding[2]; } OrbisPadAnalogButtons;
typedef struct OrbisPadTouch { uint16_t x, y; uint8_t finger; uint8_t pad[3]; } OrbisPadTouch;
typedef struct OrbisPadTouchData {
    uint8_t fingers;
    uint8_t pad1[3];
    uint32_t pad2;
    OrbisPadTouch touch[2];
} OrbisPadTouchData;
typedef struct OrbisPadData {
    uint32_t buttons;
    OrbisPadStick leftStick;
    OrbisPadStick rightStick;
    OrbisPadAnalogButtons analogButtons;
    float quat[4];
    float vel[3];
    float acell[3];
    OrbisPadTouchData touch;
    uint8_t connected;
    uint64_t timestamp;
    uint8_t ext[16];
    uint8_t count;
    uint8_t unknown[15];
} OrbisPadData;
typedef struct OrbisPadVibeParam { uint8_t lgMotor, smMotor; } OrbisPadVibeParam;

int scePadInit(void);
int scePadOpen(int32_t user, int32_t type, int32_t index, const void *param);
int scePadClose(int handle);
int scePadReadState(int handle, OrbisPadData *data);
int scePadSetVibration(int handle, const OrbisPadVibeParam *param);

#ifdef __cplusplus
}
#endif
