#pragma once
// rr_compat: the transition layer that lets the decompiled PS2 C code (ps2-decomp/src/game) run natively.
//
// DESIGN: identity-mapped arena. The EE RAM range the game uses is reserved at the SAME virtual
// addresses it had on the PS2 ([0x00100000, 0x02000000)). A legacy 32-bit "pointer" is then literally
// a valid host pointer once zero-extended, so `D_001EAC04`, `GP32(off)` (gp = 0x001F16F0), `u32`
// pointer fields and `*(u32 *)(base + off)` idioms work unchanged, and the decomp's raw-offset style
// needs no rewriting. The arena is one contiguous block: snapshot/restore (replay, rollback netcode)
// is a memcpy. Only function pointers (8 bytes on the host) need the `rr_fn` id table below.
//
// Boundary: only src/game/ (and legacy-layout glue) may include this. src/platform and src/engine stay native.
#include <cstddef>
#include <cstdio>
#include <cstdint>
#include <string>
#include <vector>

namespace rr::compat {

constexpr uint32_t kArenaBase = 0x00100000u;  // first reserved PS2 address (game image base)
constexpr uint32_t kArenaEnd  = 0x02000000u;  // end of the 32 MB EE RAM
constexpr uint32_t kGameGp    = 0x001F16F0u;  // $gp of the retail executable
constexpr uint32_t kStackBase = 0x01F00000u;  // 1 MB game stack at the top of RAM (grows down from kStackTop)
constexpr uint32_t kStackTop  = 0x01FFFFF0u;

// 32-bit builds: the arena IS the executable image (src/compat/arena_image.c), so legacy pointers are native
// pointers, nothing is mapped at run time except the hardware windows, and there are no RAM mirrors / arena stack.
constexpr bool kImageArena = sizeof(void*) == 4;
// First usable arena address: in image mode the PE header page occupies 0x00100000..0x00101000 (read-only).
constexpr uint32_t kArenaUsableBase = kImageArena ? 0x00101000u : kArenaBase;
constexpr bool kHasRamMirrors = !kImageArena; // +0x20000000 / +0x30000000 aliases (64-bit builds only)

// Hardware windows backed by plain zeroed memory so legacy code that pokes PS2 MMIO (DMAC/GIF/VIF/GS regs,
// VU memory, scratchpad) neither crashes nor needs emulation: writes stick, status reads return what was written (0).
struct MmioWindow { uint32_t base, size; };
extern const MmioWindow kMmioWindows[];
extern const unsigned kMmioWindowCount;

// Reserve + commit the arena at its fixed address (zero-filled). Fails (with `err`) if the address range is taken.
bool arena_init(std::string* err = nullptr);
void arena_shutdown();
bool arena_ready();

// Copy the PT_LOAD segments of a retail ELF (SLUS_201.74) into the arena and zero its bss.
// Gives every `D_XXXXXXXX` / `GP32()` global its initial value. `entry` receives e_entry if non-null.
bool arena_load_elf(const uint8_t* elf, size_t size, uint32_t* entry = nullptr, std::string* err = nullptr);

// Whole-arena snapshot / restore (deterministic replay, rollback netcode, tests).
// Snapshot covers [kArenaUsableBase, kArenaEnd).
std::vector<uint8_t> arena_snapshot();
constexpr size_t kArenaSnapshotSize = size_t(kArenaEnd - kArenaUsableBase);
bool arena_restore(const std::vector<uint8_t>& snap);

// Run `fn(arg)` on the arena-resident game stack: legacy code casts addresses of locals to u32 (`(u32)&buf`), which
// only survives if the stack itself lives below 4 GB inside the arena. All entry points into legacy code that may
// touch the stack must go through this. Returns false if unsupported on this platform (fn is then called directly).
bool run_on_arena_stack(void (*fn)(void*), void* arg);

inline bool in_arena(uint32_t addr, size_t len = 1) {
    return addr >= kArenaBase && size_t(addr) + len <= kArenaEnd;
}
// Typed access to an arena address (identity mapping): no translation, just a cast.
template <class T> inline T* ptr(uint32_t addr) { return reinterpret_cast<T*>(uintptr_t(addr)); }
inline uint32_t addr_of(const void* p) { return uint32_t(reinterpret_cast<uintptr_t>(p)); }

} // namespace rr::compat

// ---- Callback table: legacy structs store function pointers as u32 ids (C linkage for the game code) ----
extern "C" {
typedef void (*rr_fn_t)(void);
// Register a native function; returns a stable id (> 0). Re-registering the same pointer returns its id.
uint32_t rr_fn_register(rr_fn_t fn, const char* name);
// Look up a function by id (nullptr if unknown / 0).
rr_fn_t rr_fn_get(uint32_t id);
// Id of a registered function, 0 if it was never registered.
uint32_t rr_fn_id(rr_fn_t fn);
const char* rr_fn_name(uint32_t id);
void rr_fn_clear(void); // tests

// Arena-backed malloc/free for the legacy "libc" (heap_sys_alloc/free): returns addresses inside the arena
// (valid as 32-bit legacy pointers). Region [0x00250000, 0x01FF0000), first fit, 16-byte aligned.
// NOTE: bookkeeping lives on the host side, so arena_snapshot() alone does not capture heap state yet.
void* rr_arena_malloc(unsigned size);
void rr_arena_free(void* p);

// Function-pointer values stored in legacy memory are 32-bit: host function addresses (the legacy exe sits below
// 4 GB) pass through unchanged; PS2 code addresses (0x00100000..0x0024B000, e.g. from retail .data tables) are mapped
// through a table registered by the generated legacy_fntable.c (address from symbols/function_map.csv).
void rr_fn_register_ps2(unsigned addr, void* fn);
void* rr_fn_resolve(uint32_t value);
// Inverse: the 32-bit value to store in legacy memory for a host function (its PS2 address when known, else a
// synthetic id in 0x7E000000.. registered on the spot). Never assumes the image sits below 4 GB (ASLR is on).
uint32_t rr_fn_encode(void* fn);
// Lookup only (registers nothing): the PS2 address of a host function, 0 when it has none (tests/rr_trace.cpp).
uint32_t rr_fn_ps2_of(void* fn);

// Called by generated stubs of legacy functions that are not ported yet (see tools/gen_link_support.py).
void rr_stub_hit(const char* name);
// Number of distinct stubs hit so far; `names` (optional) receives up to `max` names.
unsigned rr_stub_report(const char** names, unsigned max);
void rr_stub_reset(void);
// Name of the most recently hit stub ("" if none); ranked hit counts (descending) to `out`.
const char* rr_stub_last(void);
void rr_stub_dump_ranked(FILE* out, unsigned top);
}
