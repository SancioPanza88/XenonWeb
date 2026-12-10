// XenonWeb compat: the PS4's video out (orbis/VideoOut.h) on the Xbox 360's Xenos.
//
// OrbisWeb draws 1920x1080 frames into two buffers it registers, flips one at a vblank and waits for the
// flip to be on the screen before it draws into that buffer again (ui/shell/screen.cpp). Here a
// presenter thread takes each flip: it finds the rows that changed, scales them to the TV's mode (the
// one XeLL set: kboot.conf's videomode) and writes them into a DRM "dumb" buffer of the Free60 kernel's
// xenos driver, which copies the rows it is told about into the GPU's tiled framebuffer. A flip is
// "shown" once that is done. vblank events come from a 60 Hz timer (the driver has no vblank
// interrupt).
//
// Byte order: OrbisWeb packs pixels as 32-bit values 0xAARRGGBB (A8R8G8B8, little-endian on the PS4).
// The Xbox 360 is big-endian, so the same values sit in memory as A,R,G,B; DRM's XRGB8888 wants
// B,G,R,X: each pixel is byte-swapped on its way out.
//
// Without a DRM device it falls back to /dev/fb0, and with XW_SCREEN_DUMP=<file.ppm> (tests) it writes
// every frame shown to that file instead.
#include "../include/orbis/VideoOut.h"
#include "xw_internal.h"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <linux/fb.h>
#include <mutex>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <thread>
#include <unistd.h>
#include <vector>

#include <drm/drm.h>
#include <drm/drm_mode.h>

void xw_equeue_post(OrbisKernelEqueue queue, const OrbisKernelEvent &event);   // (kernel.cpp)

