// XenonWeb compat: the PS4's system modules (nothing to load on the Xbox 360: port/compat/src/system.cpp)
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { ORBIS_SYSMODULE_IME_DIALOG = 0x0096 };
enum { ORBIS_SYSMODULE_INTERNAL_COMMON_DIALOG = 0x80000018 };
int sceSysmoduleLoadModule(uint16_t id);
int sceSysmoduleLoadModuleInternal(uint32_t id);

#ifdef __cplusplus
}
#endif
