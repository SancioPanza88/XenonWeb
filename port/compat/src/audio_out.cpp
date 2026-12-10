// XenonWeb compat: the PS4's audio out (orbis/AudioOut.h) on ALSA. A port plays blocks of a fixed
// number of frames; sceAudioOutOutput blocks while the block before is still queued, which paces the
// caller (ui/audio_out.cpp, the player, the web process's sink) as on the PS4. Ports share the Xbox
// 360's sound through ALSA's dmix (the image's /etc/asound.conf). Built with XW_NO_ALSA (tests), a
// port plays nothing and only keeps the time.
#include "../include/orbis/AudioOut.h"
#include "xw_internal.h"

#include <algorithm>
#include <cstring>
#include <mutex>
#include <thread>
#include <vector>
#include <unistd.h>

#ifndef XW_NO_ALSA
#include <alsa/asoundlib.h>
#endif

namespace {

constexpr int ERROR_INVALID_PORT = static_cast<int>(0x80260004);
constexpr int ERROR_PORT_FULL = static_cast<int>(0x80260005);
constexpr int MAX_PORTS = 8;

struct Port {
    bool open = false;
    uint32_t frames = 0, rate = 48000;
    int channels = 2;
    bool is_float = false;
    int32_t volume[8] = { ORBIS_AUDIO_OUT_VOLUME_0DB, ORBIS_AUDIO_OUT_VOLUME_0DB, ORBIS_AUDIO_OUT_VOLUME_0DB,
        ORBIS_AUDIO_OUT_VOLUME_0DB, ORBIS_AUDIO_OUT_VOLUME_0DB, ORBIS_AUDIO_OUT_VOLUME_0DB,
        ORBIS_AUDIO_OUT_VOLUME_0DB, ORBIS_AUDIO_OUT_VOLUME_0DB };
    std::vector<uint8_t> scratch;
    double next_time = 0;   // (XW_NO_ALSA) when the next block may go
#ifndef XW_NO_ALSA
    snd_pcm_t *pcm = nullptr;
#endif
};

std::mutex ports_lock;
Port ports[MAX_PORTS];

size_t frame_bytes(const Port &p) { return static_cast<size_t>(p.channels) * (p.is_float ? 4 : 2); }

// The block with the port's volume applied (into scratch), or the block itself at 0 dB
const void *with_volume(Port &p, const void *block)
{
    bool unity = true;
    for (int c = 0; c < p.channels; c++)
        unity &= p.volume[c] == ORBIS_AUDIO_OUT_VOLUME_0DB;
    if (unity)
        return block;
    const size_t samples = static_cast<size_t>(p.frames) * p.channels;
    p.scratch.resize(samples * (p.is_float ? 4 : 2));
    if (p.is_float) {
        const float *in = static_cast<const float *>(block);
        float *out = reinterpret_cast<float *>(p.scratch.data());
        for (size_t i = 0; i < samples; i++)
            out[i] = in[i] * (p.volume[i % p.channels] / static_cast<float>(ORBIS_AUDIO_OUT_VOLUME_0DB));
    } else {
        const int16_t *in = static_cast<const int16_t *>(block);
        int16_t *out = reinterpret_cast<int16_t *>(p.scratch.data());
        for (size_t i = 0; i < samples; i++)
            out[i] = static_cast<int16_t>((static_cast<int32_t>(in[i]) * p.volume[i % p.channels]) >> 15);
    }
    return p.scratch.data();
}

} // namespace

