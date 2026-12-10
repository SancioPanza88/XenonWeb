// XenonWeb compat: ps4-kit's runtime calls (ps4_kit.h, ps4_kit_diag.h) on Linux. The PS4's memory
// pools and its thread priorities have no equal here: the heap is glibc's, priorities become nice
// values, and a crash writes the signal and a backtrace to the process's diagnostics folder
// (PS4_DIAG_DATA_DIR, as the kit's crash.log).
#include "../include/ps4_kit.h"
#include "../include/ps4_kit_diag.h"
#include "xw_internal.h"

#include <algorithm>
#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <execinfo.h>
#include <fcntl.h>
#include <malloc.h>
#include <mutex>
#include <string>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <vector>

// The process's diagnostics folder (PS4_DIAG_DATA_DIR in its main source); weak, and never constant-folded:
// a process without one has none
extern "C" __attribute__((weak)) const char *const xw_diag_data_dir;

namespace {

// PS4 priorities (256 highest - 767 lowest, 700 the default of a game's threads) as nice values
int nice_for(int priority)
{
    return std::clamp((priority - 480) / 20, -10, 15);
}

void set_nice(pid_t tid, int priority)
{
    setpriority(PRIO_PROCESS, static_cast<id_t>(tid), nice_for(priority));
}

// Threads named later get their priority as WebKit names them (WebKit patch 0050): a watcher thread
// looks every 2 s
std::mutex named_lock;
std::vector<std::pair<std::string, int>> named;

void apply_named()
{
    DIR *dir = opendir("/proc/self/task");
    if (!dir)
        return;
    while (dirent *entry = readdir(dir)) {
        if (entry->d_name[0] == '.')
            continue;
        char path[64], comm[32] = "";
        snprintf(path, sizeof path, "/proc/self/task/%s/comm", entry->d_name);
        const int fd = open(path, O_RDONLY | O_CLOEXEC);
        if (fd < 0)
            continue;
        const ssize_t n = read(fd, comm, sizeof comm - 1);
        close(fd);
        if (n <= 0)
            continue;
        comm[n] = 0;
        if (char *nl = strchr(comm, '\n'))
            *nl = 0;
        std::lock_guard<std::mutex> lock(named_lock);
        for (const auto &rule : named) {
            // (Linux keeps 15 characters of a thread's name)
            if (!strncmp(rule.first.c_str(), comm, 15)) {
                set_nice(atoi(entry->d_name), rule.second);
                break;
            }
        }
    }
    closedir(dir);
}

// --- Crashes --------------------------------------------------------------------------------------------
char crash_path[256];

void on_crash(int signal_number, siginfo_t *info, void *)
{
    // (async-signal-safe calls only: open, write, backtrace_symbols_fd)
    const int fd = crash_path[0] ? open(crash_path, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644) : -1;
    char line[160];
    const int n = snprintf(line, sizeof line, "--- XenonWeb: pid %d stopped by signal %d (%s) at address %p\n",
        static_cast<int>(getpid()), signal_number, strsignal(signal_number), info ? info->si_addr : nullptr);
    void *frames[64];
    const int count = backtrace(frames, 64);
    for (int out : { fd, 2 }) {
        if (out < 0)
            continue;
        if (write(out, line, static_cast<size_t>(n)) < 0) { }
        backtrace_symbols_fd(frames, count, out);
    }
    if (fd >= 0)
        close(fd);
    // the default action (a core, or the end) as without this handler
    signal(signal_number, SIG_DFL);
    raise(signal_number);
}

__attribute__((constructor)) void install_crash_log()
{
    const char *const *dir = &xw_diag_data_dir;
    if (dir && *dir && **dir) {
        mkdir(*dir, 0777);
        snprintf(crash_path, sizeof crash_path, "%s/crash.log", *dir);
    }
    struct sigaction action {};
    action.sa_sigaction = on_crash;
    action.sa_flags = SA_SIGINFO | SA_ONSTACK | SA_RESETHAND;
    sigemptyset(&action.sa_mask);
    for (int s : { SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT })
        sigaction(s, &action, nullptr);
}

} // namespace

