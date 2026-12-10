// XenonWeb compat: ps4-kit's diagnostics, on Linux (port/compat/src/kit.cpp). A process names the folder
// of its crash log; crashes write the signal and a backtrace there (crash.log).
#pragma once
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

// (a const at namespace scope has internal linkage unless declared extern: the declaration first)
#define PS4_DIAG_DATA_DIR(dir) \
    extern "C" const char *const xw_diag_data_dir; \
    extern "C" __attribute__((used)) const char *const xw_diag_data_dir = (dir)

void ps4_boot_trace(const char *line);
// Every thread's stack to path (as much as Linux can: this thread's, and the reason)
void ps4_dump_thread_stacks(const char *path, const char *reason);
// Names the calling thread for the hang reports (no-op beyond the thread's name)
void ps4_watch_thread(const char *name);
void ps4_hot_profiler_set_enabled(int enabled);

#ifdef __cplusplus
}
#endif
