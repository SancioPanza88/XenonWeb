// XenonWeb compat: the PS4's keyboard dialog (orbis/ImeDialog.h), drawn by XenonWeb over the frame.
//
// On the PS4 the system draws its own keyboard over the app and takes the controller while it is up;
// OrbisWeb opens it for the address bar and for text fields (ui/shell/keyboard.cpp) and polls its status
// every frame. Here the dialog has the controller and the USB keyboard meanwhile (input.cpp gives the app
// a still controller), runs its input on each poll, and is drawn by the presenter (video_out.cpp) over
// whatever the app shows.
//
// Controller: the D-pad or the left stick move between keys, A types the key, B deletes, X a space,
// Y shift, LB/RB move the cursor, LT the symbols, RT the accented letters, START confirms, BACK cancels.
// A USB keyboard types into the field (Enter confirms, Esc cancels).
#include "../include/orbis/ImeDialog.h"
#include "xw_internal.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <linux/input.h>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#define STB_TRUETYPE_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#include "stb_truetype.h"

namespace {

// --- The dialog's state ----------------------------------------------------------------------------------
std::mutex lock;
OrbisDialogStatus status = ORBIS_DIALOG_STATUS_NONE;
int end_status = ORBIS_DIALOG_OK;
char16_t *out_buffer = nullptr;   // the app's buffer, written when the dialog ends with OK
uint32_t max_length = 255;
bool password = false;
std::u32string title;
std::u32string text;
size_t cursor = 0;
int page = 0;                     // 0 letters, 1 symbols, 2 accented letters
bool shift = false;
int row = 1, col = 0;             // the key selected
bool italian = true;

// --- Keys -----------------------------------------------------------------------------------------------
enum Special { NONE = 0, SHIFT, SYMBOLS, ACCENTS, SPACE, DOTCOM, SLASH, BACKSPACE, OK };
struct Key {
    char32_t ch = 0;
    Special special = NONE;
    int width = 1;                // in key widths (the bottom row's are wider)
};

const char32_t *const LETTERS[4] = { U"1234567890", U"qwertyuiop", U"asdfghjkl@", U"zxcvbnm,." };
const char32_t *const SYMBOLS_ROWS[4] = { U"!\"#$%&/()=", U"+-*_:;'?~|", U"<>[]{}\\^`°", U"€£§¿¡«»…·" };
const char32_t *const ACCENT_ROWS[4] = { U"àèéìíòóùúç", U"ÀÈÉÌÍÒÓÙÚÇ", U"äëïöüñßâêî", U"ôûãõåæøœ¡" };

std::vector<Key> keys_of_row(int r)
{
    std::vector<Key> keys;
    if (r < 4) {
        if (r == 3)
            keys.push_back({ 0, SHIFT, 1 });
        const char32_t *chars = page == 0 ? LETTERS[r] : page == 1 ? SYMBOLS_ROWS[r] : ACCENT_ROWS[r];
        for (const char32_t *c = chars; *c; c++) {
            char32_t ch = *c;
            if (page == 0 && shift && ch >= U'a' && ch <= U'z')
                ch = ch - U'a' + U'A';
            keys.push_back({ ch, NONE, 1 });
        }
        return keys;
    }
    keys.push_back({ 0, SYMBOLS, 1 });
    keys.push_back({ 0, ACCENTS, 1 });
    keys.push_back({ 0, SPACE, 3 });
    keys.push_back({ 0, DOTCOM, 1 });
    keys.push_back({ 0, SLASH, 1 });
    keys.push_back({ 0, BACKSPACE, 1 });
    keys.push_back({ 0, OK, 2 });
    return keys;
}

constexpr int ROWS = 5;

// --- Editing ----------------------------------------------------------------------------------------------
void insert(const std::u32string &s)
{
    for (char32_t c : s) {
        if (text.size() >= max_length)
            break;
        text.insert(text.begin() + static_cast<std::ptrdiff_t>(cursor), c);
        cursor++;
    }
}

void backspace()
{
    if (cursor > 0) {
        text.erase(cursor - 1, 1);
        cursor--;
    }
}

void finish(int how)
{
    end_status = how;
    if (how == ORBIS_DIALOG_OK && out_buffer) {
        // UTF-16, as the app's buffer is (surrogate pairs past U+FFFF)
        size_t n = 0;
        for (char32_t c : text) {
            if (n + 2 >= max_length + 1)
                break;
            if (c >= 0x10000) {
                c -= 0x10000;
                out_buffer[n++] = static_cast<char16_t>(0xd800 + (c >> 10));
                out_buffer[n++] = static_cast<char16_t>(0xdc00 + (c & 0x3ff));
            } else {
                out_buffer[n++] = static_cast<char16_t>(c);
            }
        }
        out_buffer[n] = 0;
    }
    status = ORBIS_DIALOG_STATUS_STOPPED;
    xw::input_set_captured(false);
}

void press_selected()
{
    const std::vector<Key> keys = keys_of_row(row);
    const Key &k = keys[static_cast<size_t>(std::min<int>(col, static_cast<int>(keys.size()) - 1))];
    switch (k.special) {
    case NONE:
        insert(std::u32string(1, k.ch));
        if (shift && page == 0)
            shift = false;   // (one capital, as a phone's keyboard)
        break;
    case SHIFT: shift = !shift; break;
    case SYMBOLS: page = page == 1 ? 0 : 1; break;
    case ACCENTS: page = page == 2 ? 0 : 2; break;
    case SPACE: insert(U" "); break;
    case DOTCOM: insert(U".com"); break;
    case SLASH: insert(U"/"); break;
    case BACKSPACE: backspace(); break;
    case OK: finish(ORBIS_DIALOG_OK); break;
    }
}

// --- The controller: presses, and repeats while held ---------------------------------------------------------
struct Repeat {
    bool held = false;
    double next = 0;
    // true on the press, then after 0.4 s twelve times a second
    bool fire(bool now_held, double t)
    {
        if (!now_held) {
            held = false;
            return false;
        }
        if (!held) {
            held = true;
            next = t + 0.4;
            return true;
        }
        if (t >= next) {
            next = t + 1.0 / 12;
            return true;
        }
        return false;
    }
};
Repeat r_up, r_down, r_left, r_right, r_b, r_lb, r_rb;
xw::PadSnapshot last;

void move(int dr, int dc)
{
    if (dr) {
        // the same place across, in the new row's widths
        const std::vector<Key> from = keys_of_row(row);
        int x = 0;
        for (int i = 0; i < col && i < static_cast<int>(from.size()); i++)
            x += from[static_cast<size_t>(i)].width;
        row = (row + dr + ROWS) % ROWS;
        const std::vector<Key> to = keys_of_row(row);
        int at = 0, c = 0;
        for (; c < static_cast<int>(to.size()) - 1 && at + to[static_cast<size_t>(c)].width <= x; c++)
            at += to[static_cast<size_t>(c)].width;
        col = c;
    }
    if (dc) {
        const int n = static_cast<int>(keys_of_row(row).size());
        col = (col + dc + n) % n;
    }
}

// One poll's input; true if the dialog changed (drawn again)
bool run_input()
{
    bool changed = false;
    const double t = xw::now();
    const xw::PadSnapshot p = xw::pad_snapshot();
    const auto pressed = [&](bool now, bool before) { return now && !before; };
    if (r_up.fire(p.up || p.ly < -0.6f, t)) { move(-1, 0); changed = true; }
    if (r_down.fire(p.down || p.ly > 0.6f, t)) { move(1, 0); changed = true; }
    if (r_left.fire(p.left || p.lx < -0.6f, t)) { move(0, -1); changed = true; }
    if (r_right.fire(p.right || p.lx > 0.6f, t)) { move(0, 1); changed = true; }
    if (pressed(p.a, last.a)) { press_selected(); changed = true; }
    if (r_b.fire(p.b, t)) { backspace(); changed = true; }
    if (pressed(p.x, last.x)) { insert(U" "); changed = true; }
    if (pressed(p.y, last.y)) { shift = !shift; changed = true; }
    if (r_lb.fire(p.lb, t) && cursor > 0) { cursor--; changed = true; }
    if (r_rb.fire(p.rb, t) && cursor < text.size()) { cursor++; changed = true; }
    if (pressed(p.lt > 0.5f, last.lt > 0.5f)) { page = page == 1 ? 0 : 1; changed = true; }
    if (pressed(p.rt > 0.5f, last.rt > 0.5f)) { page = page == 2 ? 0 : 2; changed = true; }
    if (pressed(p.start, last.start) && status == ORBIS_DIALOG_STATUS_RUNNING) { finish(ORBIS_DIALOG_OK); changed = true; }
    if (pressed(p.back, last.back) && status == ORBIS_DIALOG_STATUS_RUNNING) { finish(ORBIS_DIALOG_CANCEL); changed = true; }
    last = p;
    // the USB keyboard
    xw::TypedKey k;
    while (status == ORBIS_DIALOG_STATUS_RUNNING && xw::input_take_typed(k)) {
        changed = true;
        if (k.ch) {
            insert(std::u32string(1, k.ch));
            continue;
        }
        switch (k.key) {
        case KEY_BACKSPACE: backspace(); break;
        case KEY_DELETE: if (cursor < text.size()) text.erase(cursor, 1); break;
        case KEY_LEFT: if (cursor > 0) cursor--; break;
        case KEY_RIGHT: if (cursor < text.size()) cursor++; break;
        case KEY_HOME: cursor = 0; break;
        case KEY_END: cursor = text.size(); break;
        case KEY_ENTER: case KEY_KPENTER: finish(ORBIS_DIALOG_OK); break;
        case KEY_ESC: finish(ORBIS_DIALOG_CANCEL); break;
        default: changed = false; break;
        }
    }
    return changed;
}

// --- Drawing (into the frame: 32-bit values 0xAARRGGBB, as OrbisWeb's) -------------------------------------
struct Font {
    bool loaded = false;
    std::vector<unsigned char> data;
    stbtt_fontinfo info {};
};
Font font;

struct Glyph {
    int w = 0, h = 0, xoff = 0, yoff = 0, advance = 0;
    std::vector<unsigned char> alpha;
};
std::map<std::pair<char32_t, int>, Glyph> glyphs;

void load_font()
{
    if (font.loaded)
        return;
    font.loaded = true;
    for (const char *path : { "/app0/fonts/Roboto-Regular.ttf", "/app0/wisp/fonts/LiberationSans-Regular.ttf" }) {
        const std::string p = xw::app_path(path);
        FILE *file = fopen(p.c_str(), "rb");
        if (!file)
            continue;
        fseek(file, 0, SEEK_END);
        const long size = ftell(file);
        fseek(file, 0, SEEK_SET);
        font.data.resize(static_cast<size_t>(std::max(0L, size)));
        const size_t got = fread(font.data.data(), 1, font.data.size(), file);
        fclose(file);
        if (got == font.data.size() && stbtt_InitFont(&font.info, font.data.data(), stbtt_GetFontOffsetForIndex(font.data.data(), 0)))
            return;
        font.data.clear();
    }
    xw::log("keyboard: no font for the on-screen keyboard's letters");
}

const Glyph &glyph(char32_t c, int px)
{
    const auto key = std::make_pair(c, px);
    auto it = glyphs.find(key);
    if (it != glyphs.end())
        return it->second;
    Glyph g;
    if (!font.data.empty()) {
        const float scale = stbtt_ScaleForPixelHeight(&font.info, static_cast<float>(px));
        int advance = 0, lsb = 0;
        stbtt_GetCodepointHMetrics(&font.info, static_cast<int>(c), &advance, &lsb);
        g.advance = static_cast<int>(std::lround(advance * scale));
        unsigned char *bitmap = stbtt_GetCodepointBitmap(&font.info, scale, scale, static_cast<int>(c), &g.w, &g.h, &g.xoff, &g.yoff);
        if (bitmap) {
            g.alpha.assign(bitmap, bitmap + static_cast<size_t>(g.w) * g.h);
            stbtt_FreeBitmap(bitmap, nullptr);
        }
    }
    return glyphs.emplace(key, std::move(g)).first->second;
}

struct Canvas {
    uint32_t *pixels;
    int width, height, stride;   // stride in pixels