namespace {

constexpr int ERROR_INVALID = static_cast<int>(0x80290001);
constexpr int SOURCE_W = 1920, SOURCE_H = 1080;
constexpr int MAX_BUFFERS = 16;
constexpr int WORKERS = 3;   // the Xenon's three cores

inline uint32_t to_screen(uint32_t argb)
{
#if __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
    return __builtin_bswap32(argb);
#else
    return argb;
#endif
}

// --- The output: DRM, fbdev or a file -------------------------------------------------------------------
struct Output {
    enum class Kind { None, Drm, Fbdev, Dump } kind = Kind::None;
    int fd = -1;
    uint32_t fb_id = 0;
    uint8_t *pixels = nullptr;
    int width = 0, height = 0, pitch = 0;
    // fbdev: where each channel goes (the common 32-bit layouts)
    int bpp = 32;
    std::string dump;
};

template <typename T>
bool drm_ioctl(int fd, unsigned long request, T *arg)
{
    int r;
    do {
        r = ioctl(fd, request, arg);
    } while (r == -1 && (errno == EINTR || errno == EAGAIN));
    return r == 0;
}

bool open_drm(Output &out)
{
    const int fd = open("/dev/dri/card0", O_RDWR | O_CLOEXEC);
    if (fd < 0)
        return false;
    drm_ioctl(fd, DRM_IOCTL_SET_MASTER, static_cast<void *>(nullptr));
    drm_mode_card_res res {};
    if (!drm_ioctl(fd, DRM_IOCTL_MODE_GETRESOURCES, &res) || !res.count_connectors || !res.count_crtcs) {
        close(fd);
        return false;
    }
    std::vector<uint32_t> connectors(res.count_connectors), crtcs(res.count_crtcs), encoders(res.count_encoders), fbs(res.count_fbs);
    res.connector_id_ptr = reinterpret_cast<uintptr_t>(connectors.data());
    res.crtc_id_ptr = reinterpret_cast<uintptr_t>(crtcs.data());
    res.encoder_id_ptr = reinterpret_cast<uintptr_t>(encoders.data());
    res.fb_id_ptr = reinterpret_cast<uintptr_t>(fbs.data());
    if (!drm_ioctl(fd, DRM_IOCTL_MODE_GETRESOURCES, &res)) {
        close(fd);
        return false;
    }
    for (uint32_t connector_id : connectors) {
        drm_mode_get_connector conn {};
        conn.connector_id = connector_id;
        if (!drm_ioctl(fd, DRM_IOCTL_MODE_GETCONNECTOR, &conn) || !conn.count_modes)
            continue;
        std::vector<drm_mode_modeinfo> modes(conn.count_modes);
        std::vector<uint32_t> props(conn.count_props), encs(conn.count_encoders);
        std::vector<uint64_t> values(conn.count_props);
        conn.modes_ptr = reinterpret_cast<uintptr_t>(modes.data());
        conn.props_ptr = reinterpret_cast<uintptr_t>(props.data());
        conn.prop_values_ptr = reinterpret_cast<uintptr_t>(values.data());
        conn.encoders_ptr = reinterpret_cast<uintptr_t>(encs.data());
        if (!drm_ioctl(fd, DRM_IOCTL_MODE_GETCONNECTOR, &conn) || conn.connection == 2 /* disconnected */)
            continue;
        drm_mode_modeinfo mode = modes[0];
        for (const auto &m : modes) {
            if (m.type & DRM_MODE_TYPE_PREFERRED) {
                mode = m;
                break;
            }
        }
        uint32_t crtc_id = crtcs[0];
        if (conn.encoder_id) {
            drm_mode_get_encoder enc {};
            enc.encoder_id = conn.encoder_id;
            if (drm_ioctl(fd, DRM_IOCTL_MODE_GETENCODER, &enc) && enc.crtc_id)
                crtc_id = enc.crtc_id;
        }
        drm_mode_create_dumb dumb {};
        dumb.width = mode.hdisplay;
        dumb.height = mode.vdisplay;
        dumb.bpp = 32;
        if (!drm_ioctl(fd, DRM_IOCTL_MODE_CREATE_DUMB, &dumb))
            continue;
        drm_mode_fb_cmd fb {};
        fb.width = mode.hdisplay;
        fb.height = mode.vdisplay;
        fb.pitch = dumb.pitch;
        fb.bpp = 32;
        fb.depth = 24;
        fb.handle = dumb.handle;
        drm_mode_map_dumb map {};
        map.handle = dumb.handle;
        if (!drm_ioctl(fd, DRM_IOCTL_MODE_ADDFB, &fb) || !drm_ioctl(fd, DRM_IOCTL_MODE_MAP_DUMB, &map))
            continue;
        void *pixels = mmap(nullptr, dumb.size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, static_cast<off_t>(map.offset));
        if (pixels == MAP_FAILED)
            continue;
        memset(pixels, 0, dumb.size);
        drm_mode_crtc crtc {};
        crtc.crtc_id = crtc_id;
        crtc.fb_id = fb.fb_id;
        crtc.set_connectors_ptr = reinterpret_cast<uintptr_t>(&connector_id);
        crtc.count_connectors = 1;
        crtc.mode = mode;
        crtc.mode_valid = 1;
        if (!drm_ioctl(fd, DRM_IOCTL_MODE_SETCRTC, &crtc)) {
            xw::log("screen: DRM would not show the buffer (%s)", strerror(errno));
            munmap(pixels, dumb.size);
            continue;
        }
        out.kind = Output::Kind::Drm;
        out.fd = fd;
        out.fb_id = fb.fb_id;
        out.pixels = static_cast<uint8_t *>(pixels);
        out.width = mode.hdisplay;
        out.height = mode.vdisplay;
        out.pitch = static_cast<int>(dumb.pitch);
        xw::log("screen: DRM, %dx%d (%s)", out.width, out.height, mode.name);
        return true;
    }
    close(fd);
    return false;
}

bool open_fbdev(Output &out)
{
    const int fd = open("/dev/fb0", O_RDWR | O_CLOEXEC);
    if (fd < 0)
        return false;
    fb_var_screeninfo var {};
    fb_fix_screeninfo fix {};
    if (ioctl(fd, FBIOGET_VSCREENINFO, &var) || ioctl(fd, FBIOGET_FSCREENINFO, &fix) || var.bits_per_pixel != 32) {
        close(fd);
        return false;
    }
    void *pixels = mmap(nullptr, fix.smem_len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (pixels == MAP_FAILED) {
        close(fd);
        return false;
    }
    out.kind = Output::Kind::Fbdev;
    out.fd = fd;
    out.pixels = static_cast<uint8_t *>(pixels);
    out.width = static_cast<int>(var.xres);
    out.height = static_cast<int>(var.yres);
    out.pitch = static_cast<int>(fix.line_length);
    xw::log("screen: fbdev, %dx%d", out.width, out.height);
    return true;
}

void open_output(Output &out)
{
    if (const char *dump = getenv("XW_SCREEN_DUMP")) {
        out.kind = Output::Kind::Dump;
        out.dump = dump;
        out.width = SOURCE_W;
        out.height = SOURCE_H;
        if (const char *size = getenv("XW_SCREEN_SIZE"))
            sscanf(size, "%dx%d", &out.width, &out.height);
        out.pitch = out.width * 4;
        out.pixels = static_cast<uint8_t *>(calloc(static_cast<size_t>(out.pitch) * out.height, 1));
        xw::log("screen: frames to %s, %dx%d", dump, out.width, out.height);
        return;
    }
    if (open_drm(out) || open_fbdev(out))
        return;
    xw::log("screen: no display (no /dev/dri/card0 nor /dev/fb0)");
}

// --- The video out handle's state -----------------------------------------------------------------------
struct Screen {
    bool open = false;
    Output out;
    int first_slot = 0;
    int count = 0;
    uint32_t *buffers[MAX_BUFFERS] = {};
    uint32_t width = SOURCE_W, height = SOURCE_H, pitch = SOURCE_W;

    std::mutex lock;
    std::condition_variable wake;
    int pending_buffer = -1;          // the newest flip not shown yet
    int64_t pending_arg = 0;
    int pending_count = 0;
    std::atomic<int64_t> shown_arg { 0 };
    std::atomic<uint64_t> shown_count { 0 };
    int current = -1;                 // the buffer on the screen

    // what is on the screen: each source row's hash (rows unchanged are not scaled again)
    std::vector<uint64_t> row_hash;
    // scaling: each output pixel's two source columns and weight, each output row's two rows and weight
    std::vector<int> x0, x1, y0, y1;
    std::vector<uint32_t> wx, wy;
    std::vector<uint32_t> overlay_copy;   // the frame with the on-screen keyboard on it
    bool refresh = false;             // everything again (the overlay changed)
    std::vector<OrbisKernelEqueue> vblank_queues;
};

// (never destroyed: the presenter waits on its condition variable until the process ends)
Screen &screen = *new Screen;
std::atomic<xw::Overlay> overlay { nullptr };

uint64_t hash_row(const uint32_t *row, int n)
{
    uint64_t h = 1469598103934665603ull;
    const uint64_t *p = reinterpret_cast<const uint64_t *>(row);
    for (int i = 0; i < n / 2; i++)
        h = (h ^ p[i]) * 1099511628211ull;
    return h;
}

void prepare_scaling(Screen &s)
{
    const int ow = s.out.width, oh = s.out.height;
    s.x0.resize(ow); s.x1.resize(ow); s.wx.resize(ow);
    s.y0.resize(oh); s.y1.resize(oh); s.wy.resize(oh);
    for (int x = 0; x < ow; x++) {
        const float f = std::max(0.f, (x + 0.5f) * s.width / ow - 0.5f);
        s.x0[x] = std::min(static_cast<int>(f), static_cast<int>(s.width) - 1);
        s.x1[x] = std::min(s.x0[x] + 1, static_cast<int>(s.width) - 1);
        s.wx[x] = static_cast<uint32_t>((f - static_cast<int>(f)) * 256);
    }
    for (int y = 0; y < oh; y++) {
        const float f = std::max(0.f, (y + 0.5f) * s.height / oh - 0.5f);
        s.y0[y] = std::min(static_cast<int>(f), static_cast<int>(s.height) - 1);
        s.y1[y] = std::min(s.y0[y] + 1, static_cast<int>(s.height) - 1);
        s.wy[y] = static_cast<uint32_t>((f - static_cast<int>(f)) * 256);
    }
}

// Two pixels mixed, w/256 of b (every byte alike: the byte order does not matter)
inline uint32_t mix(uint32_t a, uint32_t b, uint32_t w)
{
    const uint32_t iw = 256 - w;
    const uint32_t rb = (((a & 0x00ff00ffu) * iw + (b & 0x00ff00ffu) * w) >> 8) & 0x00ff00ffu;
    const uint32_t ag = ((((a >> 8) & 0x00ff00ffu) * iw + ((b >> 8) & 0x00ff00ffu) * w)) & 0xff00ff00u;
    return rb | ag;
}

// Output rows [r0, r1) from the frame src
void scale_rows(Screen &s, const uint32_t *src, int r0, int r1)
{
    const int ow = s.out.width;
    const bool same = ow == static_cast<int>(s.width) && s.out.height == static_cast<int>(s.height);
    for (int y = r0; y < r1; y++) {
        uint32_t *dst = reinterpret_cast<uint32_t *>(s.out.pixels + static_cast<size_t>(y) * s.out.pitch);
        if (same) {
            const uint32_t *row = src + static_cast<size_t>(y) * s.pitch;
            for (int x = 0; x < ow; x++)
                dst[x] = to_screen(row[x]);
            continue;
        }
        const uint32_t *a = src + static_cast<size_t>(s.y0[y]) * s.pitch;
        const uint32_t *b = src + static_cast<size_t>(s.y1[y]) * s.pitch;
        const uint32_t w = s.wy[y];
        for (int x = 0; x < ow; x++) {
            const uint32_t top = mix(a[s.x0[x]], a[s.x1[x]], s.wx[x]);
            const uint32_t bottom = mix(b[s.x0[x]], b[s.x1[x]], s.wx[x]);
            dst[x] = to_screen(mix(top, bottom, w));
        }
    }
}

void write_dump(const Output &out)
{
    FILE *file = fopen(out.dump.c_str(), "wb");
    if (!file)
        return;
    fprintf(file, "P6\n%d %d\n255\n", out.width, out.height);
    std::vector<uint8_t> row(static_cast<size_t>(out.width) * 3);
    for (int y = 0; y < out.height; y++) {
        const uint8_t *p = out.pixels + static_cast<size_t>(y) * out.pitch;
        for (int x = 0; x < out.width; x++) {   // (B, G, R, X in memory)
            row[x * 3] = p[x * 4 + 2];
            row[x * 3 + 1] = p[x * 4 + 1];
            row[x * 3 + 2] = p[x * 4];
        }
        fwrite(row.data(), 1, row.size(), file);
    }
    fclose(file);
}

// Shows buffer index: the rows that changed (every row with everything), scaled, on three threads
void present(Screen &s, int index, bool everything)
{
    if (!s.out.pixels || index < 0 || index >= s.count || !s.buffers[index])
        return;
    const uint32_t *src = s.buffers[index];
    // the on-screen keyboard over the frame (a copy: the app's buffer stays its own)
    if (xw::Overlay draw = overlay.load()) {
        s.overlay_copy.resize(static_cast<size_t>(s.pitch) * s.height);
        memcpy(s.overlay_copy.data(), src, s.overlay_copy.size() * 4);
        if (draw(reinterpret_cast<uint8_t *>(s.overlay_copy.data()), static_cast<int>(s.width), static_cast<int>(s.height),
            static_cast<int>(s.pitch * 4)))
            src = s.overlay_copy.data();
    }
    // which source rows changed
    if (s.row_hash.size() != s.height) {
        s.row_hash.assign(s.height, 0);
        everything = true;
    }
    std::vector<uint8_t> dirty(s.height, 0);
    int changed = 0;
    for (uint32_t y = 0; y < s.height; y++) {
        const uint64_t h = hash_row(src + static_cast<size_t>(y) * s.pitch, static_cast<int>(s.width));
        if (h != s.row_hash[y] || everything) {
            s.row_hash[y] = h;
            dirty[y] = 1;
            changed++;
        }
    }
    if (!changed)
        return;
    // the output rows that read a changed row, as runs
    const int oh = s.out.height;
    std::vector<std::pair<int, int>> runs;
    for (int y = 0; y < oh;) {
        const bool same = s.out.width == static_cast<int>(s.width) && oh == static_cast<int>(s.height);
        const auto needs = [&](int r) { return same ? dirty[r] : (dirty[s.y0[r]] || dirty[s.y1[r]]); };
        if (!needs(y)) {
            y++;
            continue;
        }
        int end = y;
        while (end < oh && needs(end))
            end++;
        runs.emplace_back(y, end);
        y = end;
    }
    // the work in three parts by rows
    int rows = 0;
    for (const auto &r : runs)
        rows += r.second - r.first;
    std::vector<std::thread> workers;
    const auto part = [&](int k) {
        // the k-th third of the rows to do, run by run
        const int from = rows * k / WORKERS, to = rows * (k + 1) / WORKERS;
        int at = 0;
        for (const auto &r : runs) {
            const int len = r.second - r.first;
            const int a = std::max(from, at), b = std::min(to, at + len);
            if (a < b)
                scale_rows(s, src, r.first + (a - at), r.first + (b - at));
            at += len;
        }
    };
    for (int k = 1; k < WORKERS; k++)
        workers.emplace_back(part, k);
    part(0);
    for (auto &w : workers)
        w.join();

    if (s.out.kind == Output::Kind::Drm) {
        std::vector<drm_clip_rect> clips;
        for (const auto &r : runs)
            clips.push_back({ 0, static_cast<unsigned short>(r.first), static_cast<unsigned short>(s.out.width),
                static_cast<unsigned short>(r.second) });
        drm_mode_fb_dirty_cmd cmd {};
        cmd.fb_id = s.out.fb_id;
        cmd.num_clips = static_cast<uint32_t>(clips.size());
        cmd.clips_ptr = reinterpret_cast<uintptr_t>(clips.data());
        drm_ioctl(s.out.fd, DRM_IOCTL_MODE_DIRTYFB, &cmd);
    } else if (s.out.kind == Output::Kind::Dump) {
        write_dump(s.out);
    }
}

void presenter()
{
    prctl(PR_SET_NAME, "xw present");
    for (;;) {
        int index;
        int64_t arg;
        int count;
        bool everything;
        {
            std::unique_lock<std::mutex> lock(screen.lock);
            screen.wake.wait(lock, [] { return screen.pending_buffer >= 0 || screen.refresh; });
            index = screen.pending_buffer >= 0 ? screen.pending_buffer : screen.current;
            arg = screen.pending_arg;
            count = screen.pending_count;
            everything = screen.refresh;
            screen.pending_buffer = -1;
            screen.pending_count = 0;
            screen.refresh = false;
        }
        present(screen, index, everything);
        {
            std::lock_guard<std::mutex> lock(screen.lock);
            screen.current = index;
            if (count) {
                screen.shown_arg = arg;
                screen.shown_count += static_cast<uint64_t>(count);
            }
        }
    }
}

void vblank_timer()
{
    prctl(PR_SET_NAME, "xw vblank");
    // 60 Hz, or xenonweb.fps (30 halves the composing work on the Xenon)
    const int fps = std::clamp(xw::option_int("fps", 60), 10, 60);
    const long period = 1000000000L / fps;
    timespec next;
    clock_gettime(CLOCK_MONOTONIC, &next);
    uint64_t count = 0;
    for (;;) {
        next.tv_nsec += period;
        while (next.tv_nsec >= 1000000000L) {
            next.tv_nsec -= 1000000000L;
            next.tv_sec++;
        }
        clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &next, nullptr);
        std::vector<OrbisKernelEqueue> queues;
        {
            std::lock_guard<std::mutex> lock(screen.lock);
            queues = screen.vblank_queues;
        }
        OrbisKernelEvent event {};
        event.ident = 0x6;   // SCE_VIDEO_OUT_EVENT_VBLANK
        event.filter = -13;  // SCE_KERNEL_EVFILT_VIDEO_OUT
        event.data = static_cast<intptr_t>(++count);
        for (OrbisKernelEqueue q : queues)
            xw_equeue_post(q, event);
    }
}

} // namespace

