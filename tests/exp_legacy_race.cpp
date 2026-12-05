// Experiment (not a ctest): boot the real decompiled engine and run game_mode_init for a race.
// Usage: rr_legacy_exp [a0] [a1]   (RR_DISC_DIR must point at the extracted disc)
#include "rr/compat/rr_compat.h"
#include "rr/platform/fs.h"

#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <iostream>

#ifdef RR_LEGACY_TRACE_HOOKS
// Crash tracing: ring buffer of the last entered legacy functions (build with -DRR_LEGACY_TRACE=ON).
static void* g_ring[64];
static unsigned g_ring_pos;
extern "C" __attribute__((no_instrument_function)) void __cyg_profile_func_enter(void* fn, void*) { g_ring[g_ring_pos++ & 63] = fn; }
extern "C" __attribute__((no_instrument_function)) void __cyg_profile_func_exit(void*, void*) {}
static void on_crash(int) {
    std::fprintf(stderr, "[exp] CRASH. last functions entered (oldest first):\n");
    for (unsigned i = 0; i < 64; ++i) {
        void* f = g_ring[(g_ring_pos + i) & 63];
        if (f) std::fprintf(stderr, "  %p\n", f);
    }
    std::fflush(stderr);
    std::_Exit(3);
}
#endif

extern "C" {
void engine_init(void);
void game_mode_init(int a0, int a1);
}

int main(int argc, char** argv) {
    const char* dir = std::getenv("RR_DISC_DIR");
    if (!dir) { std::cerr << "set RR_DISC_DIR\n"; return 2; }
    const int a0 = argc > 1 ? std::atoi(argv[1]) : 0;
    const int a1 = argc > 2 ? std::atoi(argv[2]) : 0;
#ifdef RR_LEGACY_TRACE_HOOKS
    std::signal(SIGSEGV, on_crash);
    std::fprintf(stderr, "[exp] anchor engine_init=%p\n", reinterpret_cast<void*>(&engine_init));
#endif
    std::string err;
    rr::platform::FileSystem fs;
    std::vector<uint8_t> elf;
    if (!fs.mount_dir(dir) || !fs.read_all("SLUS_201.74", elf)) { std::cerr << "cannot read ELF\n"; return 2; }
    if (!rr::compat::arena_init(&err) || !rr::compat::arena_load_elf(elf.data(), elf.size(), nullptr, &err)) {
        std::cerr << err << "\n";
        return 2;
    }
    std::cerr << "[exp] engine_init\n";
    engine_init();
    std::cerr << "[exp] game_mode_init(" << a0 << ", " << a1 << ")\n";
    game_mode_init(a0, a1);
    std::cerr << "[exp] game_mode_init returned; stubs hit: " << rr_stub_report(nullptr, 0) << "\n";
    return 0;
}