    void blend(int x, int y, uint32_t color, uint32_t coverage)
    {
        if (x < 0 || y < 0 || x >= width || y >= height || !coverage)
            return;
        uint32_t &d = pixels[static_cast<size_t>(y) * stride + x];
        const uint32_t a = ((color >> 24) * coverage + 127) / 255;
        const uint32_t w = a + (a >> 7);   // 0-256
        const uint32_t iw = 256 - w;
        const uint32_t rb = (((d & 0x00ff00ffu) * iw + (color & 0x00ff00ffu) * w) >> 8) & 0x00ff00ffu;
        const uint32_t g = (((d & 0x0000ff00u) * iw + (color & 0x0000ff00u) * w) >> 8) & 0x0000ff00u;
        d = 0xff000000u | rb | g;
    }

    void rect(int x, int y, int w, int h, uint32_t color, int radius = 0)
    {
        for (int j = 0; j < h; j++) {
            for (int i = 0; i < w; i++) {
                uint32_t coverage = 255;
                if (radius) {
                    // the corners rounded (one pixel of edge smoothing)
                    const int cx = i < radius ? radius - i : i >= w - radius ? i - (w - radius - 1) : 0;
                    const int cy = j < radius ? radius - j : j >= h - radius ? j - (h - radius - 1) : 0;
                    if (cx && cy) {
                        const float d = std::sqrt(static_cast<float>(cx * cx + cy * cy)) - radius;
                        if (d >= 1)
                            continue;
                        if (d > 0)
                            coverage = static_cast<uint32_t>((1 - d) * 255);
                    }
                }
                blend(x + i, y + j, color, coverage);
            }
        }
    }

