// Nintendo Switch (libnx) guest address space.
//
// The recompiled code reaches guest memory as base + 32-bit address, so the port needs one 4 GB window at a fixed
// host address in which pages appear and disappear as the title allocates (Linux: mmap PROT_NONE + mprotect;
// Windows: VirtualAlloc). Horizon has no lazily committed reservations, and the kernel refuses ordinary heap as the
// source of svcMapProcessMemory (0xD401, invalid memory state; seen on hardware). What it accepts, also seen on
// hardware, is code memory: a heap block moved with svcMapProcessCodeMemory and made RW, then aliased with
// svcMapProcessMemory on our own process handle. Everything here is built from that one combination:
//   - the 4 GB (+ slack) window is reserved in libnx's virtual memory manager (virtmem), nothing is mapped yet;
//   - the console's physical memory (0x80000000 contiguous and 0xF0000000 write-combined views) is one code-memory
//     block aliased into both places, so a write through one view shows in the other;
//   - committed pages come from a pool of 64 MB code-memory segments and are aliased into the window page run by
//     page run; decommitted pages are unmapped and go back to the pool.
//
// Needs the process handle from the loader (Atmosphère's hbloader provides it) and enough memory: launch through
// title takeover (hold R on a game) rather than the album applet.
#include <switch.h>

#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <unordered_map>
#include <vector>

#include "core/log.h"

