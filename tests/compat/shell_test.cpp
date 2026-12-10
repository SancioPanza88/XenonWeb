// XenonWeb: OrbisWeb's own shell (ui/shell/screen.cpp, keyboard.cpp) on the compat library, run on a
// PowerPC (big-endian) Linux user emulator. The screen goes to a file (XW_SCREEN_DUMP) at the TV's size
// (XW_SCREEN_SIZE): the test draws as OrbisWeb draws (32-bit values 0xAARRGGBB), flips, and checks the
// colours that come out; then it opens the keyboard dialog over it and keeps that picture too.
//
//   tests/compat/run.sh
#include "keyboard.h"
#include "screen.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unistd.h>
#include <vector>

namespace {

int failures = 0;

void check(bool ok, const char *what)
{
    printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    failures += !ok;
}

bool wait_shown()
{
    for (int i = 0; i < 500 && shell::screen_flip_pending(); i++)
        usleep(10000);
    usleep(200000);   // (the dump is written after the flip is counted)
    return !shell::screen_flip_pending();
}

// The dump's pixel (x, y) as R, G, B
bool pixel(const char *path, int x, int y, int rgb[3])
{
    FILE *f = fopen(path, "rb");
    if (!f)
        return false;
    int w = 0, h = 0, max = 0;
    if (fscanf(f, "P6 %d %d %d", &w, &h, &max) != 3 || x >= w || y >= h) {
        fclose(f);
        return false;
    }
    fgetc(f);
    fseek(f, static_cast<long>(y) * w * 3 + x * 3, SEEK_CUR);
    unsigned char p[3];
    const bool got = fread(p, 1, 3, f) == 3;
    fclose(f);
    for (int i = 0; i < 3; i++)
        rgb[i] = p[i];
    return got;
}

bool near(const int rgb[3], int r, int g, int b)
{
    return abs(rgb[0] - r) < 24 && abs(rgb[1] - g) < 24 && abs(rgb[2] - b) < 24;
}

} // namespace

int main()
{
    setvbuf(stdout, nullptr, _IOLBF, 0);
    const char *dump = getenv("XW_SCREEN_DUMP");
    if (!dump) {
        fprintf(stderr, "XW_SCREEN_DUMP not set\n");
        return 2;
    }
    int ow = 1920, oh = 1080;
    if (const char *size = getenv("XW_SCREEN_SIZE"))
        sscanf(size, "%dx%d", &ow, &oh);

    check(shell::screen_open(), "screen_open");
    uint32_t *back = shell::screen_back_buffer();
    for (int y = 0; y < shell::SCREEN_H; y++) {
        for (int x = 0; x < shell::SCREEN_W; x++) {
            uint32_t p = 0xff000000u | ((x * 255 / 1919) << 16) | ((y * 255 / 1079) << 8) | 0x40u;
            if (y >= 100 && y < 400) {
                if (x >= 100 && x < 400) p = 0xffff0000u;        // red
                if (x >= 500 && x < 800) p = 0xff00ff00u;        // green
                if (x >= 900 && x < 1200) p = 0xff0000ffu;       // blue
                if (x >= 1300 && x < 1600) p = 0xffffffffu;      // white
            }
            back[static_cast<size_t>(y) * shell::SCREEN_W + x] = p;
        }
    }
    shell::screen_flip();
    check(wait_shown(), "the flip is shown");
    const auto at = [&](int x, int y) { return std::make_pair(x * ow / 1920, y * oh / 1080); };
    int rgb[3];
    struct { int x, y, r, g, b; const char *name; } cases[] = {
        { 250, 250, 255, 0, 0, "red square is red" },
        { 650, 250, 0, 255, 0, "green square is green" },
        { 1050, 250, 0, 0, 255, "blue square is blue" },
        { 1450, 250, 255, 255, 255, "white square is white" },
        { 1900, 1070, 252, 252, 64, "gradient corner (bottom right) is yellow" },
    };
    for (const auto &c : cases) {
        const auto p = at(c.x, c.y);
        const bool got = pixel(dump, p.first, p.second, rgb);
        char what[160];
        snprintf(what, sizeof what, "%s (%d,%d,%d)", c.name, rgb[0], rgb[1], rgb[2]);
        check(got && near(rgb, c.r, c.g, c.b), what);
    }
    std::string base(dump);
    if (system(("cp " + base + " " + base + ".frame.ppm").c_str())) { }

    // the keyboard dialog over the same frame
    check(shell::keyboard_open("Search or type an address", "https://example.com/pagina"), "keyboard_open");
    std::string text;
    bool open = true;
    for (int i = 0; i < 20; i++) {
        open &= shell::keyboard_poll(text) == 0;
        usleep(50000);
    }
    check(open, "the keyboard stays open while nothing is pressed");
    usleep(800000);
    const auto field = at(960, 650);
    check(pixel(dump, field.first, field.second, rgb), "the dump after the keyboard opened");
    if (system(("cp " + base + " " + base + ".keyboard.ppm").c_str())) { }
    printf("%s\n", failures ? "FAILED" : "PASSED");
    return failures ? 1 : 0;
}
