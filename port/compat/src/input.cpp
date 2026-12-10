// XenonWeb compat: the PS4's controller, mouse and keyboard libraries (scePad*, sceMouse*, sceKeyboard*,
// sceImeKeyboard*, sceImeUpdate) read from Linux's evdev: the Xbox 360 controller (xpad, wired), USB
// mice and keyboards.
//
// The Xbox 360 controller as a DualShock 4: A Cross, B Circle, X Square, Y Triangle, LB/RB L1/R1, LT/RT
// L2/R2 (analog), BACK the touch pad's button, START OPTIONS, the sticks' buttons L3/R3. The touch pad's
// two-finger gestures come from the Guide button held: with the right stick up or down a pinch (zoom),
// with the left stick sideways a swipe (back, forward); the sticks stay still for the app meanwhile.
//
// The keyboard's characters follow xenonweb.conf's keyboard (it: Italian, us: US English).
#include "../include/orbis/Pad.h"
#include "xw_internal.h"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <deque>
#include <dirent.h>
#include <fcntl.h>
#include <linux/input.h>
#include <mutex>
#include <poll.h>
#include <string>
#include <sys/ioctl.h>
#include <sys/prctl.h>
#include <unistd.h>
#include <vector>

namespace {

// --- The PS4 libraries' records, as OrbisWeb's sources define them -------------------------------------
// (ui/shell/input.cpp) libSceMouse's
struct MouseData {
    uint64_t timestamp;
    bool connected;
    uint32_t buttons;   // 1 left, 2 right, 4 middle, 8 back, 16 forward
    int32_t x, y;
    int32_t wheel;
    int32_t tilt;
    uint8_t reserved[8];
};
static_assert(sizeof(MouseData) == 40, "libSceMouse's data");

// (ui/shell/hwkeyboard.cpp) libSceKeyboard's
struct KeyboardData {
    uint64_t timestamp;
    uint8_t intercepted;
    uint8_t reserved1[7];
    uint8_t connected;
    uint8_t reserved2[3];
    int32_t count;
    uint32_t lights;
    uint32_t mods;
    uint16_t keys[16];
    uint8_t reserved3[32];
};
static_assert(sizeof(KeyboardData) == 96 && offsetof(KeyboardData, connected) == 16 &&
    offsetof(KeyboardData, count) == 20 && offsetof(KeyboardData, keys) == 32, "libSceKeyboard's data");

// (ui/shell/hwkeyboard.cpp) libSceIme's keyboard events
struct ImeKeycode {
    uint16_t keycode;
    char16_t character;
    uint32_t status;
    uint32_t layout;
    int32_t user;
    uint32_t resource;
    uint64_t timestamp;
};
struct ImeEvent {
    uint32_t id;
    union {
        ImeKeycode keycode;
        struct {
            int32_t user;
            uint32_t resource[5];
        } keyboards;
        int8_t reserved[64];
    } param;
};
static_assert(sizeof(ImeKeycode) == 32 && offsetof(ImeEvent, param) == 8 && sizeof(ImeEvent) == 72, "libSceIme's event");
using ImeHandler = void (*)(void *arg, const ImeEvent *event);
struct ImeKeyboardParam {
    uint32_t option;
    int8_t reserved1[4];
    void *arg;
    ImeHandler handler;
    int8_t reserved2[8];
};
static_assert(sizeof(ImeKeyboardParam) == 32, "libSceIme's keyboard parameters");
constexpr uint32_t IME_OPENED = 256, IME_DOWN = 257, IME_UP = 258, IME_CONNECTED = 260, IME_DISCONNECTED = 261;
constexpr uint32_t IME_KEYCODE_VALID = 0x1, IME_CHARACTER_VALID = 0x2;
constexpr uint32_t NUM_LOCK = 1, CAPS_LOCK = 2, SCROLL_LOCK = 4;

// --- Linux key codes as USB HID usages ----------------------------------------------------------------
uint8_t usage_of(int code)
{
    static const struct { uint16_t code; uint8_t usage; } table[] = {
        {KEY_A, 0x04}, {KEY_B, 0x05}, {KEY_C, 0x06}, {KEY_D, 0x07}, {KEY_E, 0x08}, {KEY_F, 0x09}, {KEY_G, 0x0a},
        {KEY_H, 0x0b}, {KEY_I, 0x0c}, {KEY_J, 0x0d}, {KEY_K, 0x0e}, {KEY_L, 0x0f}, {KEY_M, 0x10}, {KEY_N, 0x11},
        {KEY_O, 0x12}, {KEY_P, 0x13}, {KEY_Q, 0x14}, {KEY_R, 0x15}, {KEY_S, 0x16}, {KEY_T, 0x17}, {KEY_U, 0x18},
        {KEY_V, 0x19}, {KEY_W, 0x1a}, {KEY_X, 0x1b}, {KEY_Y, 0x1c}, {KEY_Z, 0x1d}, {KEY_1, 0x1e}, {KEY_2, 0x1f},
        {KEY_3, 0x20}, {KEY_4, 0x21}, {KEY_5, 0x22}, {KEY_6, 0x23}, {KEY_7, 0x24}, {KEY_8, 0x25}, {KEY_9, 0x26},
        {KEY_0, 0x27}, {KEY_ENTER, 0x28}, {KEY_ESC, 0x29}, {KEY_BACKSPACE, 0x2a}, {KEY_TAB, 0x2b}, {KEY_SPACE, 0x2c},
        {KEY_MINUS, 0x2d}, {KEY_EQUAL, 0x2e}, {KEY_LEFTBRACE, 0x2f}, {KEY_RIGHTBRACE, 0x30}, {KEY_BACKSLASH, 0x31},
        {KEY_SEMICOLON, 0x33}, {KEY_APOSTROPHE, 0x34}, {KEY_GRAVE, 0x35}, {KEY_COMMA, 0x36}, {KEY_DOT, 0x37},
        {KEY_SLASH, 0x38}, {KEY_CAPSLOCK, 0x39}, {KEY_F1, 0x3a}, {KEY_F2, 0x3b}, {KEY_F3, 0x3c}, {KEY_F4, 0x3d},
        {KEY_F5, 0x3e}, {KEY_F6, 0x3f}, {KEY_F7, 0x40}, {KEY_F8, 0x41}, {KEY_F9, 0x42}, {KEY_F10, 0x43},
        {KEY_F11, 0x44}, {KEY_F12, 0x45}, {KEY_SYSRQ, 0x46}, {KEY_SCROLLLOCK, 0x47}, {KEY_PAUSE, 0x48},
        {KEY_INSERT, 0x49}, {KEY_HOME, 0x4a}, {KEY_PAGEUP, 0x4b}, {KEY_DELETE, 0x4c}, {KEY_END, 0x4d},
        {KEY_PAGEDOWN, 0x4e}, {KEY_RIGHT, 0x4f}, {KEY_LEFT, 0x50}, {KEY_DOWN, 0x51}, {KEY_UP, 0x52},
        {KEY_NUMLOCK, 0x53}, {KEY_KPSLASH, 0x54}, {KEY_KPASTERISK, 0x55}, {KEY_KPMINUS, 0x56}, {KEY_KPPLUS, 0x57},
        {KEY_KPENTER, 0x58}, {KEY_KP1, 0x59}, {KEY_KP2, 0x5a}, {KEY_KP3, 0x5b}, {KEY_KP4, 0x5c}, {KEY_KP5, 0x5d},
        {KEY_KP6, 0x5e}, {KEY_KP7, 0x5f}, {KEY_KP8, 0x60}, {KEY_KP9, 0x61}, {KEY_KP0, 0x62}, {KEY_KPDOT, 0x63},
        {KEY_102ND, 0x64}, {KEY_COMPOSE, 0x65}, {KEY_LEFTCTRL, 0xe0}, {KEY_LEFTSHIFT, 0xe1}, {KEY_LEFTALT, 0xe2},
        {KEY_LEFTMETA, 0xe3}, {KEY_RIGHTCTRL, 0xe4}, {KEY_RIGHTSHIFT, 0xe5}, {KEY_RIGHTALT, 0xe6},
        {KEY_RIGHTMETA, 0xe7},
    };
    for (const auto &entry : table) {
        if (entry.code == code)
            return entry.usage;
    }
    return 0;
}

// A modifier key's bit (libSceKeyboard's mods: the HID modifier byte), 0 for other keys
uint32_t modifier_bit(int code)
{
    switch (code) {
    case KEY_LEFTCTRL: return 0x01;
    case KEY_LEFTSHIFT: return 0x02;
    case KEY_LEFTALT: return 0x04;
    case KEY_LEFTMETA: return 0x08;
    case KEY_RIGHTCTRL: return 0x10;
    case KEY_RIGHTSHIFT: return 0x20;
    case KEY_RIGHTALT: return 0x40;
    case KEY_RIGHTMETA: return 0x80;
    }
    return 0;
}

// --- Characters: the layout's (normal, shift, AltGr, AltGr + shift) -----------------------------------
struct LayoutKey {
    uint16_t code;
    char32_t normal, shift, altgr, altgr_shift;
};
const LayoutKey LAYOUT_US[] = {
    {KEY_1, U'1', U'!', 0, 0}, {KEY_2, U'2', U'@', 0, 0}, {KEY_3, U'3', U'#', 0, 0}, {KEY_4, U'4', U'$', 0, 0},
    {KEY_5, U'5', U'%', 0, 0}, {KEY_6, U'6', U'^', 0, 0}, {KEY_7, U'7', U'&', 0, 0}, {KEY_8, U'8', U'*', 0, 0},
    {KEY_9, U'9', U'(', 0, 0}, {KEY_0, U'0', U')', 0, 0}, {KEY_MINUS, U'-', U'_', 0, 0}, {KEY_EQUAL, U'=', U'+', 0, 0},
    {KEY_LEFTBRACE, U'[', U'{', 0, 0}, {KEY_RIGHTBRACE, U']', U'}', 0, 0}, {KEY_BACKSLASH, U'\\', U'|', 0, 0},
    {KEY_SEMICOLON, U';', U':', 0, 0}, {KEY_APOSTROPHE, U'\'', U'"', 0, 0}, {KEY_GRAVE, U'`', U'~', 0, 0},
    {KEY_COMMA, U',', U'<', 0, 0}, {KEY_DOT, U'.', U'>', 0, 0}, {KEY_SLASH, U'/', U'?', 0, 0},
    {KEY_102ND, U'\\', U'|', 0, 0},
};
const LayoutKey LAYOUT_IT[] = {
    {KEY_GRAVE, U'\\', U'|', 0, 0}, {KEY_1, U'1', U'!', 0, 0}, {KEY_2, U'2', U'"', 0, 0}, {KEY_3, U'3', U'£', 0, 0},
    {KEY_4, U'4', U'$', 0, 0}, {KEY_5, U'5', U'%', U'€', 0}, {KEY_6, U'6', U'&', 0, 0}, {KEY_7, U'7', U'/', U'{', 0},
    {KEY_8, U'8', U'(', U'[', 0}, {KEY_9, U'9', U')', U']', 0}, {KEY_0, U'0', U'=', U'}', 0},
    {KEY_MINUS, U'\'', U'?', U'`', 0}, {KEY_EQUAL, U'ì', U'^', U'~', 0},
    {KEY_LEFTBRACE, U'è', U'é', U'[', U'{'}, {KEY_RIGHTBRACE, U'+', U'*', U']', U'}'},
    {KEY_SEMICOLON, U'ò', U'ç', U'@', 0}, {KEY_APOSTROPHE, U'à', U'°', U'#', 0}, {KEY_BACKSLASH, U'ù', U'§', 0, 0},
    {KEY_102ND, U'<', U'>', 0, 0}, {KEY_COMMA, U',', U';', 0, 0}, {KEY_DOT, U'.', U':', 0, 0},
    {KEY_SLASH, U'-', U'_', 0, 0}, {KEY_E, U'e', U'E', U'€', 0},
};

const char *const LETTERS = "\x1e" "a" "\x30" "b" "\x2e" "c" "\x20" "d" "\x12" "e" "\x21" "f" "\x22" "g"
    "\x23" "h" "\x17" "i" "\x24" "j" "\x25" "k" "\x26" "l" "\x32" "m" "\x31" "n" "\x18" "o" "\x19" "p"
    "\x10" "q" "\x13" "r" "\x1f" "s" "\x14" "t" "\x16" "u" "\x2f" "v" "\x11" "w" "\x2d" "x" "\x15" "y" "\x2c" "z";

// The character a key types with these modifiers and lights (0: none)
char32_t character_of(int code, uint32_t mods, uint32_t lights)
{
    const bool shift = mods & 0x22;
    const bool altgr = (mods & 0x40) || ((mods & 0x11) && (mods & 0x04));   // AltGr, or Ctrl + Alt
    if ((mods & 0x11) && !altgr)
        return 0;   // a shortcut (Ctrl + key): no character
    static const bool italian = xw::option("keyboard", "it") == "it";
    const LayoutKey *layout = italian ? LAYOUT_IT : LAYOUT_US;
    const size_t count = italian ? sizeof LAYOUT_IT / sizeof *LAYOUT_IT : sizeof LAYOUT_US / sizeof *LAYOUT_US;
    for (size_t i = 0; i < count; i++) {
        if (layout[i].code != code)
            continue;
        if (altgr)
            return shift && layout[i].altgr_shift ? layout[i].altgr_shift : layout[i].altgr;
        if (code == KEY_E)
            break;   // (only its AltGr € is the layout's)
        return shift ? layout[i].shift : layout[i].normal;
    }
    if (altgr)
        return 0;
    for (const char *p = LETTERS; *p; p += 2) {
        if (static_cast<unsigned char>(p[0]) == code) {
            const bool upper = shift != static_cast<bool>(lights & CAPS_LOCK);
            return upper ? static_cast<char32_t>(p[1] - 'a' + 'A') : static_cast<char32_t>(p[1]);
        }
    }
    if (code == KEY_SPACE)
        return U' ';
    if (lights & NUM_LOCK) {
        static const struct { uint16_t code; char32_t ch; } pad[] = {
            {KEY_KP0, U'0'}, {KEY_KP1, U'1'}, {KEY_KP2, U'2'}, {KEY_KP3, U'3'}, {KEY_KP4, U'4'}, {KEY_KP5, U'5'},
            {KEY_KP6, U'6'}, {KEY_KP7, U'7'}, {KEY_KP8, U'8'}, {KEY_KP9, U'9'}, {KEY_KPDOT, U'.'},
        };
        for (const auto &k : pad) {
            if (k.code == code)
                return k.ch;
        }
    }
    switch (code) {
    case KEY_KPSLASH: return U'/';
    case KEY_KPASTERISK: return U'*';
    case KEY_KPMINUS: return U'-';
    case KEY_KPPLUS: return U'+';
    }
    return 0;
}

// --- Devices ------------------------------------------------------------------------------------------
enum class Kind { Pad, Mouse, Keyboard };

struct Device {
    std::string path;
    int fd = -1;
    Kind kind = Kind::Pad;
    // a pad's axes: their ranges
    struct Range { int min = -32768, max = 32767; } axes[ABS_CNT];
    int rumble_effect = -1;
};

bool test_bit(const unsigned long *bits, int bit)
{
    return (bits[bit / (8 * sizeof(long))] >> (bit % (8 * sizeof(long)))) & 1;
}

std::mutex state_lock;
std::vector<Device> devices;
xw::PadSnapshot pad;
float hat_x = 0, hat_y = 0;           // the D-pad as a hat
bool dpad_buttons[4] = {};            // the D-pad as buttons (up, down, left, right)
int mouse_count = 0, keyboard_count = 0;
int mouse_dx = 0, mouse_dy = 0, mouse_wheel = 0, mouse_tilt = 0;
uint32_t mouse_buttons = 0, mouse_seen = 0;
uint32_t key_mods = 0, key_lights = NUM_LOCK;
std::vector<int> keys_held;           // Linux codes of held keys (not the modifiers)
std::deque<ImeEvent> ime_events;
bool ime_open = false;
void *ime_arg = nullptr;
std::atomic<bool> captured { false };
std::deque<xw::TypedKey> typed;

uint64_t microseconds()
{
    return static_cast<uint64_t>(xw::now() * 1e6);
}

void classify_and_add(const std::string &path)
{
    int fd = open(path.c_str(), O_RDWR | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0)
        fd = open(path.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0)
        return;
    unsigned long ev[(EV_CNT + 8 * sizeof(long) - 1) / (8 * sizeof(long))] = {};
    unsigned long keys[(KEY_CNT + 8 * sizeof(long) - 1) / (8 * sizeof(long))] = {};
    unsigned long abs_bits[(ABS_CNT + 8 * sizeof(long) - 1) / (8 * sizeof(long))] = {};
    unsigned long rel[(REL_CNT + 8 * sizeof(long) - 1) / (8 * sizeof(long))] = {};
    ioctl(fd, EVIOCGBIT(0, sizeof ev), ev);
    ioctl(fd, EVIOCGBIT(EV_KEY, sizeof keys), keys);
    ioctl(fd, EVIOCGBIT(EV_ABS, sizeof abs_bits), abs_bits);
    ioctl(fd, EVIOCGBIT(EV_REL, sizeof rel), rel);
    char name[128] = "?";
    ioctl(fd, EVIOCGNAME(sizeof name), name);
    Device device;
    device.path = path;
    device.fd = fd;
    if (test_bit(ev, EV_ABS) && (test_bit(keys, BTN_SOUTH) || test_bit(keys, BTN_GAMEPAD))) {
        device.kind = Kind::Pad;
        for (int a = 0; a < ABS_CNT; a++) {
            if (!test_bit(abs_bits, a))
                continue;
            input_absinfo info {};
            if (ioctl(fd, EVIOCGABS(a), &info) == 0 && info.maximum > info.minimum) {
                device.axes[a].min = info.minimum;
                device.axes[a].max = info.maximum;
            }
        }
    } else if (test_bit(ev, EV_REL) && test_bit(rel, REL_X) && test_bit(keys, BTN_LEFT)) {
        device.kind = Kind::Mouse;
    } else if (test_bit(ev, EV_KEY) && test_bit(keys, KEY_A) && test_bit(keys, KEY_ENTER)) {
        device.kind = Kind::Keyboard;
    } else {
        close(fd);
        return;
    }
    static const char *const kinds[] = { "controller", "mouse", "keyboard" };
    xw::log("input: %s %s (%s)", kinds[static_cast<int>(device.kind)], path.c_str(), name);
    if (device.kind == Kind::Mouse)
        mouse_count++;
    if (device.kind == Kind::Keyboard) {
        if (keyboard_count++ == 0 && ime_open) {
            ImeEvent e {};
            e.id = IME_CONNECTED;
            ime_events.push_back(e);
        }
        // the keyboard's lights as the state is
        input_event led[2] {};
        led[0].type = EV_LED; led[0].code = LED_NUML; led[0].value = (key_lights & NUM_LOCK) != 0;
        led[1].type = EV_LED; led[1].code = LED_CAPSL; led[1].value = (key_lights & CAPS_LOCK) != 0;
        if (write(fd, led, sizeof led) < 0) { }
    }
    devices.push_back(device);
}

void remove_device(size_t i)
{
    Device &d = devices[i];
    xw::log("input: %s gone", d.path.c_str());
    if (d.kind == Kind::Mouse)
        mouse_count = std::max(0, mouse_count - 1);
    if (d.kind == Kind::Keyboard) {
        keyboard_count = std::max(0, keyboard_count - 1);
        keys_held.clear();
        key_mods = 0;
        if (!keyboard_count && ime_open) {
            ImeEvent e {};
            e.id = IME_DISCONNECTED;
            ime_events.push_back(e);
        }
    }
    if (d.kind == Kind::Pad && std::count_if(devices.begin(), devices.end(), [](const Device &o) { return o.kind == Kind::Pad; }) <= 1)
        pad = xw::PadSnapshot();
    close(d.fd);
    devices.erase(devices.begin() + static_cast<std::ptrdiff_t>(i));
}

void rescan()
{
    DIR *dir = opendir("/dev/input");
    if (!dir)
        return;
    while (dirent *entry = readdir(dir)) {
        if (strncmp(entry->d_name, "event", 5))
            continue;
        const std::string path = std::string("/dev/input/") + entry->d_name;
        if (std::none_of(devices.begin(), devices.end(), [&](const Device &d) { return d.path == path; }))
            classify_and_add(path);
    }
    closedir(dir);
}

float normalize(const Device &d, int axis, int value)
{
    const auto &r = d.axes[axis];
    const float middle = (r.min + r.max) / 2.0f, half = (r.max - r.min) / 2.0f;
    return std::clamp((value - middle) / half, -1.0f, 1.0f);
}

void key_event(Device &d, int code, int value)
{
    if (const uint32_t bit = modifier_bit(code)) {
        key_mods = value ? key_mods | bit : key_mods & ~bit;
    } else if (value == 1) {
        if (std::find(keys_held.begin(), keys_held.end(), code) == keys_held.end())
            keys_held.push_back(code);
        const uint32_t lock = code == KEY_CAPSLOCK ? CAPS_LOCK : code == KEY_NUMLOCK ? NUM_LOCK : code == KEY_SCROLLLOCK ? SCROLL_LOCK : 0;
        if (lock) {
            key_lights ^= lock;
            input_event led {};
            led.type = EV_LED;
            led.code = lock == CAPS_LOCK ? LED_CAPSL : lock == NUM_LOCK ? LED_NUML : LED_SCROLLL;
            led.value = (key_lights & lock) != 0;
            for (const Device &k : devices) {
                if (k.kind == Kind::Keyboard && write(k.fd, &led, sizeof led) < 0) { }
            }
        }
    } else if (value == 0) {
        keys_held.erase(std::remove(keys_held.begin(), keys_held.end(), code), keys_held.end());
    }
    (void)d;
    if (captured) {
        // the on-screen keyboard has the keyboard: presses and repeats as typing
        if (value == 0)
            return;
        const char32_t ch = character_of(code, key_mods, key_lights);
        xw::TypedKey t;
        if (ch)
            t.ch = ch;
        else
            t.key = code;
        if (!modifier_bit(code))
            typed.push_back(t);
        return;
    }
    if (!ime_open || value == 2)
        return;   // (libSceIme's keyboard was opened without its own repeat: OrbisWeb repeats)
    const uint8_t usage = usage_of(code);
    if (!usage)
        return;
    ImeEvent e {};
    e.id = value ? IME_DOWN : IME_UP;
    e.param.keycode.keycode = usage;
    const char32_t ch = value ? character_of(code, key_mods, key_lights) : 0;
    e.param.keycode.character = ch < 0x10000 ? static_cast<char16_t>(ch) : u'\0';
    e.param.keycode.status = IME_KEYCODE_VALID | (e.param.keycode.character ? IME_CHARACTER_VALID : 0) |
        ((key_mods & 0xff) << 8) | ((key_lights & 7) << 16);
    e.param.keycode.user = 1;
    e.param.keycode.resource = 1;
    e.param.keycode.timestamp = microseconds();
    ime_events.push_back(e);
}

void pad_event(Device &d, const input_event &e)
{
    pad.connected = true;
    if (e.type == EV_KEY) {
        const bool on = e.value != 0;
        switch (e.code) {
        case BTN_SOUTH: pad.a = on; break;
        case BTN_EAST: pad.b = on; break;
        case BTN_X: pad.x = on; break;           // (xpad: the X button, on the left)
        case BTN_Y: pad.y = on; break;           // (xpad: the Y button, on the top)
        case BTN_TL: pad.lb = on; break;
        case BTN_TR: pad.rb = on; break;
        case BTN_TL2: pad.lt = on ? 1.f : 0.f; break;
        case BTN_TR2: pad.rt = on ? 1.f : 0.f; break;
        case BTN_SELECT: pad.back = on; break;
        case BTN_START: pad.start = on; break;
        case BTN_MODE: pad.guide = on; break;
        case BTN_THUMBL: pad.ls = on; break;
        case BTN_THUMBR: pad.rs = on; break;
        case BTN_DPAD_UP: case BTN_TRIGGER_HAPPY3: dpad_buttons[0] = on; break;
        case BTN_DPAD_DOWN: case BTN_TRIGGER_HAPPY4: dpad_buttons[1] = on; break;
        case BTN_DPAD_LEFT: case BTN_TRIGGER_HAPPY1: dpad_buttons[2] = on; break;
        case BTN_DPAD_RIGHT: case BTN_TRIGGER_HAPPY2: dpad_buttons[3] = on; break;
        }
    } else if (e.type == EV_ABS) {
        switch (e.code) {
        case ABS_X: pad.lx = normalize(d, ABS_X, e.value); break;
        case ABS_Y: pad.ly = normalize(d, ABS_Y, e.value); break;
        case ABS_RX: pad.rx = normalize(d, ABS_RX, e.value); break;
        case ABS_RY: pad.ry = normalize(d, ABS_RY, e.value); break;
        case ABS_Z: pad.lt = (normalize(d, ABS_Z, e.value) + 1) / 2; break;
        case ABS_RZ: pad.rt = (normalize(d, ABS_RZ, e.value) + 1) / 2; break;
        case ABS_HAT0X: hat_x = static_cast<float>(e.value); break;
        case ABS_HAT0Y: hat_y = static_cast<float>(e.value); break;
        }
    }
    pad.up = dpad_buttons[0] || hat_y < 0;
    pad.down = dpad_buttons[1] || hat_y > 0;
    pad.left = dpad_buttons[2] || hat_x < 0;
    pad.right = dpad_buttons[3] || hat_x > 0;
}

void mouse_event(const input_event &e)
{
    if (e.type == EV_REL) {
        switch (e.code) {
        case REL_X: mouse_dx += e.value; break;
        case REL_Y: mouse_dy += e.value; break;
        case REL_WHEEL: mouse_wheel += e.value; break;
        case REL_HWHEEL: mouse_tilt += e.value; break;
        }
    } else if (e.type == EV_KEY) {
        uint32_t bit = 0;
        switch (e.code) {
        case BTN_LEFT: bit = 1; break;
        case BTN_RIGHT: bit = 2; break;
        case BTN_MIDDLE: bit = 4; break;
        case BTN_SIDE: case BTN_BACK: bit = 8; break;
        case BTN_EXTRA: case BTN_FORWARD: bit = 16; break;
        }
        if (e.value) {
            mouse_buttons |= bit;
            mouse_seen |= bit;
        } else {
            mouse_buttons &= ~bit;
        }
    }
}

void *input_thread(void *)
{
    prctl(PR_SET_NAME, "xw input");
    double last_scan = 0;
    std::vector<pollfd> fds;
    for (;;) {
        {
            std::lock_guard<std::mutex> lock(state_lock);
            if (xw::now() - last_scan > 2.0) {
                rescan();   // (devices plugged in later)
                last_scan = xw::now();
            }
            fds.clear();
            for (const Device &d : devices)
                fds.push_back({ d.fd, POLLIN, 0 });
        }
        if (fds.empty()) {
            usleep(500000);
            continue;
        }
        if (poll(fds.data(), fds.size(), 500) <= 0)
            continue;
        std::lock_guard<std::mutex> lock(state_lock);
        for (size_t i = devices.size(); i-- > 0;) {
            Device &d = devices[i];
            const auto it = std::find_if(fds.begin(), fds.end(), [&](const pollfd &p) { return p.fd == d.fd; });
            if (it == fds.end() || !(it->revents & (POLLIN | POLLERR | POLLHUP)))
                continue;
            input_event events[64];
            const ssize_t n = read(d.fd, events, sizeof events);
            if (n < 0 && errno != EAGAIN) {
                remove_device(i);
                continue;
            }
            for (ssize_t k = 0; k < n / static_cast<ssize_t>(sizeof *events); k++) {
                const input_event &e = events[k];
                if (d.kind == Kind::Pad)
                    pad_event(d, e);
                else if (d.kind == Kind::Mouse)
                    mouse_event(e);
                else if (e.type == EV_KEY)
                    key_event(d, e.code, e.value);
            }
        }
    }
    return nullptr;
}

// --- The Guide button's gestures (the touch pad's two fingers) ------------------------------------------
struct Gesture {
    bool active = false;
    float mid = 960, distance = 400;
    double last = 0;
} gesture;

uint8_t stick_byte(float v)
{
    return static_cast<uint8_t>(std::clamp(128.f + v * 127.f, 0.f, 255.f));
}

} // namespace

