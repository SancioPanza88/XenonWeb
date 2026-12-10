// XenonWeb compat: the PS4's audio out, on ALSA (port/compat/src/audio_out.cpp)
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    ORBIS_AUDIO_OUT_PORT_TYPE_MAIN = 0, ORBIS_AUDIO_OUT_PORT_TYPE_BGM = 1, ORBIS_AUDIO_OUT_PORT_TYPE_VOICE = 2,
    ORBIS_AUDIO_OUT_PORT_TYPE_PERSONAL = 3, ORBIS_AUDIO_OUT_PORT_TYPE_PADSPK = 4, ORBIS_AUDIO_OUT_PORT_TYPE_AUX = 127,
};
enum {
    ORBIS_AUDIO_OUT_PARAM_FORMAT_S16_MONO = 0, ORBIS_AUDIO_OUT_PARAM_FORMAT_S16_STEREO = 1,
    ORBIS_AUDIO_OUT_PARAM_FORMAT_S16_8CH = 2, ORBIS_AUDIO_OUT_PARAM_FORMAT_FLOAT_MONO = 3,
    ORBIS_AUDIO_OUT_PARAM_FORMAT_FLOAT_STEREO = 4, ORBIS_AUDIO_OUT_PARAM_FORMAT_FLOAT_8CH = 5,
    ORBIS_AUDIO_OUT_PARAM_FORMAT_S16_8CH_STD = 6, ORBIS_AUDIO_OUT_PARAM_FORMAT_FLOAT_8CH_STD = 7,
};
#define ORBIS_AUDIO_OUT_VOLUME_0DB 32768

int sceAudioOutInit(void);
int sceAudioOutOpen(int32_t user, int32_t type, int32_t index, uint32_t frames, uint32_t rate, uint32_t param);
int sceAudioOutClose(int32_t handle);
// Plays one block of `frames` frames (blocks while the one before is still queued); NULL: waits for
// what is queued
int sceAudioOutOutput(int32_t handle, const void *block);
int sceAudioOutSetVolume(int32_t handle, int32_t flags, int32_t *volume);
int sceAudioOutGetPortState(int32_t handle, void *state);

#ifdef __cplusplus
}
#endif
