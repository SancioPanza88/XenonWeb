// XenonWeb compat: the PS4's video out, on the Xbox 360's Xenos (port/compat/src/video_out.cpp)
#pragma once
#include <stdint.h>
#include "libkernel.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct OrbisVideoOutBufferAttribute {
    uint32_t format;
    uint32_t tmode;
    uint32_t aspect;
    uint32_t width;
    uint32_t height;
    uint32_t pixelPitch;
    uint64_t reserved[2];
} OrbisVideoOutBufferAttribute;

typedef struct OrbisVideoOutFlipStatus {
    uint64_t count;
    uint64_t processTime;
    uint64_t tsc;
    int64_t flipArg;
    uint64_t submitTsc;
    uint64_t reserved0;
    int32_t gcQueueNum;
    int32_t flipPendingNum;
    int32_t currentBuffer;
    uint32_t reserved1;
} OrbisVideoOutFlipStatus;

enum { ORBIS_VIDEO_OUT_TILING_MODE_TILE = 0, ORBIS_VIDEO_OUT_TILING_MODE_LINEAR = 1 };
enum { ORBIS_VIDEO_OUT_FLIP_VSYNC = 1, ORBIS_VIDEO_OUT_FLIP_HSYNC = 2, ORBIS_VIDEO_OUT_FLIP_WINDOW = 3 };
enum { ORBIS_VIDEO_OUT_BUS_MAIN = 0 };

int sceVideoOutOpen(int user, int bus, int index, const void *param);
int sceVideoOutClose(int handle);
void sceVideoOutSetBufferAttribute(OrbisVideoOutBufferAttribute *attribute, uint32_t format, uint32_t tmode,
    uint32_t aspect, uint32_t width, uint32_t height, uint32_t pitch);
int sceVideoOutRegisterBuffers(int handle, int start, void *const *addresses, int count,
    const OrbisVideoOutBufferAttribute *attribute);
int sceVideoOutSubmitFlip(int handle, int buffer, int mode, int64_t arg);
int sceVideoOutGetFlipStatus(int handle, OrbisVideoOutFlipStatus *status);
int sceVideoOutAddVblankEvent(OrbisKernelEqueue queue, int handle, void *data);

#ifdef __cplusplus
}
#endif