    int text_width(const std::u32string &s, int px)
    {
        int w = 0;
        for (char32_t c : s)
            w += glyph(c, px).advance;
        return w;
    }

    // Text with its baseline at y, clipped to [clip0, clip1) across
    int text(int x, int y, const std::u32string &s, int px, uint32_t color, int clip0 = 0, int clip1 = 1 << 30)
    {
        for (char32_t c : s) {
            const Glyph &g = glyph(c, px);
            for (int j = 0; j < g.h; j++) {
                for (int i = 0; i < g.w; i++) {
                    const int gx = x + g.xoff + i;
                    if (gx >= clip0 && gx < clip1)
                        blend(gx, y + g.yoff + j, color, g.alpha[static_cast<size_t>(j) * g.w + i]);
                }
            }
            x += g.advance;
        }
        return x;
    }
};

std::u32string label_of(const Key &k)
{
    switch (k.special) {
    case NONE: return std::u32string(1, k.ch);
    case SHIFT: return italian ? U"Maiusc" : U"Shift";
    case SYMBOLS: return page == 1 ? U"abc" : U"?123";
    case ACCENTS: return page == 2 ? U"abc" : U"àèé";
    case SPACE: return italian ? U"spazio" : U"space";
    case DOTCOM: return U".com";
    case SLASH: return U"/";
    case BACKSPACE: return italian ? U"Canc" : U"Del";
    case OK: return U"OK";
    }
    return U"";
}

bool draw(uint8_t *bgra, int width, int height, int stride_bytes)
{
    std::lock_guard<std::mutex> guard(lock);
    if (status != ORBIS_DIALOG_STATUS_RUNNING)
        return false;
    load_font();
    Canvas c { reinterpret_cast<uint32_t *>(bgra), width, height, stride_bytes / 4 };
    const int px = 34;
    const int pw = 1560, ph = 556;
    const int px0 = (width - pw) / 2, py0 = height - ph - 40;
    // the page dimmed (halved: a shift is cheaper than a blend on the Xenon), the panel
    for (int y = 0; y < height; y++) {
        uint32_t *line = c.pixels + static_cast<size_t>(y) * c.stride;
        for (int x = 0; x < width; x++)
            line[x] = ((line[x] >> 1) & 0x7f7f7f7fu) | 0xff000000u;
    }
    c.rect(px0, py0, pw, ph, 0xf21c2026u, 18);
    c.text(px0 + 36, py0 + 48, title, 28, 0xffaab4c0u);
    // the field and its text, scrolled to keep the cursor in sight
    const int fx = px0 + 30, fy = py0 + 66, fw = pw - 60, fh = 64;
    c.rect(fx, fy, fw, fh, 0xff2b3038u, 10);
    std::u32string shown = password ? std::u32string(text.size(), U'•') : text;
    const int before = c.text_width(shown.substr(0, cursor), px);
    const int scroll = std::max(0, before - (fw - 40));
    const int tx = fx + 16 - scroll;
    c.text(tx, fy + 45, shown, px, 0xffffffffu, fx + 8, fx + fw - 8);
    c.rect(tx + before, fy + 12, 3, fh - 24, 0xff5b8cffu);
    // the keys
    const int ky0 = fy + fh + 22, kh = 62, gap = 8;
    const int unit = (fw - 9 * gap) / 10;
    for (int r = 0; r < ROWS; r++) {
        const std::vector<Key> keys = keys_of_row(r);
        int total = 0;
        for (const Key &k : keys)
            total += k.width * unit + (k.width - 1) * gap;
        total += (static_cast<int>(keys.size()) - 1) * gap;
        int x = fx + (fw - total) / 2;
        const int y = ky0 + r * (kh + gap);
        for (size_t i = 0; i < keys.size(); i++) {
            const Key &k = keys[i];
            const int w = k.width * unit + (k.width - 1) * gap;
            const bool selected = r == row && static_cast<int>(i) == std::min<int>(col, static_cast<int>(keys.size()) - 1);
            const bool lit = (k.special == SHIFT && shift) || (k.special == SYMBOLS && page == 1) || (k.special == ACCENTS && page == 2);
            const uint32_t fill = selected ? 0xff5b8cffu : lit ? 0xff3d5a8au : k.special == OK ? 0xff2f6f4fu : k.special ? 0xff353b45u : 0xff2b3038u;
            c.rect(x, y, w, kh, fill, 8);
            const std::u32string label = label_of(k);
            const int lpx = k.special && label.size() > 2 ? 26 : 32;
            c.text(x + (w - c.text_width(label, lpx)) / 2, y + kh / 2 + lpx / 3, label, lpx, 0xffffffffu);
            x += w + gap;
        }
    }
    const std::u32string hint = italian
        ? U"A scrivi   B cancella   X spazio   Y maiuscole   LB/RB cursore   LT simboli   RT accenti   START conferma   BACK annulla"
        : U"A type   B delete   X space   Y shift   LB/RB cursor   LT symbols   RT accents   START done   BACK cancel";
    c.text(px0 + (pw - c.text_width(hint, 22)) / 2, py0 + ph - 16, hint, 22, 0xff8a94a0u);
    return true;
}

std::u32string from_utf16(const char16_t *s, size_t max)
{
    std::u32string out;
    for (size_t i = 0; s && s[i] && i < max; i++) {
        char32_t c = s[i];
        if (c >= 0xd800 && c < 0xdc00 && s[i + 1] >= 0xdc00 && s[i + 1] < 0xe000) {
            c = 0x10000 + ((c - 0xd800) << 10) + (s[i + 1] - 0xdc00);
            i++;
        }
        out += c;
    }
    return out;
}

} // namespace

