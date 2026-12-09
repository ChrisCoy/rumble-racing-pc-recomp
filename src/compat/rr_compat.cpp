#include "rr/compat/rr_compat.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <map>
#include <set>
#include <unordered_map>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>
#endif

static void reset_arena_heap();         // defined with the arena heap below
static void install_ps2_trampolines();  // defined with the function-pointer tables below

namespace rr::compat {
#if defined(__INTPTR_MAX__) && __INTPTR_MAX__ == 0x7fffffff
#define RR_IMAGE_ARENA 1 /* 32-bit: the arena is the executable image (arena_image.c) */
#else
#define RR_IMAGE_ARENA 0
#endif

namespace {
bool g_ready = false;
[[maybe_unused]] constexpr size_t kArenaSize = size_t(kArenaEnd - kArenaBase);

template <class T> T rd(const uint8_t* p) {
    T v;
    std::memcpy(&v, p, sizeof(T));
    return v;
}
} // namespace

const MmioWindow kMmioWindows[] = {
    {0x10000000u, 0x00010000u}, // timers, IPU, GIF, VIF0/1, FIFOs, DMAC (0x1000xxxx)
    {0x11000000u, 0x00010000u}, // VU0/VU1 micro/data memory
    {0x12000000u, 0x00004000u}, // GS privileged registers
    {0x70000000u, 0x00004000u}, // scratchpad RAM (16 KB)
};
const unsigned kMmioWindowCount = sizeof(kMmioWindows) / sizeof(kMmioWindows[0]);

static void* map_fixed(uint32_t base, size_t size) {
    void* want = reinterpret_cast<void*>(uintptr_t(base));
#if defined(_WIN32)
    return VirtualAlloc(want, size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE) == want ? want : nullptr;
#else
#ifdef MAP_FIXED_NOREPLACE
    void* got = mmap(want, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
#else
    void* got = mmap(want, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
#endif
    if (got != want) { if (got != MAP_FAILED) munmap(got, size); return nullptr; }
    return got;
#endif
}

// The arena is backed by a shared section so the same pages can be mapped several times: PS2 kernel mirrors of RAM
// (0x20000000 = uncached, 0x30000000 = uncached accelerated) are used by the game as `ptr | 0x30000000`.
[[maybe_unused]] static const uint32_t kMirrors[] = {0x00000000u, 0x20000000u, 0x30000000u};
#if defined(_WIN32)
[[maybe_unused]] static HANDLE g_section = nullptr;
#else
static int g_fd = -1;
#endif

bool arena_init(std::string* err) {
    if (g_ready) return true;
    auto fail = [&](const char* m) {
        if (err) *err = m;
        arena_shutdown();
        return false;
    };
#if RR_IMAGE_ARENA
    {   // the image itself must cover [kArenaUsableBase, kArenaEnd): committed and writable (link arena_image.c first)
        MEMORY_BASIC_INFORMATION mbi;
        if (!VirtualQuery(reinterpret_cast<void*>(uintptr_t(kArenaUsableBase)), &mbi, sizeof mbi) || mbi.State != MEM_COMMIT ||
            (uintptr_t(mbi.BaseAddress) + mbi.RegionSize) < kArenaEnd)
            return fail("rr_compat: the 32-bit arena is missing: link src/compat/arena_image.c first with the RR_ARENA_LINK_OPTIONS");
        std::memset(reinterpret_cast<void*>(uintptr_t(kArenaUsableBase)), 0, kArenaEnd - kArenaUsableBase); // fresh RAM
    }
#elif defined(_WIN32)
    g_section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, DWORD(kArenaSize), nullptr);
    if (!g_section) return fail("rr_compat: cannot create the arena section");
    for (uint32_t m : kMirrors) {
        void* want = reinterpret_cast<void*>(uintptr_t(kArenaBase | m));
        if (MapViewOfFileEx(g_section, FILE_MAP_ALL_ACCESS, 0, 0, kArenaSize, want) != want)
            return fail("rr_compat: cannot map the arena at its fixed PS2 addresses (0x00100000-0x02000000 + mirrors)");
    }
#else
#if defined(__linux__)
    g_fd = memfd_create("rr_arena", 0);
#else
    g_fd = shm_open("/rr_arena", O_RDWR | O_CREAT | O_EXCL, 0600);
    if (g_fd >= 0) shm_unlink("/rr_arena");
#endif
    if (g_fd < 0 || ftruncate(g_fd, off_t(kArenaSize)) != 0) return fail("rr_compat: cannot create the arena backing file");
    for (uint32_t m : kMirrors) {
        void* want = reinterpret_cast<void*>(uintptr_t(kArenaBase | m));
#ifdef MAP_FIXED_NOREPLACE
        void* got = mmap(want, kArenaSize, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED_NOREPLACE, g_fd, 0);
#else
        void* got = mmap(want, kArenaSize, PROT_READ | PROT_WRITE, MAP_SHARED, g_fd, 0);
#endif
        if (got != want) {
            if (got != MAP_FAILED) munmap(got, kArenaSize);
            return fail("rr_compat: cannot map the arena at its fixed PS2 addresses");
        }
    }
#endif
    for (unsigned i = 0; i < kMmioWindowCount; ++i) {
        if (!map_fixed(kMmioWindows[i].base, kMmioWindows[i].size)) return fail("rr_compat: cannot map a hardware window");
    }
    g_ready = true;
    return true;
}

void arena_shutdown() {
    for (unsigned i = 0; i < kMmioWindowCount; ++i) {
        void* b = reinterpret_cast<void*>(uintptr_t(kMmioWindows[i].base));
#if defined(_WIN32)
        VirtualFree(b, 0, MEM_RELEASE);
#else
        munmap(b, kMmioWindows[i].size);
#endif
    }
#if !RR_IMAGE_ARENA
    for (uint32_t m : kMirrors) {
        void* v = reinterpret_cast<void*>(uintptr_t(kArenaBase | m));
#if defined(_WIN32)
        UnmapViewOfFile(v);
#else
        munmap(v, kArenaSize);
#endif
    }
#if defined(_WIN32)
    if (g_section) { CloseHandle(g_section); g_section = nullptr; }
#else
    if (g_fd >= 0) { close(g_fd); g_fd = -1; }
#endif
#endif
    reset_arena_heap();
    g_ready = false;
}

bool arena_ready() { return g_ready; }

bool run_on_arena_stack(void (*fn)(void*), void* arg) {
#if !RR_IMAGE_ARENA && defined(__x86_64__) && (defined(_WIN32) || defined(__linux__))
    if (!g_ready) { fn(arg); return false; }
    void* top = reinterpret_cast<void*>(uintptr_t(kStackTop));
#if defined(_WIN32)
    NT_TIB* tib = reinterpret_cast<NT_TIB*>(NtCurrentTeb());
    void* old_base = tib->StackBase;
    void* old_limit = tib->StackLimit;
    tib->StackBase = reinterpret_cast<void*>(uintptr_t(kStackTop + 0x10));
    tib->StackLimit = reinterpret_cast<void*>(uintptr_t(kStackBase));
#endif
    void (*f)(void*) = fn;
    void* a = arg;
#if defined(_WIN32)
    // Microsoft x64 ABI: first argument in rcx, 32 bytes of shadow space.
    __asm__ volatile(
        "mov %%rsp, %%rbx\n\t"
        "mov %0, %%rsp\n\t"
        "sub $32, %%rsp\n\t"
        "mov %2, %%rcx\n\t"
        "call *%1\n\t"
        "mov %%rbx, %%rsp\n\t"
        : : "r"(top), "r"(f), "r"(a)
        : "rbx", "rcx", "rdx", "r8", "r9", "r10", "r11", "rax", "memory", "cc");
    tib->StackBase = old_base;
    tib->StackLimit = old_limit;
#else
    __asm__ volatile(
        "mov %%rsp, %%rbx\n\t"
        "mov %0, %%rsp\n\t"
        "mov %2, %%rdi\n\t"
        "call *%1\n\t"
        "mov %%rbx, %%rsp\n\t"
        : : "r"(top), "r"(f), "r"(a)
        : "rbx", "rdi", "rsi", "rcx", "rdx", "r8", "r9", "r10", "r11", "rax", "memory", "cc");
#endif
    return true;
#else
    fn(arg); // 32-bit: every stack address is already a valid legacy pointer
    return RR_IMAGE_ARENA != 0;
#endif
}

bool arena_load_elf(const uint8_t* elf, size_t size, uint32_t* entry, std::string* err) {
    auto fail = [&](const char* m) {
        if (err) *err = m;
        return false;
    };
    if (!g_ready) return fail("rr_compat: arena not initialised");
    if (size < 0x34 || std::memcmp(elf, "\x7f" "ELF", 4) != 0 || elf[4] != 1 || elf[5] != 1)
        return fail("rr_compat: not a 32-bit little-endian ELF");
    const uint32_t e_entry = rd<uint32_t>(elf + 0x18);
    const uint32_t phoff = rd<uint32_t>(elf + 0x1C);
    const uint16_t phentsize = rd<uint16_t>(elf + 0x2A);
    const uint16_t phnum = rd<uint16_t>(elf + 0x2C);
    for (unsigned i = 0; i < phnum; ++i) {
        const size_t ph = size_t(phoff) + size_t(i) * phentsize;
        if (ph + 32 > size) return fail("rr_compat: truncated program headers");
        const uint32_t type = rd<uint32_t>(elf + ph);
        const uint32_t off = rd<uint32_t>(elf + ph + 4);
        const uint32_t vaddr = rd<uint32_t>(elf + ph + 8);
        const uint32_t filesz = rd<uint32_t>(elf + ph + 16);
        const uint32_t memsz = rd<uint32_t>(elf + ph + 20);
        if (type != 1 || memsz == 0) continue; // PT_LOAD only
        if (!in_arena(vaddr, memsz)) return fail("rr_compat: segment outside the arena");
        if (size_t(off) + filesz > size) return fail("rr_compat: segment data outside the file");
        {   // image arena: the first page (PE header) is read-only; PS2 data never lives there (only crt0 code)
            uint32_t skip = vaddr < kArenaUsableBase ? kArenaUsableBase - vaddr : 0;
            if (skip > memsz) skip = memsz;
            if (skip < filesz) std::memcpy(ptr<void>(vaddr + skip), elf + off + skip, filesz - skip);
            if (memsz > filesz) std::memset(ptr<uint8_t>(vaddr + (skip > filesz ? skip : filesz)), 0, memsz - (skip > filesz ? skip : filesz));
        }
    }
    install_ps2_trampolines();
    if (entry) *entry = e_entry;
    return true;
}

std::vector<uint8_t> arena_snapshot() {
    std::vector<uint8_t> out;
    if (!g_ready) return out;
    out.resize(kArenaSnapshotSize);
    std::memcpy(out.data(), ptr<void>(kArenaUsableBase), kArenaSnapshotSize);
    return out;
}

bool arena_restore(const std::vector<uint8_t>& snap) {
    if (!g_ready || snap.size() != kArenaSnapshotSize) return false;
    std::memcpy(ptr<void>(kArenaUsableBase), snap.data(), kArenaSnapshotSize);
    return true;
}

} // namespace rr::compat

// ---------------------------------------------------------------------------------------------
// Callback table
// ---------------------------------------------------------------------------------------------
namespace {
struct FnEntry { rr_fn_t fn; std::string name; };
std::vector<FnEntry>& table() {
    static std::vector<FnEntry> t(1); // slot 0 = null
    return t;
}
std::unordered_map<rr_fn_t, uint32_t>& index() {
    static std::unordered_map<rr_fn_t, uint32_t> m;
    return m;
}
} // namespace

extern "C" {
uint32_t rr_fn_register(rr_fn_t fn, const char* name) {
    if (!fn) return 0;
    if (auto it = index().find(fn); it != index().end()) return it->second;
    const uint32_t id = uint32_t(table().size());
    table().push_back({fn, name ? name : ""});
    index()[fn] = id;
    return id;
}
rr_fn_t rr_fn_get(uint32_t id) { return id < table().size() ? table()[id].fn : nullptr; }
uint32_t rr_fn_id(rr_fn_t fn) {
    auto it = index().find(fn);
    return it == index().end() ? 0 : it->second;
}
const char* rr_fn_name(uint32_t id) { return id < table().size() ? table()[id].name.c_str() : ""; }
void rr_fn_clear(void) {
    table().assign(1, FnEntry{nullptr, {}});
    index().clear();
}

// Keyed by the stub's name pointer (string literals in the generated stubs): no allocation per hit, so the hot
// per-frame stubs stay cheap and a watchdog snapshot lands in game code, not in the allocator.
static std::unordered_map<const char*, uint64_t>& stub_hits() {
    static std::unordered_map<const char*, uint64_t> s;
    return s;
}
static const char* g_last_stub = nullptr;
// Host stand-in for VU0 register vf8's stale w lane (see tools/legacy_common.py, car_update_chassis_physics).
extern "C" float rr_vu_vf8_w = 0.0f;
/* VU0 register file for the lqc2/sqc2 hand-offs legacy_common.py emulates (vf20..vf27 box-corner contract). */
extern "C" float rr_vu0_vf[32][4] = {};
void rr_stub_hit(const char* name) {
    g_last_stub = name;
    if (++stub_hits()[name] == 1 && !std::getenv("RR_STUB_QUIET")) std::fprintf(stderr, "[rr] stub called: %s\n", name);
}
unsigned rr_stub_report(const char** names, unsigned max) {
    unsigned n = 0;
    for (const auto& s : stub_hits()) {
        if (names && n < max) names[n] = s.first;
        ++n;
    }
    return n;
}
void rr_stub_reset(void) { stub_hits().clear(); g_last_stub = nullptr; }
const char* rr_stub_last(void) { return g_last_stub ? g_last_stub : ""; }
void rr_stub_dump_ranked(FILE* out, unsigned top) {
    std::vector<std::pair<uint64_t, const char*>> v;
    for (const auto& s : stub_hits()) v.push_back({s.second, s.first});
    std::sort(v.begin(), v.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    std::fprintf(out, "[rr] %zu distinct stubs hit (top %u by count):\n", v.size(), top);
    for (unsigned i = 0; i < v.size() && i < top; ++i)
        std::fprintf(out, "[rr]   %10llu  %s\n", static_cast<unsigned long long>(v[i].first), v[i].second);
    std::fflush(out);
}
}

// ---------------------------------------------------------------------------------------------
// Arena heap (legacy libc malloc/free)
// ---------------------------------------------------------------------------------------------
namespace {
constexpr uint32_t kHeapBase = 0x00250000u;
constexpr uint32_t kHeapEnd = rr::compat::kStackBase; // heap ends where the game stack begins
struct ArenaHeap {
    std::map<uint32_t, uint32_t> free_ranges{{kHeapBase, kHeapEnd - kHeapBase}}; // start -> size
    std::map<uint32_t, uint32_t> used;                                           // start -> size
};
ArenaHeap& heap() {
    static ArenaHeap h;
    return h;
}
} // namespace

static void reset_arena_heap() { heap() = ArenaHeap{}; }

#if !RR_IMAGE_ARENA
// 32-bit image builds link the game's own newlib malloc/free instead (sdk/libc in legacy_sources32.txt +
// src/game/overrides/ps2_heap_host.c): same block addresses as on the PS2, so RAM dumps compare word for word.
extern "C" {
void* rr_arena_malloc(unsigned size) {
    if (!rr::compat::arena_ready() || size == 0) return nullptr;
    const uint32_t want = (size + 15u) & ~15u;
    ArenaHeap& h = heap();
    for (auto it = h.free_ranges.begin(); it != h.free_ranges.end(); ++it) {
        if (it->second >= want) {
            const uint32_t start = it->first, rest = it->second - want;
            h.free_ranges.erase(it);
            if (rest) h.free_ranges[start + want] = rest;
            h.used[start] = want;
            return rr::compat::ptr<void>(start);
        }
    }
    return nullptr;
}
void rr_arena_free(void* p) {
    if (!p) return;
    ArenaHeap& h = heap();
    const uint32_t a = rr::compat::addr_of(p);
    auto u = h.used.find(a);
    if (u == h.used.end()) return;
    uint32_t start = a, size = u->second;
    h.used.erase(u);
    auto next = h.free_ranges.lower_bound(start);
    if (next != h.free_ranges.begin()) { // merge with the previous free range
        auto prev = std::prev(next);
        if (prev->first + prev->second == start) { start = prev->first; size += prev->second; h.free_ranges.erase(prev); }
    }
    if (next != h.free_ranges.end() && start + size == next->first) { // merge with the next one
        size += next->second;
        h.free_ranges.erase(next);
    }
    h.free_ranges[start] = size;
}
}
#endif

// ---------------------------------------------------------------------------------------------
// Function-pointer resolution / encoding
// ---------------------------------------------------------------------------------------------
namespace {
constexpr uint32_t kSyntheticFnBase = 0x7E000000u;
struct FnTables {
    std::unordered_map<uint32_t, void*> by_id;    // PS2 address or synthetic id -> host function
    std::unordered_map<void*, uint32_t> by_host;  // host function -> value stored in legacy memory
    uint32_t next_synthetic = kSyntheticFnBase;
};
FnTables& fn_tables() {
    static FnTables t;
    return t;
}
} // namespace

extern "C" {
void rr_fn_register_ps2(unsigned addr, void* fn) {
    fn_tables().by_id[addr] = fn;
    fn_tables().by_host[fn] = addr;
}

uint32_t rr_fn_encode(void* fn) {
    if (!fn) return 0;
    FnTables& t = fn_tables();
    auto it = t.by_host.find(fn);
    if (it != t.by_host.end()) return it->second;
    const uint32_t id = t.next_synthetic++;
    t.by_id[id] = fn;
    t.by_host[fn] = id;
    return id;
}

uint32_t rr_fn_ps2_of(void* fn) {
    const FnTables& t = fn_tables();
    auto it = t.by_host.find(fn);
    return it != t.by_host.end() && it->second < kSyntheticFnBase ? it->second : 0u;
}

void* rr_fn_resolve(uint32_t v) {
    if (v == 0) return nullptr;
    FnTables& t = fn_tables();
    auto it = t.by_id.find(v);
    if (it != t.by_id.end()) return it->second;
    if (v >= 0x00100000u && v < 0x0024B000u) { // a PS2 code address we have no host function for
        std::fprintf(stderr, "[rr] unresolved PS2 function pointer 0x%08x\n", v);
        return nullptr;
    }
    return reinterpret_cast<void*>(uintptr_t(v)); // legacy fallback: a raw host address that fits in 32 bits
}
}

// 32-bit image arena: PS2 code addresses (read from retail .data tables: class functions, callbacks...) lie inside the
// executable arena. Write `jmp rel32` at each known function's PS2 address so an indirect call through such a value
// lands in the native implementation (every function is >= 8 bytes, see symbols/function_map.csv).
static void install_ps2_trampolines() {
#if RR_IMAGE_ARENA
    unsigned n = 0;
    for (const auto& [addr, fn] : fn_tables().by_id) {
        if (addr < 0x00101000u || addr + 8 > 0x0024B000u) continue;
        uint8_t* p = reinterpret_cast<uint8_t*>(uintptr_t(addr));
        const uint32_t rel = uint32_t(reinterpret_cast<uintptr_t>(fn)) - (addr + 5);
        p[0] = 0xE9;
        std::memcpy(p + 1, &rel, 4);
        ++n;
    }
    (void)n;
#endif
}

