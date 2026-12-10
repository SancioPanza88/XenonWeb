// XenonWeb compat: the PS4's system service, user service and system modules, on Linux.
//
// Local processes: the PS4 starts a program of the app with one socket to its parent and nothing else
// (common/wisp_handoff.cpp says HELLO, START, READY over it). Here the same is fork and exec, with the
// child's end of that socket as descriptor 3 (where the handoff looks) and every other descriptor closed.
#include "../include/orbis/Sysmodule.h"
#include "../include/orbis/SystemService.h"
#include "../include/orbis/UserService.h"
#include "xw_internal.h"

#include <algorithm>
#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <mutex>
#include <string>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

namespace {

constexpr int ERROR_NO_ROOM = static_cast<int>(0x80aa0008);   // "7 local processes already"
constexpr int ERROR_FAILED = static_cast<int>(0x80aa0001);
constexpr int MAX_LOCALS = 7;                                  // the PS4's own limit, kept

std::mutex locals_lock;
pid_t locals[MAX_LOCALS] = {};

// A child that ended is reaped as soon as it is seen (the handoff notices its socket closing)
void reap()
{
    std::lock_guard<std::mutex> lock(locals_lock);
    for (pid_t &pid : locals) {
        if (pid > 0 && waitpid(pid, nullptr, WNOHANG) == pid)
            pid = 0;
    }
}

void start_reaper()
{
    static std::once_flag started;
    std::call_once(started, [] {
        pthread_t thread;
        pthread_attr_t attr;
        pthread_attr_init(&attr);
        pthread_attr_setstacksize(&attr, 64 << 10);
        pthread_create(&thread, &attr, [](void *) -> void * {
            prctl(PR_SET_NAME, "xw reaper");
            for (;;) {
                reap();
                sleep(1);
            }
            return nullptr;
        }, nullptr);
        pthread_attr_destroy(&attr);
    });
}

// Closes every descriptor from 4 on (after fork, before exec: a system call, safe in a forked child of a
// process with threads)
void close_from_4()
{
#ifdef SYS_close_range
    if (syscall(SYS_close_range, 4u, ~0u, 0u) == 0)
        return;
#endif
    const long max = sysconf(_SC_OPEN_MAX);
    for (long fd = 4; fd < (max > 0 ? max : 1024); fd++)
        close(static_cast<int>(fd));
}

} // namespace

