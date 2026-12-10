// XenonWeb compat: options (xw_internal.h) and the shared helpers.
#include "xw_internal.h"

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>

namespace xw {
namespace {

std::once_flag loaded;
std::map<std::string, std::string> options;

std::string trim(const std::string &s)
{
    const size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos)
        return "";
    const size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

void load()
{
    // the stick's file first (XENONWEB_CONF names another), then the kernel command line over it
    const char *conf = getenv("XENONWEB_CONF");
    std::ifstream file(conf && *conf ? conf : "/data/xenonweb/xenonweb.conf");
    std::string line;
    while (std::getline(file, line)) {
        line = trim(line);
        if (line.empty() || line[0] == '#' || line[0] == ';')
            continue;
        const size_t eq = line.find('=');
        if (eq == std::string::npos)
            continue;
        options[trim(line.substr(0, eq))] = trim(line.substr(eq + 1));
    }
    std::ifstream cmdline("/proc/cmdline");
    std::string word;
    while (cmdline >> word) {
        if (word.rfind("xenonweb.", 0) != 0)
            continue;
        const size_t eq = word.find('=');
        if (eq == std::string::npos)
            options[word.substr(9)] = "1";
        else
            options[word.substr(9, eq - 9)] = word.substr(eq + 1);
    }
}

} // namespace

std::string option(const char *key, const char *fallback)
{
    std::call_once(loaded, load);
    const auto it = options.find(key);
    return it != options.end() && !it->second.empty() ? it->second : std::string(fallback);
}

int option_int(const char *key, int fallback)
{
    const std::string value = option(key, "");
    if (value.empty())
        return fallback;
    char *end = nullptr;
    const long v = strtol(value.c_str(), &end, 10);
    return end && end != value.c_str() ? static_cast<int>(v) : fallback;
}

double now()
{
    timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec / 1e9;
}

void log(const char *format, ...)
{
    char line[1024];
    va_list args;
    va_start(args, format);
    vsnprintf(line, sizeof line, format, args);
    va_end(args);
    fprintf(stderr, "xenon: %s\n", line);
}

std::string app_path(const char *ps4_path)
{
    // the image puts the app at /app0 itself; a test run points XENONWEB_APP0 at a folder of its own
    const char *app0 = getenv("XENONWEB_APP0");
    if (app0 && *app0 && !strncmp(ps4_path, "/app0", 5))
        return std::string(app0) + (ps4_path + 5);
    return ps4_path;
}

} // namespace xw
