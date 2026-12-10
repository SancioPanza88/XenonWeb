// XenonWeb compat: what the compat sources share. The compat library gives OrbisWeb the PS4 system
// functions it calls, on Linux for the Xbox 360 (port/compat/README.md).
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace xw {

// --- Logging -----------------------------------------------------------------------------------------
// One line to stderr (OrbisWeb's log captures stderr: logs/<process>.log) with a "xenon:" prefix
void log(const char *format, ...) __attribute__((format(printf, 1, 2)));

// --- Configuration (config.cpp) ------------------------------------------------------------------------
// Options from the kernel command line (xenonweb.<key>=<value>, set in kboot.conf) and from the
// stick's xenonweb/xenonweb.conf (key=value lines); the command line wins. Keys: lang, timezone,
// keyboard, margin, swap, scale, pad_deadzone.
std::string option(const char *key, const char *fallback);
int option_int(const char *key, int fallback);

// --- Time ----------------------------------------------------------------------------------------------
double now();   // seconds, monotonic

// --- Input (input.cpp) --------------------------------------------------------------------------------
// The Xbox 360 controller's state, read from evdev by the input thread
struct PadSnapshot {
    bool connected = false;
    bool a = false, b = false, x = false, y = false;
    bool lb = false, rb = false, back = false, start = false, guide = false;
    bool ls = false, rs = false;
    bool up = false, down = false, left = false, right = false;
    float lx = 0, ly = 0, rx = 0, ry = 0;   // -1..1, up and left negative
    float lt = 0, rt = 0;                   // 0..1
};
PadSnapshot pad_snapshot();
// Starts the input thread once (every compat input function calls it)
void input_start();
// While the on-screen keyboard is up it has the controller and the USB keyboard: the app reads a
// neutral controller and no keys (as the PS4's system dialog takes them)
void input_set_captured(bool captured);
bool input_captured();
// The USB keyboard's typing while captured: characters (UTF-32) and edit keys, in order
struct TypedKey {
    char32_t ch = 0;        // a character, or 0 for an edit key
    int key = 0;            // Linux KEY_* code of an edit key (KEY_BACKSPACE, KEY_LEFT, KEY_ENTER, ...)
};
bool input_take_typed(TypedKey &out);

// --- Screen (video_out.cpp) -----------------------------------------------------------------------------
// A layer drawn over every frame shown while it is set (the on-screen keyboard): draws into a 1920x1080
// BGRA picture (the app's frame, copied) before it is scaled to the TV; returns whether it drew
using Overlay = bool (*)(uint8_t *bgra, int width, int height, int stride);
void video_set_overlay(Overlay overlay);
// Shows the last frame again (the overlay changed while the app drew nothing)
void video_refresh();

// --- Processes (system.cpp) ------------------------------------------------------------------------------
// The program for a PS4 path: /app0/... are the app's own files, under XENONWEB_APP0 when set
std::string app_path(const char *ps4_path);

} // namespace xw
