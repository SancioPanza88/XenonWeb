// XenonWeb compat: the PS4's user service (one user on the Xbox 360: port/compat/src/system.cpp)
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef int32_t OrbisUserServiceUserId;
int sceUserServiceInitialize(const void *params);
int sceUserServiceGetInitialUser(OrbisUserServiceUserId *user);

#ifdef __cplusplus
}
#endif
