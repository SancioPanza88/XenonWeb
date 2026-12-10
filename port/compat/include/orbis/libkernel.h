// XenonWeb compat: the PS4 kernel library's functions OrbisWeb calls (port/compat/src/kernel.cpp)
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef void *OrbisKernelEqueue;
typedef uint32_t OrbisKernelUseconds;
typedef struct OrbisKernelEvent {
    uintptr_t ident;
    int16_t filter;
    uint16_t flags;
    uint32_t fflags;
    intptr_t data;
    void *udata;
} OrbisKernelEvent;

int sceKernelCreateEqueue(OrbisKernelEqueue *queue, const char *name);
int sceKernelDeleteEqueue(OrbisKernelEqueue queue);
// Waits for up to `count` events (timeout in microseconds, NULL: forever); *out how many came
int sceKernelWaitEqueue(OrbisKernelEqueue queue, OrbisKernelEvent *events, int count, int *out, OrbisKernelUseconds *timeout);
int sceKernelUsleep(unsigned int microseconds);
int sceKernelIsNeoMode(void);
size_t sceKernelGetDirectMemorySize(void);
int sceKernelAvailableFlexibleMemorySize(size_t *size);
int sceKernelReleaseDirectMemory(off_t start, size_t length);

#ifdef __cplusplus
}
#endif
