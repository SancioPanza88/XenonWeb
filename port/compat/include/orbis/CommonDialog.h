// XenonWeb compat: the PS4's common dialog states (port/compat/src/ime_dialog.cpp)
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum OrbisDialogStatus {
    ORBIS_DIALOG_STATUS_NONE = 0,
    ORBIS_DIALOG_STATUS_INITIALIZED = 1,
    ORBIS_DIALOG_STATUS_RUNNING = 2,
    ORBIS_DIALOG_STATUS_STOPPED = 3,
} OrbisDialogStatus;
enum { ORBIS_DIALOG_OK = 0, ORBIS_DIALOG_CANCEL = 1, ORBIS_DIALOG_ABORT = 2 };
typedef struct OrbisDialogResult {
    int32_t endstatus;
    uint8_t reserved[12];
} OrbisDialogResult;
int sceCommonDialogInitialize(void);

#ifdef __cplusplus
}
#endif
