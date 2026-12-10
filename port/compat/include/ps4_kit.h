// XenonWeb compat: the ps4-kit runtime calls OrbisWeb makes, on Linux (port/compat/src/kit.cpp).
// The PS4's memory pools don't exist here: the heap is glibc's, thread stacks are Linux's.
#pragma once
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { PS4_KIT_HEAP_DIRECT_FIRST = 0, PS4_KIT_HEAP_FLEXIBLE_FIRST = 1 };
typedef struct ps4_kit_heap_options {
    const char *log_tag;
    int source_order;
    size_t direct_max;
    size_t flexible_max;
    size_t overflow_direct_max;
} ps4_kit_heap_options;

void ps4_kit_set_min_thread_stack(size_t bytes);
void ps4_kit_set_default_thread_stack(size_t bytes);
void ps4_kit_set_thread_stacks_from_heap(int on);
void ps4_kit_set_thread_priority(int priority);
void ps4_kit_set_thread_priority_by_name(const char *name, int priority);
void ps4_kit_set_exit_ends_process_only(int on);
void ps4_kit_exit(int code) __attribute__((noreturn));
const char *ps4_kit_exec_source(void);
int ps4_exec_probe(void);
void ps4rt_heap_report(char *out, size_t size);
const char *ps4rt_heap_source(void);
size_t ps4_heap_in_use_mib(size_t *reserved_mib);
void ps4_hot_profiler_set_enabled(int enabled);

#ifdef __cplusplus
}
#endif