extern "C" {

int sceCommonDialogInitialize(void) { return 0; }

int sceImeDialogInit(const OrbisImeDialogSetting *setting, const void *)
{
    if (!setting)
        return static_cast<int>(0x80bc0002);
    {
        std::lock_guard<std::mutex> guard(lock);
        if (status == ORBIS_DIALOG_STATUS_RUNNING)
            return static_cast<int>(0x80bc0004);   // (busy)
        italian = xw::option("lang", "it") == "it";
        out_buffer = reinterpret_cast<char16_t *>(setting->inputTextBuffer);
        max_length = setting->maxTextLength ? setting->maxTextLength : 255;
        password = setting->option & 0x4;
        title = from_utf16(reinterpret_cast<const char16_t *>(setting->title), 128);
        text = from_utf16(out_buffer, max_length);
        cursor = text.size();
        page = 0;
        shift = false;
        row = 1;
        col = 0;
        status = ORBIS_DIALOG_STATUS_RUNNING;
        end_status = ORBIS_DIALOG_OK;
        last = xw::pad_snapshot();   // (the press that opened it does not type)
    }
    xw::input_set_captured(true);
    xw::video_set_overlay(draw);
    return 0;
}

OrbisDialogStatus sceImeDialogGetStatus(void)
{
    bool changed;
    OrbisDialogStatus now;
    {
        std::lock_guard<std::mutex> guard(lock);
        if (status != ORBIS_DIALOG_STATUS_RUNNING)
            return status;
        changed = run_input();
        now = status;
    }
    if (now != ORBIS_DIALOG_STATUS_RUNNING)
        xw::video_set_overlay(nullptr);
    else if (changed)
        xw::video_refresh();
    return now;
}

int sceImeDialogGetResult(OrbisDialogResult *result)
{
    if (!result)
        return static_cast<int>(0x80bc0002);
    std::lock_guard<std::mutex> guard(lock);
    memset(result, 0, sizeof *result);
    result->endstatus = end_status;
    return 0;
}

int sceImeDialogTerm(void)
{
    {
        std::lock_guard<std::mutex> guard(lock);
        status = ORBIS_DIALOG_STATUS_NONE;
    }
    xw::input_set_captured(false);
    xw::video_set_overlay(nullptr);
    return 0;
}

} // extern "C"