namespace xw {

void video_set_overlay(Overlay o)
{
    overlay = o;
    video_refresh();
}

void video_refresh()
{
    {
        std::lock_guard<std::mutex> lock(screen.lock);
        if (!screen.open || screen.current < 0)
            return;
        screen.refresh = true;
    }
    screen.wake.notify_all();
}

} // namespace xw

extern "C" {

int sceVideoOutOpen(int, int, int, const void *)
{
    if (screen.open)
        return 1;
    open_output(screen.out);
    screen.open = true;
    std::thread(presenter).detach();
    return 1;
}

int sceVideoOutClose(int) { return 0; }

void sceVideoOutSetBufferAttribute(OrbisVideoOutBufferAttribute *attribute, uint32_t format, uint32_t tmode,
    uint32_t aspect, uint32_t width, uint32_t height, uint32_t pitch)
{
    if (!attribute)
        return;
    memset(attribute, 0, sizeof *attribute);
    attribute->format = format;
    attribute->tmode = tmode;
    attribute->aspect = aspect;
    attribute->width = width;
    attribute->height = height;
    attribute->pixelPitch = pitch;
}

int sceVideoOutRegisterBuffers(int handle, int start, void *const *addresses, int count, const OrbisVideoOutBufferAttribute *attribute)
{
    if (handle != 1 || !addresses || count < 1 || count > MAX_BUFFERS || !attribute)
        return ERROR_INVALID;
    std::lock_guard<std::mutex> lock(screen.lock);
    screen.first_slot = start;
    screen.count = count;
    for (int i = 0; i < count; i++)
        screen.buffers[i] = static_cast<uint32_t *>(addresses[i]);
    screen.width = attribute->width;
    screen.height = attribute->height;
    screen.pitch = attribute->pixelPitch ? attribute->pixelPitch : attribute->width;
    if (screen.out.width && screen.out.height)
        prepare_scaling(screen);
    screen.row_hash.clear();
    return start;
}

int sceVideoOutSubmitFlip(int handle, int buffer, int, int64_t arg)
{
    if (handle != 1)
        return ERROR_INVALID;
    {
        std::lock_guard<std::mutex> lock(screen.lock);
        screen.pending_buffer = buffer - screen.first_slot;
        screen.pending_arg = arg;
        screen.pending_count++;
    }
    screen.wake.notify_all();
    return 0;
}

int sceVideoOutGetFlipStatus(int handle, OrbisVideoOutFlipStatus *status)
{
    if (handle != 1 || !status)
        return ERROR_INVALID;
    memset(status, 0, sizeof *status);
    std::lock_guard<std::mutex> lock(screen.lock);
    status->count = screen.shown_count;
    status->flipArg = screen.shown_arg;
    status->flipPendingNum = screen.pending_count;
    status->currentBuffer = screen.current;
    return 0;
}

int sceVideoOutAddVblankEvent(OrbisKernelEqueue queue, int handle, void *)
{
    if (handle != 1 || !queue)
        return ERROR_INVALID;
    static std::once_flag started;
    {
        std::lock_guard<std::mutex> lock(screen.lock);
        screen.vblank_queues.push_back(queue);
    }
    std::call_once(started, [] { std::thread(vblank_timer).detach(); });
    return 0;
}

} // extern "C"