extern "C" {

// --- System modules: everything is linked in -----------------------------------------------------------
int sceSysmoduleLoadModule(uint16_t) { return 0; }
int sceSysmoduleLoadModuleInternal(uint32_t) { return 0; }

// --- One user --------------------------------------------------------------------------------------------
int sceUserServiceInitialize(const void *) { return 0; }
int sceUserServiceGetInitialUser(OrbisUserServiceUserId *user)
{
    if (!user)
        return -1;
    *user = 1;
    return 0;
}

// --- The system service ----------------------------------------------------------------------------------
int sceSystemServiceHideSplashScreen(void) { return 0; }

// The Display Area setting: xenonweb.conf's margin (percent of the screen kept at its edges, 0-15; for a
// TV that crops the picture)
int sceSystemServiceGetDisplaySafeAreaInfo(void *info)
{
    if (!info)
        return -1;
    const int margin = std::clamp(xw::option_int("margin", 0), 0, 15);
    *static_cast<float *>(info) = 1.0f - margin / 100.0f;
    return 0;
}

// System parameters: the time zone (4, minutes east of UTC) and summer time (5) from xenonweb.conf's
// timezone (an IANA name such as Europe/Rome; UTC by default); the language (1) from lang
int sceSystemServiceParamGetInt(int32_t id, int32_t *value)
{
    if (!value)
        return -1;
    if (id == 4 || id == 5) {
        const std::string zone = xw::option("timezone", "UTC");
        const std::string tz = ":" + zone;
        const char *old = getenv("TZ");
        const std::string saved = old ? old : "";
        setenv("TZ", tz.c_str(), 1);
        tzset();
        const time_t t = time(nullptr);
        struct tm local {};
        localtime_r(&t, &local);
        if (old)
            setenv("TZ", saved.c_str(), 1);
        else
            unsetenv("TZ");
        tzset();
        const int summer = local.tm_isdst > 0;
        *value = id == 5 ? summer : static_cast<int32_t>(local.tm_gmtoff / 60 - (summer ? 60 : 0));
        return 0;
    }
    if (id == 1) {
        // the PS4's language numbers: 1 English (US), 2 French, 3 Spanish, 4 German, 5 Italian
        const std::string lang = xw::option("lang", "it");
        *value = lang == "fr" ? 2 : lang == "es" ? 3 : lang == "de" ? 4 : lang == "it" ? 5 : 1;
        return 0;
    }
    return -1;
}

// Runs another program of the app in this one's place (a restart: "/app0/eboot.bin")
int sceSystemServiceLoadExec(const char *path, char *const argv[])
{
    const std::string program = xw::app_path(path);
    fflush(nullptr);
    char *const none[] = { const_cast<char *>(program.c_str()), nullptr };
    execv(program.c_str(), argv && argv[0] ? argv : none);
    xw::log("restart: %s did not start (%s)", program.c_str(), strerror(errno));
    return -1;
}

// The app's id: this process's
int sceSystemServiceGetAppIdOfBigApp(void) { return static_cast<int>(getpid()); }

// Starts path as a local process. param (common/wisp_handoff.cpp): its size, then the child's end of the
// socket to its parent. Returns the local id (0-6).
int sceSystemServiceAddLocalProcess(int, const char *path, const char *const *argv, const void *param)
{
    start_reaper();
    reap();
    const uint32_t *p = static_cast<const uint32_t *>(param);
    const int child_socket = p ? static_cast<int>(p[1]) : -1;
    int slot = -1;
    {
        std::lock_guard<std::mutex> lock(locals_lock);
        for (int i = 0; i < MAX_LOCALS; i++) {
            if (locals[i] <= 0) {
                slot = i;
                break;
            }
        }
    }
    if (slot < 0)
        return ERROR_NO_ROOM;
    const std::string program = xw::app_path(path);
    std::vector<char *> args;
    args.push_back(const_cast<char *>(program.c_str()));
    for (const char *const *a = argv; a && *a; a++)
        args.push_back(const_cast<char *>(*a));
    args.push_back(nullptr);
    // the environment as this process has it, and where the parent socket is (made before fork: the
    // child calls nothing that allocates)
    std::vector<std::string> env_strings;
    for (char **e = environ; e && *e; e++) {
        if (strncmp(*e, "XENONWEB_PARENT_SOCKET=", 23))
            env_strings.emplace_back(*e);
    }
    env_strings.emplace_back("XENONWEB_PARENT_SOCKET=3");
    std::vector<char *> env;
    for (std::string &e : env_strings)
        env.push_back(e.data());
    env.push_back(nullptr);

    const pid_t pid = fork();
    if (pid < 0)
        return ERROR_FAILED;
    if (pid == 0) {
        // the child: its parent socket as descriptor 3, nothing else inherited (the PS4's way)
        if (child_socket >= 0) {
            if (child_socket != 3) {
                dup2(child_socket, 3);
                close(child_socket);
            }
            fcntl(3, F_SETFD, 0);
        }
        close_from_4();
        // the child ends with the UI (a restart, a crash): no web process left holding memory
        prctl(PR_SET_PDEATHSIG, SIGKILL);
        execve(program.c_str(), args.data(), env.data());
        _exit(127);
    }
    {
        std::lock_guard<std::mutex> lock(locals_lock);
        locals[slot] = pid;
    }
    xw::log("local process %d: %s, pid %d", slot, program.c_str(), static_cast<int>(pid));
    return slot;
}

int sceSystemServiceKillLocalProcess(int, int local)
{
    if (local < 0 || local >= MAX_LOCALS)
        return -1;
    pid_t pid;
    {
        std::lock_guard<std::mutex> lock(locals_lock);
        pid = locals[local];
        locals[local] = 0;
    }
    if (pid > 0) {
        kill(pid, SIGKILL);
        waitpid(pid, nullptr, 0);
    }
    return 0;
}

// Child: the socket to its parent (descriptor 3, sceSystemServiceAddLocalProcess)
int sceSystemServiceGetParentSocket(void)
{
    const char *fd = getenv("XENONWEB_PARENT_SOCKET");
    return fd ? atoi(fd) : 3;
}

} // extern "C"