namespace switch_mem {
namespace {

constexpr uint64_t kPage = 0x1000;
constexpr uint64_t kSegment = 64ull << 20;  // pool growth step

uint8_t* g_window = nullptr;
Handle g_self = INVALID_HANDLE;

std::mutex g_lock;
std::vector<uint64_t> g_free_pages;            // code-memory pages ready for reuse
uint64_t g_bump = 0, g_bump_end = 0;           // the newest segment's untouched tail
std::unordered_map<uint32_t, uint64_t> g_src;  // guest page -> pool page aliased there
std::atomic<uint64_t> g_committed_bytes{0};
uint64_t g_pool_bytes = 0;
uint32_t g_logged_commits = 0;

// A heap block of size bytes, moved to a reserved address as code memory and made RW. Returns its new address, 0
// on failure (logged).
uint64_t MakeCodeBlock(uint64_t size, const char* what) {
    void* heap = std::aligned_alloc(kPage, size);
    if (!heap) {
        LOGE("memory: no heap for %s (%llu MB); launch through title takeover", what,
             (unsigned long long)(size >> 20));
        return 0;
    }
    virtmemLock();
    void* at = virtmemFindAslr(size, 0x1000);
    VirtmemReservation* r = at ? virtmemAddReservation(at, size) : nullptr;
    virtmemUnlock();
    if (!r) {
        std::free(heap);
        LOGE("memory: no address space for %s", what);
        return 0;
    }
    const uint64_t dst = reinterpret_cast<uint64_t>(at);
    Result rc = svcMapProcessCodeMemory(g_self, dst, reinterpret_cast<uint64_t>(heap), size);
    if (R_SUCCEEDED(rc)) rc = svcSetProcessMemoryPermission(g_self, dst, size, Perm_Rw);
    if (R_FAILED(rc)) {
        LOGE("memory: making %s code memory failed (0x%X)", what, rc);
        return 0;
    }
    std::memset(reinterpret_cast<void*>(dst), 0, size);
    return dst;
}

bool Grow() {
    const uint64_t seg = MakeCodeBlock(kSegment, "a page pool segment");
    if (!seg) return false;
    g_bump = seg;
    g_bump_end = seg + kSegment;
    g_pool_bytes += kSegment;
    LOGI("memory: page pool %llu MB", (unsigned long long)(g_pool_bytes >> 20));
    return true;
}

uint64_t TakePage() {
    if (g_bump < g_bump_end) {
        const uint64_t p = g_bump;
        g_bump += kPage;
        return p;
    }
    if (!g_free_pages.empty()) {
        const uint64_t p = g_free_pages.back();
        g_free_pages.pop_back();
        return p;
    }
    return Grow() ? TakePage() : 0;
}

}  // namespace

// reserves [base, base + size) and maps phys_size bytes of shared memory at base + view_a and base + view_b
uint8_t* Reserve(uint64_t size, uint32_t view_a, uint32_t view_b, uint32_t phys_size) {
    g_self = envGetOwnProcessHandle();
    if (g_self == INVALID_HANDLE) {
        LOGE("memory: the loader gave no process handle; start the game from hbmenu under Atmosphère");
        return nullptr;
    }
    virtmemLock();
    void* window = virtmemFindAslr(size, 0x10000);
    VirtmemReservation* reservation = window ? virtmemAddReservation(window, size) : nullptr;
    virtmemUnlock();
    if (!reservation) {
        LOGE("memory: no free 0x%llX byte range in the address space", (unsigned long long)size);
        return nullptr;
    }
    g_window = static_cast<uint8_t*>(window);

    const uint64_t phys = MakeCodeBlock(phys_size, "the console's physical memory");
    if (!phys) return nullptr;
    for (uint32_t view : {view_a, view_b}) {
        const Result rc = svcMapProcessMemory(g_window + view, g_self, phys, phys_size);
        if (R_FAILED(rc)) {
            LOGE("memory: mapping the physical memory view at %08X failed (0x%X)", view, rc);
            return nullptr;
        }
    }
    LOGI("memory: physical memory %u MB at %08X and %08X", phys_size >> 20, view_a, view_b);
    // bring-up: both views must reach the same bytes, reading and writing
    {
        volatile uint32_t* a = reinterpret_cast<volatile uint32_t*>(g_window + view_a + 0x100);
        volatile uint32_t* b = reinterpret_cast<volatile uint32_t*>(g_window + view_b + 0x100);
        volatile uint32_t* s = reinterpret_cast<volatile uint32_t*>(phys + 0x100);
        LOGI("memory: probing the views");
        *a = 0x12345678u;
        const uint32_t via_b = *b, via_src = *s;
        *b = 0;
        LOGI("memory: view test %s (b=%08X src=%08X)", via_b == 0x12345678u && via_src == 0x12345678u ? "ok" : "FAILED",
             via_b, via_src);
    }
    return g_window;
}

// maps fresh zeroed pages over the guest pages [first, end) that is_committed reports missing
bool Commit(uint32_t first, uint64_t end, bool (*is_committed)(uint32_t page_va)) {
    std::lock_guard lock(g_lock);
    uint64_t va = first;
    uint32_t runs = 0;
    while (va < end) {
        if (is_committed(uint32_t(va))) {
            va += kPage;
            continue;
        }
        // a run of missing guest pages backed by consecutive pool pages: one kernel call
        const uint64_t run_va = va;
        const uint64_t run_src = TakePage();
        if (!run_src) {
            LOGE("memory: out of memory committing %08llX (pool %llu MB)", (unsigned long long)va,
                 (unsigned long long)(g_pool_bytes >> 20));
            return false;
        }
        g_src[uint32_t(va >> 12)] = run_src;
        uint64_t run_len = kPage;
        va += kPage;
        while (va < end && !is_committed(uint32_t(va)) && g_bump == run_src + run_len && g_bump < g_bump_end) {
            g_src[uint32_t(va >> 12)] = TakePage();
            run_len += kPage;
            va += kPage;
        }
        std::memset(reinterpret_cast<void*>(run_src), 0, run_len);
        const Result rc = svcMapProcessMemory(g_window + run_va, g_self, run_src, run_len);
        if (R_FAILED(rc)) {
            LOGE("memory: commit %08llX+%llX failed (0x%X)", (unsigned long long)run_va, (unsigned long long)run_len,
                 rc);
            return false;
        }
        g_committed_bytes += run_len;
        runs++;
    }
    if (g_logged_commits < 48) {  // bring-up: the first commits show the pattern
        g_logged_commits++;
        LOGI("memory: commit %08X..%08llX, %u run(s), %llu MB committed", first, (unsigned long long)end, runs,
             (unsigned long long)(g_committed_bytes.load() >> 20));
    }
    return true;
}

// unmaps the committed guest pages in [first, end) and returns their pool pages
void Decommit(uint32_t first, uint64_t end) {
    std::lock_guard lock(g_lock);
    for (uint64_t va = first; va < end; va += kPage) {
        auto it = g_src.find(uint32_t(va >> 12));
        if (it == g_src.end()) continue;
        const Result rc = svcUnmapProcessMemory(g_window + va, g_self, it->second, kPage);
        if (R_FAILED(rc)) {
            LOG_FIRST(8, "memory: decommit %08llX failed (0x%X)", (unsigned long long)va, rc);
            continue;
        }
        g_free_pages.push_back(it->second);
        g_src.erase(it);
        g_committed_bytes -= kPage;
    }
}

uint64_t CommittedBytes() { return g_committed_bytes.load(); }

// whether the host page at p is mapped and readable right now (the kernel's answer, not our bookkeeping)
bool Readable(const void* p) {
    MemoryInfo info{};
    u32 page = 0;
    if (R_FAILED(svcQueryMemory(&info, &page, reinterpret_cast<uint64_t>(p)))) return false;
    return info.type != MemType_Unmapped && (info.perm & Perm_R);
}

}  // namespace switch_mem