namespace xw {

void input_start()
{
    static std::once_flag started;
    std::call_once(started, [] {
        pthread_t thread;
        pthread_attr_t attr;
        pthread_attr_init(&attr);
        pthread_attr_setstacksize(&attr, 128 << 10);
        pthread_create(&thread, &attr, input_thread, nullptr);
        pthread_attr_destroy(&attr);
    });
}

PadSnapshot pad_snapshot()
{
    input_start();
    std::lock_guard<std::mutex> lock(state_lock);
    return pad;
}

void input_set_captured(bool on)
{
    std::lock_guard<std::mutex> lock(state_lock);
    captured = on;
    typed.clear();
}

bool input_captured() { return captured; }

bool input_take_typed(TypedKey &out)
{
    std::lock_guard<std::mutex> lock(state_lock);
    if (typed.empty())
        return false;
    out = typed.front();
    typed.pop_front();
    return true;
}

} // namespace xw

extern "C" {

// --- libScePad --------------------------------------------------------------------------------------------
int scePadInit(void)
{
    xw::input_start();
    return 0;
}

int scePadOpen(int32_t, int32_t, int32_t, const void *)
{
    xw::input_start();
    return 1;
}

int scePadClose(int) { return 0; }

int scePadReadState(int handle, OrbisPadData *data)
{
    if (handle != 1 || !data)
        return -1;
    const xw::PadSnapshot p = xw::pad_snapshot();
    memset(data, 0, sizeof *data);
    data->timestamp = microseconds();
    data->connected = p.connected;
    data->leftStick = { 128, 128 };
    data->rightStick = { 128, 128 };
    data->count = 1;
    if (!p.connected || xw::input_captured())
        return 0;   // (the on-screen keyboard has the controller: a still one for the app)
    uint32_t b = 0;
    if (p.a) b |= ORBIS_PAD_BUTTON_CROSS;
    if (p.b) b |= ORBIS_PAD_BUTTON_CIRCLE;
    if (p.x) b |= ORBIS_PAD_BUTTON_SQUARE;
    if (p.y) b |= ORBIS_PAD_BUTTON_TRIANGLE;
    if (p.lb) b |= ORBIS_PAD_BUTTON_L1;
    if (p.rb) b |= ORBIS_PAD_BUTTON_R1;
    if (p.lt > 0.5f) b |= ORBIS_PAD_BUTTON_L2;
    if (p.rt > 0.5f) b |= ORBIS_PAD_BUTTON_R2;
    if (p.back) b |= ORBIS_PAD_BUTTON_TOUCH_PAD;
    if (p.start) b |= ORBIS_PAD_BUTTON_OPTIONS;
    if (p.ls) b |= ORBIS_PAD_BUTTON_L3;
    if (p.rs) b |= ORBIS_PAD_BUTTON_R3;
    if (p.up) b |= ORBIS_PAD_BUTTON_UP;
    if (p.down) b |= ORBIS_PAD_BUTTON_DOWN;
    if (p.left) b |= ORBIS_PAD_BUTTON_LEFT;
    if (p.right) b |= ORBIS_PAD_BUTTON_RIGHT;
    data->buttons = b;
    data->analogButtons.l2 = static_cast<uint8_t>(std::clamp(p.lt, 0.f, 1.f) * 255);
    data->analogButtons.r2 = static_cast<uint8_t>(std::clamp(p.rt, 0.f, 1.f) * 255);

    // Guide held: two fingers on the touch pad, moved by the sticks (which stay still for the app)
    const double t = xw::now();
    if (p.guide) {
        if (!gesture.active) {
            gesture = Gesture();
            gesture.active = true;
            gesture.last = t;
        }
        const float dt = static_cast<float>(std::min(0.1, t - gesture.last));
        gesture.last = t;
        const float dead = 0.2f;
        const float sx = std::fabs(p.lx) > dead ? p.lx : 0.f, sy = std::fabs(p.ry) > dead ? p.ry : 0.f;
        gesture.mid = std::clamp(gesture.mid + sx * 1400.f * dt, 0.f, 1919.f);
        gesture.distance = std::clamp(gesture.distance * (1.f - sy * 1.6f * dt), 60.f, 1800.f);
        const float half = gesture.distance / 2;
        data->touch.fingers = 2;
        data->touch.touch[0] = { static_cast<uint16_t>(std::clamp(gesture.mid - half, 0.f, 1919.f)), 470, 0, {} };
        data->touch.touch[1] = { static_cast<uint16_t>(std::clamp(gesture.mid + half, 0.f, 1919.f)), 470, 1, {} };
    } else {
        gesture.active = false;
        data->leftStick = { stick_byte(p.lx), stick_byte(p.ly) };
        data->rightStick = { stick_byte(p.rx), stick_byte(p.ry) };
    }
    return 0;
}

int scePadSetVibration(int handle, const OrbisPadVibeParam *param)
{
    if (handle != 1 || !param)
        return -1;
    std::lock_guard<std::mutex> lock(state_lock);
    for (Device &d : devices) {
        if (d.kind != Kind::Pad)
            continue;
        if (!param->lgMotor && !param->smMotor) {
            if (d.rumble_effect >= 0) {
                input_event stop {};
                stop.type = EV_FF;
                stop.code = static_cast<uint16_t>(d.rumble_effect);
                stop.value = 0;
                if (write(d.fd, &stop, sizeof stop) < 0) { }
            }
            continue;
        }
        ff_effect effect {};
        effect.type = FF_RUMBLE;
        effect.id = static_cast<int16_t>(d.rumble_effect);
        effect.u.rumble.strong_magnitude = static_cast<uint16_t>(param->lgMotor * 257);
        effect.u.rumble.weak_magnitude = static_cast<uint16_t>(param->smMotor * 257);
        effect.replay.length = 5000;   // (renewed by the app while a page wants it)
        if (ioctl(d.fd, EVIOCSFF, &effect) == 0) {
            d.rumble_effect = effect.id;
            input_event play {};
            play.type = EV_FF;
            play.code = static_cast<uint16_t>(effect.id);
            play.value = 1;
            if (write(d.fd, &play, sizeof play) < 0) { }
        }
        break;
    }
    return 0;
}

// --- libSceMouse: every mouse as one ----------------------------------------------------------------------
int sceMouseInit(void)
{
    xw::input_start();
    return 0;
}

int sceMouseOpen(int32_t, int32_t, int32_t, const void *) { return 1; }

int sceMouseRead(int32_t handle, MouseData *data, int32_t count)
{
    if (handle != 1 || !data || count < 1)
        return -1;
    std::lock_guard<std::mutex> lock(state_lock);
    memset(data, 0, sizeof *data);
    data->timestamp = microseconds();
    data->connected = mouse_count > 0;
    if (!captured) {
        data->buttons = mouse_buttons | mouse_seen;
        data->x = mouse_dx;
        data->y = mouse_dy;
        data->wheel = mouse_wheel;
        data->tilt = mouse_tilt;
    }
    mouse_dx = mouse_dy = mouse_wheel = mouse_tilt = 0;
    mouse_seen = 0;
    return 1;
}

// --- libSceKeyboard: the keys held now --------------------------------------------------------------------
int sceKeyboardInit(void)
{
    xw::input_start();
    return 0;
}

int sceKeyboardOpen(int32_t, int32_t, int32_t, const void *) { return 1; }
int sceKeyboardClose(int32_t) { return 0; }

int sceKeyboardReadState(int32_t handle, KeyboardData *data)
{
    if (handle != 1 || !data)
        return -1;
    std::lock_guard<std::mutex> lock(state_lock);
    memset(data, 0, sizeof *data);
    data->timestamp = microseconds();
    data->connected = keyboard_count > 0;
    data->intercepted = captured;
    data->lights = key_lights;
    data->mods = key_mods;
    int n = 0;
    for (const int code : keys_held) {
        if (n < 16 && usage_of(code))
            data->keys[n++] = usage_of(code);
    }
    data->count = n;
    return 0;
}

// --- libSceIme's keyboard: key events with their characters ------------------------------------------------
int sceImeKeyboardOpen(int32_t, const ImeKeyboardParam *param)
{
    xw::input_start();
    std::lock_guard<std::mutex> lock(state_lock);
    ime_open = true;
    ime_arg = param ? param->arg : nullptr;
    ImeEvent e {};
    e.id = IME_OPENED;
    e.param.keyboards.user = 1;
    for (int i = 0; i < std::min(keyboard_count, 5); i++)
        e.param.keyboards.resource[i] = static_cast<uint32_t>(i + 1);
    ime_events.push_back(e);
    return 0;
}

int sceImeKeyboardClose(int32_t)
{
    std::lock_guard<std::mutex> lock(state_lock);
    ime_open = false;
    ime_events.clear();
    return 0;
}

int sceImeUpdate(ImeHandler handler)
{
    std::deque<ImeEvent> events;
    void *arg;
    {
        std::lock_guard<std::mutex> lock(state_lock);
        events.swap(ime_events);
        arg = ime_arg;
    }
    if (handler) {
        for (const ImeEvent &e : events)
            handler(arg, &e);
    }
    return 0;
}

} // extern "C"