extern "C" {

int sceAudioOutInit(void) { return 0; }

int sceAudioOutOpen(int32_t, int32_t, int32_t, uint32_t frames, uint32_t rate, uint32_t param)
{
    const uint32_t format = param & 0xff;
    int channels = 2;
    bool is_float = false;
    switch (format) {
    case ORBIS_AUDIO_OUT_PARAM_FORMAT_S16_MONO: channels = 1; break;
    case ORBIS_AUDIO_OUT_PARAM_FORMAT_S16_STEREO: channels = 2; break;
    case ORBIS_AUDIO_OUT_PARAM_FORMAT_S16_8CH:
    case ORBIS_AUDIO_OUT_PARAM_FORMAT_S16_8CH_STD: channels = 8; break;
    case ORBIS_AUDIO_OUT_PARAM_FORMAT_FLOAT_MONO: channels = 1; is_float = true; break;
    case ORBIS_AUDIO_OUT_PARAM_FORMAT_FLOAT_STEREO: channels = 2; is_float = true; break;
    default: channels = 8; is_float = true; break;
    }
    std::lock_guard<std::mutex> lock(ports_lock);
    int handle = -1;
    for (int i = 0; i < MAX_PORTS; i++) {
        if (!ports[i].open) {
            handle = i;
            break;
        }
    }
    if (handle < 0)
        return ERROR_PORT_FULL;
    Port &p = ports[handle];
    p = Port();
    p.frames = frames ? frames : 256;
    p.rate = rate ? rate : 48000;
    p.channels = channels;
    p.is_float = is_float;
#ifndef XW_NO_ALSA
    int err = snd_pcm_open(&p.pcm, "default", SND_PCM_STREAM_PLAYBACK, 0);
    if (err >= 0) {
        // native-endian samples (the Xbox 360 is big-endian; the plug layer converts for the hardware),
        // about four blocks queued
        err = snd_pcm_set_params(p.pcm, is_float ? SND_PCM_FORMAT_FLOAT : SND_PCM_FORMAT_S16, SND_PCM_ACCESS_RW_INTERLEAVED,
            static_cast<unsigned>(channels), p.rate, 1,
            static_cast<unsigned>(std::max<uint64_t>(40000, 4ull * p.frames * 1000000 / p.rate)));
        if (err < 0) {
            snd_pcm_close(p.pcm);
            p.pcm = nullptr;
        }
    }
    if (err < 0) {
        xw::log("audio: ALSA's default device did not open (%s): this port plays nothing", snd_strerror(err));
        p.pcm = nullptr;
    }
#endif
    p.open = true;
    p.next_time = xw::now();
    // (handles from 1: 0 reads as a failure to some callers)
    return handle + 1;
}

int sceAudioOutClose(int32_t handle)
{
    std::lock_guard<std::mutex> lock(ports_lock);
    const int i = handle - 1;
    if (i < 0 || i >= MAX_PORTS || !ports[i].open)
        return ERROR_INVALID_PORT;
#ifndef XW_NO_ALSA
    if (ports[i].pcm) {
        snd_pcm_drain(ports[i].pcm);
        snd_pcm_close(ports[i].pcm);
    }
#endif
    ports[i] = Port();
    return 0;
}

int sceAudioOutOutput(int32_t handle, const void *block)
{
    const int i = handle - 1;
    if (i < 0 || i >= MAX_PORTS || !ports[i].open)
        return ERROR_INVALID_PORT;
    Port &p = ports[i];   // (one thread plays a port: no lock while it blocks)
#ifndef XW_NO_ALSA
    if (p.pcm) {
        if (!block) {
            snd_pcm_drain(p.pcm);
            snd_pcm_prepare(p.pcm);
            return 0;
        }
        const uint8_t *data = static_cast<const uint8_t *>(with_volume(p, block));
        snd_pcm_uframes_t left = p.frames;
        while (left > 0) {
            snd_pcm_sframes_t n = snd_pcm_writei(p.pcm, data, left);
            if (n < 0) {
                // an underrun (the page was late) or a suspend: start again
                n = snd_pcm_recover(p.pcm, static_cast<int>(n), 1);
                if (n < 0)
                    return 0;
                continue;
            }
            left -= static_cast<snd_pcm_uframes_t>(n);
            data += static_cast<size_t>(n) * frame_bytes(p);
        }
        return 0;
    }
#endif
    // no device: the time a block takes, so callers keep their pace
    if (!block)
        return 0;
    const double block_time = static_cast<double>(p.frames) / p.rate;
    const double wait = p.next_time - xw::now();
    if (wait > 0)
        usleep(static_cast<useconds_t>(wait * 1e6));
    p.next_time = std::max(p.next_time, xw::now() - block_time) + block_time;
    return 0;
}

// flags: a bit per channel; volume: 0 - 32768 (0 dB) each
int sceAudioOutSetVolume(int32_t handle, int32_t flags, int32_t *volume)
{
    const int i = handle - 1;
    if (i < 0 || i >= MAX_PORTS || !ports[i].open || !volume)
        return ERROR_INVALID_PORT;
    for (int c = 0; c < 8; c++) {
        if (flags & (1 << c))
            ports[i].volume[c] = std::clamp(volume[c], 0, ORBIS_AUDIO_OUT_VOLUME_0DB);
    }
    return 0;
}

// The port's state (ui/audio_out.cpp logs it): the TV's output, stereo, no volume of its own
int sceAudioOutGetPortState(int32_t handle, void *state)
{
    const int i = handle - 1;
    if (i < 0 || i >= MAX_PORTS || !ports[i].open || !state)
        return ERROR_INVALID_PORT;
    struct State {
        uint16_t output;
        uint8_t channel, reserved;
        int16_t volume;
        uint16_t reroutes;
        uint64_t flag;
        uint64_t reserved2[2];
    } s {};
    s.output = 1;
    s.channel = static_cast<uint8_t>(ports[i].channels);
    s.volume = -1;
    memcpy(state, &s, sizeof s);
    return 0;
}

} // extern "C"
