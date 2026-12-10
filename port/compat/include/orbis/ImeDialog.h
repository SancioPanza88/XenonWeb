// XenonWeb compat: the PS4's keyboard dialog, drawn by XenonWeb on the Xbox 360
// (port/compat/src/ime_dialog.cpp). Its text is UTF-16, as on the PS4 (OrbisWeb's keyboard.cpp passes
// char16_t buffers as wchar_t pointers).
#pragma once
#include <stdint.h>
#include <wchar.h>
#include "CommonDialog.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum OrbisImeType {
    ORBIS_TYPE_DEFAULT = 0, ORBIS_TYPE_BASIC_LATIN = 1, ORBIS_TYPE_URL = 2, ORBIS_TYPE_MAIL = 3, ORBIS_TYPE_NUMBER = 4,
} OrbisImeType;
typedef enum OrbisImeHorizontalAlignment { ORBIS_H_LEFT = 0, ORBIS_H_CENTER = 1, ORBIS_H_RIGHT = 2 } OrbisImeHorizontalAlignment;
typedef enum OrbisImeVerticalAlignment { ORBIS_V_TOP = 0, ORBIS_V_CENTER = 1, ORBIS_V_BOTTOM = 2 } OrbisImeVerticalAlignment;

typedef struct OrbisImeDialogSetting {
    int32_t userId;
    OrbisImeType type;
    uint64_t supportedLanguages;
    int32_t enterLabel;
    int32_t inputMethod;
    void *filter;
    uint32_t option;          // 0x2: no automatic capitals, 0x4: a password (dots)
    uint32_t maxTextLength;
    wchar_t *inputTextBuffer; // UTF-16 in fact (char16_t)
    float posx, posy;
    OrbisImeHorizontalAlignment horizontalAlignment;
    OrbisImeVerticalAlignment verticalAlignment;
    const wchar_t *placeholder;
    const wchar_t *title;     // UTF-16 in fact (char16_t)
    int8_t reserved[16];
} OrbisImeDialogSetting;

int sceImeDialogInit(const OrbisImeDialogSetting *setting, const void *extended);
OrbisDialogStatus sceImeDialogGetStatus(void);
int sceImeDialogGetResult(OrbisDialogResult *result);
int sceImeDialogTerm(void);

#ifdef __cplusplus
}
#endif
