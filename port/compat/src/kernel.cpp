// XenonWeb compat: the PS4 kernel calls OrbisWeb makes (orbis/libkernel.h and the ones its sources
// declare themselves), on Linux.
//
// The PS4 splits memory into "direct" memory (the heaps, the GPU's) and a "flexible" pool the app's
// processes share; OrbisWeb measures both to stay clear of the PS4 freezing the app. Here there is one
// pool, the RAM: direct memory is anonymous mappings, its size the RAM's, and the flexible pool's free
// part is what Linux says is available (MemAvailable). The census (sceKernelVirtualQuery) walks
// /proc/self/maps.
#include "../include/orbis/libkernel.h"
#include "xw_internal.h"

#include <algorithm>
#include <cerrno>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <map>
#include <mutex>
#include <sys/mman.h>
#include <unistd.h>

namespace {

constexpr int ERROR_INVALID = static_cast<int>(0x80020016);   // SCE_KERNEL_ERROR_EINVAL
constexpr int ERROR_NOMEM = static_cast<int>(0x8002000c);     // SCE_KERNEL_ERROR_ENOMEM
constexpr int ERROR_TIMEDOUT = static_cast<int>(0x8002003c);  // SCE_KERNEL_ERROR_ETIMEDOUT

// /proc/meminfo's field in bytes (0 when missing)
size_t meminfo(const char *field)
{
    FILE *file = fopen("/proc/meminfo", "r");
    if (!file)
        return 0;
    char line[128];
    size_t value = 0;
    const size_t length = strlen(field);
    while (fgets(line, sizeof line, file)) {
        if (!strncmp(line, field, length) && line[length] == ':') {
            value = static_cast<size_t>(strtoull(line + length + 1, nullptr, 10)) << 10;
            break;
        }
    }
    fclose(file);
    return value;
}

// --- Direct memory: an allocation is a range of "physical" offsets, a mapping makes it real ------------
std::mutex direct_lock;
off_t next_physical = 0x10000000;
std::map<off_t, size_t> allocations;     // physical offset -> length
std::map<off_t, void *> mapped;          // physical offset -> where it is mapped

// An anonymous mapping of length at an address aligned to align (a power of two)
void *map_aligned(size_t length, size_t align, int prot)
{
    align = std::max<size_t>(align, static_cast<size_t>(sysconf(_SC_PAGESIZE)));
    const size_t padded = length + align;
    void *raw = mmap(nullptr, padded, prot, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (raw == MAP_FAILED)
        return nullptr;
    const uintptr_t start = reinterpret_cast<uintptr_t>(raw);
    const uintptr_t aligned = (start + align - 1) & ~(static_cast<uintptr_t>(align) - 1);
    if (aligned > start)
        munmap(raw, aligned - start);
    const uintptr_t end = aligned + length;
    const uintptr_t raw_end = start + padded;
    if (raw_end > end)
        munmap(reinterpret_cast<void *>(end), raw_end - end);
    return reinterpret_cast<void *>(aligned);
}

int linux_prot(int prot)
{
    // the PS4's CPU read 1, write 2, execute 4; the GPU's bits (0x10, 0x20) mean the CPU's here
    int p = 0;
    if (prot & 0x11)
        p |= PROT_READ;
    if (prot & 0x22)
        p |= PROT_WRITE;
    if (prot & 0x4)
        p |= PROT_EXEC;
    return p ? p : PROT_READ | PROT_WRITE;
}

// --- Event queues: the screen's vblank events (video_out.cpp posts them) -------------------------------
struct Equeue {
    std::mutex lock;
    std::condition_variable ready;
    std::deque<OrbisKernelEvent> events;
};

} // namespace

// (video_out.cpp) an event into a queue made here
void xw_equeue_post(OrbisKernelEqueue queue, const OrbisKernelEvent &event)
{
    auto *q = static_cast<Equeue *>(queue);
    {
        std::lock_guard<std::mutex> lock(q->lock);
        // a vblank nobody took is replaced by the newer one: the queue never grows
        if (!q->events.empty() && q->events.back().ident == event.ident && q->events.back().filter == event.filter)
            q->events.back() = event;
        else
            q->events.push_back(event);
    }
    q->ready.notify_all();
}

extern "C" {

int sceKernelCreateEqueue(OrbisKernelEqueue *queue, const char *)
{
    if (!queue)
        return ERROR_INVALID;
    *queue = new Equeue;
    return 0;
}

int sceKernelDeleteEqueue(OrbisKernelEqueue queue)
{
    delete static_cast<Equeue *>(queue);
    return 0;
}

int sceKernelWaitEqueue(OrbisKernelEqueue queue, OrbisKernelEvent *events, int count, int *out, OrbisKernelUseconds *timeout)
{
    auto *q = static_cast<Equeue *>(queue);
    if (!q || !events || count <= 0)
        return ERROR_INVALID;
    std::unique_lock<std::mutex> lock(q->lock);
    const auto have = [q] { return !q->events.empty(); };
    if (timeout) {
        if (!q->ready.wait_for(lock, std::chrono::microseconds(*timeout), have)) {
            if (out)
                *out = 0;
            return ERROR_TIMEDOUT;
        }
    } else {
        q->ready.wait(lock, have);
    }
    int n = 0;
    while (n < count && !q->events.empty()) {
        events[n++] = q->events.front();
        q->events.pop_front();
    }
    if (out)
        *out = n;
    return 0;
}

int sceKernelUsleep(unsigned int microseconds)
{
    usleep(microseconds);
    return 0;
}

// The console's kind: never the PS4 Pro
int sceKernelIsNeoMode(void) { return 0; }

// The system's version, for the log's first line: the kernel's release
int sceKernelGetSystemSwVersion(void *out)
{
    struct Version { size_t size; char text[0x1c]; uint32_t number; };
    auto *v = static_cast<Version *>(out);
    if (!v)
        return ERROR_INVALID;
    FILE *file = fopen("/proc/sys/kernel/osrelease", "r");
    char release[64] = "?";
    if (file) {
        if (fgets(release, sizeof release, file))
            release[strcspn(release, "\n")] = 0;
        fclose(file);
    }
    snprintf(v->text, sizeof v->text, "Linux %s", release);
    v->number = 0;
    return 0;
}

size_t sceKernelGetDirectMemorySize(void)
{
    const size_t total = meminfo("MemTotal");
    return total ? total : static_cast<size_t>(512) << 20;
}

int sceKernelAvailableFlexibleMemorySize(size_t *size)
{
    if (!size)
        return ERROR_INVALID;
    // what can be had without the OOM killer: free RAM and caches Linux gives back, and the compressed
    // swap's room
    *size = meminfo("MemAvailable") + meminfo("SwapFree") / 3;
    return 0;
}

// The PS4's per-process pool for kernel objects: Linux has none to run out of
int sceKernelInternalMemoryGetAvailableSize(size_t *size)
{
    if (size)
        *size = SIZE_MAX;
    return -1;
}

int sceKernelAllocateDirectMemory(off_t, off_t, size_t length, size_t align, int, off_t *physical)
{
    if (!physical || !length)
        return ERROR_INVALID;
    std::lock_guard<std::mutex> lock(direct_lock);
    align = std::max<size_t>(align, 4096);
    next_physical = (next_physical + static_cast<off_t>(align) - 1) & ~static_cast<off_t>(align - 1);
    *physical = next_physical;
    allocations[next_physical] = length;
    next_physical += static_cast<off_t>(length);
    return 0;
}

int sceKernelMapNamedDirectMemory(void **address, size_t length, int prot, int, off_t physical, size_t align, const char *)
{
    if (!address || !length)
        return ERROR_INVALID;
    void *at = map_aligned(length, align, linux_prot(prot));
    if (!at)
        return ERROR_NOMEM;
    std::lock_guard<std::mutex> lock(direct_lock);
    mapped[physical] = at;
    *address = at;
    return 0;
}

int sceKernelMapDirectMemory(void **address, size_t length, int prot, int flags, off_t physical, size_t align)
{
    return sceKernelMapNamedDirectMemory(address, length, prot, flags, physical, align, nullptr);
}

int sceKernelReleaseDirectMemory(off_t start, size_t length)
{
    std::lock_guard<std::mutex> lock(direct_lock);
    const auto it = mapped.find(start);
    if (it != mapped.end()) {
        munmap(it->second, length);
        mapped.erase(it);
    }
    allocations.erase(start);
    return 0;
}

int sceKernelReserveVirtualRange(void **address, size_t length, int, size_t align)
{
    if (!address || !length)
        return ERROR_INVALID;
    void *at = map_aligned(length, align, PROT_NONE);
    if (!at)
        return ERROR_NOMEM;
    *address = at;
    return 0;
}

// The mapping holding address: its range and protection (PS4 bits)
int sceKernelQueryMemoryProtection(void *address, void **start, void **end, uint32_t *protection)
{
    FILE *file = fopen("/proc/self/maps", "r");
    if (!file)
        return ERROR_INVALID;
    const uintptr_t a = reinterpret_cast<uintptr_t>(address);
    char line[512];
    int result = ERROR_INVALID;
    while (fgets(line, sizeof line, file)) {
        unsigned long lo = 0, hi = 0;
        char perms[5] = "";
        if (sscanf(line, "%lx-%lx %4s", &lo, &hi, perms) != 3)
            continue;
        if (a < lo || a >= hi)
            continue;
        if (start)
            *start = reinterpret_cast<void *>(lo);
        if (end)
            *end = reinterpret_cast<void *>(hi - 1);
        if (protection)
            *protection = (perms[0] == 'r' ? 1u : 0u) | (perms[1] == 'w' ? 2u : 0u) | (perms[2] == 'x' ? 4u : 0u);
        result = 0;
        break;
    }
    fclose(file);
    return result;
}

// sceKernelVirtualQuery's record (common/wisp_memory.cpp's WispVirtualQueryInfo: 72 bytes)
struct XwVirtualQueryInfo {
    uint64_t start, end, offset;
    int32_t protection, memory_type;
    uint8_t kind;   // 1 flexible, 2 direct, 4 stack
    char name[32];
    uint8_t pad[7];
};
static_assert(sizeof(XwVirtualQueryInfo) == 72, "sceKernelVirtualQuery's record");

// The mapping at address, or with flags 1 the first one from address on. Anonymous private memory
// counts as the flexible pool (what this process holds of the RAM); files and shared memory as shared.
int sceKernelVirtualQuery(const void *address, int flags, XwVirtualQueryInfo *info, size_t size)
{
    if (!info || size < sizeof *info)
        return ERROR_INVALID;
    FILE *file = fopen("/proc/self/maps", "r");
    if (!file)
        return ERROR_INVALID;
    const uintptr_t a = reinterpret_cast<uintptr_t>(address);
    char line[512];
    int result = ERROR_INVALID;
    while (fgets(line, sizeof line, file)) {
        unsigned long lo = 0, hi = 0, offset = 0, inode = 0;
        char perms[5] = "", dev[16] = "", path[400] = "";
        const int got = sscanf(line, "%lx-%lx %4s %lx %15s %lu %399[^\n]", &lo, &hi, perms, &offset, dev, &inode, path);
        if (got < 6)
            continue;
        if (hi <= a || (!(flags & 1) && lo > a))
            continue;
        memset(info, 0, sizeof *info);
        info->start = lo;
        info->end = hi;
        info->offset = offset;
        info->protection = (perms[0] == 'r' ? 1 : 0) | (perms[1] == 'w' ? 2 : 0) | (perms[2] == 'x' ? 4 : 0);
        const char *name = path;
        while (*name == ' ')
            name++;
        const bool anonymous = !inode && (!*name || name[0] == '[');
        if (anonymous && perms[3] == 'p')
            info->kind = 1;
        if (!strncmp(name, "[stack", 6))
            info->kind |= 4;
        const char *base = strrchr(name, '/');
        snprintf(info->name, sizeof info->name, "%s", base ? base + 1 : *name ? name : "anon");
        result = 0;
        break;
    }
    fclose(file);
    return result;
}

// Semaphores and event flags: OrbisWeb only creates them in the kernel-object census (not built here)
int sceKernelCreateSema(void **, const char *, uint32_t, int, int, const void *) { return ERROR_INVALID; }
int sceKernelDeleteSema(void *) { return 0; }
int sceKernelCreateEventFlag(void **, const char *, uint32_t, uint64_t, const void *) { return ERROR_INVALID; }
int sceKernelDeleteEventFlag(void *) { return 0; }

} // extern "C"