extern "C" {

void ps4_kit_set_min_thread_stack(size_t) { }
void ps4_kit_set_default_thread_stack(size_t) { }
void ps4_kit_set_thread_stacks_from_heap(int) { }
void ps4_kit_set_exit_ends_process_only(int) { }

void ps4_kit_set_thread_priority(int priority)
{
    set_nice(static_cast<pid_t>(syscall(SYS_gettid)), priority);
}

void ps4_kit_set_thread_priority_by_name(const char *name, int priority)
{
    if (!name)
        return;
    static std::once_flag started;
    {
        std::lock_guard<std::mutex> lock(named_lock);
        named.emplace_back(name, priority);
    }
    std::call_once(started, [] {
        pthread_t thread;
        pthread_attr_t attr;
        pthread_attr_init(&attr);
        pthread_attr_setstacksize(&attr, 64 << 10);
        pthread_create(&thread, &attr, [](void *) -> void * {
            prctl(PR_SET_NAME, "xw priorities");
            for (;;) {
                apply_named();
                sleep(2);
            }
            return nullptr;
        }, nullptr);
        pthread_attr_destroy(&attr);
    });
    apply_named();
}

void ps4_kit_exit(int code)
{
    fflush(nullptr);
    _exit(code);
}

const char *ps4_kit_exec_source(void) { return "Linux (Xbox 360)"; }

// The JIT's executable memory: Linux maps it (but this build has no PowerPC JIT yet)
int ps4_exec_probe(void) { return 10; }

void ps4rt_heap_report(char *out, size_t size)
{
    const struct mallinfo2 info = mallinfo2();
    snprintf(out, size, "glibc heap: %zu MiB in use, %zu MiB from the system", info.uordblks >> 20,
        (info.arena + info.hblkhd) >> 20);
}

const char *ps4rt_heap_source(void) { return "glibc malloc"; }

size_t ps4_heap_in_use_mib(size_t *reserved_mib)
{
    const struct mallinfo2 info = mallinfo2();
    if (reserved_mib)
        *reserved_mib = (info.arena + info.hblkhd) >> 20;
    return (info.uordblks + info.hblkhd) >> 20;
}

void ps4_hot_profiler_set_enabled(int enabled)
{
    if (enabled)
        xw::log("the hot-spot profiler is the PS4 kit's: not on the Xbox 360 (use perf)");
}

void ps4_boot_trace(const char *line)
{
    fprintf(stderr, "boot: %s\n", line);
}

void ps4_watch_thread(const char *) { }

void ps4_dump_thread_stacks(const char *path, const char *reason)
{
    // Linux has no call that walks another thread's stack from here: the reason, the threads' names and
    // states, and this thread's own stack
    FILE *file = fopen(path, "a");
    if (!file)
        return;
    time_t t = time(nullptr);
    char when[64];
    strftime(when, sizeof when, "%Y-%m-%d %H:%M:%S", gmtime(&t));
    fprintf(file, "--- %s UTC, pid %d: %s\n", when, static_cast<int>(getpid()), reason ? reason : "");
    if (DIR *dir = opendir("/proc/self/task")) {
        while (dirent *entry = readdir(dir)) {
            if (entry->d_name[0] == '.')
                continue;
            char p[96], stat[512] = "";
            snprintf(p, sizeof p, "/proc/self/task/%s/stat", entry->d_name);
            if (FILE *f = fopen(p, "r")) {
                if (!fgets(stat, sizeof stat, f))
                    stat[0] = 0;
                fclose(f);
            }
            fprintf(file, "thread %s\n", stat);
        }
        closedir(dir);
    }
    void *frames[64];
    const int count = backtrace(frames, 64);
    fflush(file);
    backtrace_symbols_fd(frames, count, fileno(file));
    fclose(file);
}

} // extern "C"

// child/child_main.cpp's kernel-object census (v00.41) measures the PS4's internal memory: not here
extern "C" void wisp_kobj_census_start(void) { }
// ui/gpu_space.c gives the PS4 GPU's address space back before a restart: nothing to give here
extern "C" void ps4_release_gpu_space(void) { }
