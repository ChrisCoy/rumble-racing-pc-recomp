// Boots the real decompiled engine_init() on the identity-mapped arena and exercises the game's own heap.
#include "rr/compat/rr_compat.h"
#include "rr/platform/fs.h"

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iostream>

extern "C" {
void engine_init(void);
void heap_reset_ranges(void);
unsigned heap_alloc(unsigned size, int mode, int alignment);
void heap_free(void* p);
extern unsigned D_001F21C0; // 4-byte slots at their PS2 addresses
extern unsigned D_001F21C4;
extern unsigned D_001F21C8;
extern unsigned D_001F21CC;
}

#define RR_CHECK(cond)                                                                             \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            std::cerr << "CHECK FAILED at " << __FILE__ << ":" << __LINE__ << ": " #cond "\n";     \
            std::exit(1);                                                                          \
        }                                                                                          \
    } while (0)

int main() {
    const char* dir = std::getenv("RR_DISC_DIR");
    if (!dir) {
        std::cout << "rr_legacy_boot: SKIP (set RR_DISC_DIR)\n";
        return 0;
    }
    std::string err;
    rr::platform::FileSystem fs;
    std::vector<uint8_t> elf;
    if (!fs.mount_dir(dir) || !fs.read_all("SLUS_201.74", elf)) {
        std::cout << "rr_legacy_boot: SKIP (cannot read SLUS_201.74 from RR_DISC_DIR=" << dir << ")\n";
        return 0;
    }
    RR_CHECK(rr::compat::arena_init(&err));
    RR_CHECK(rr::compat::arena_load_elf(elf.data(), elf.size(), nullptr, &err));

    std::cerr << "[boot] calling engine_init\n";
    engine_init(); // real decomp code: heap_sys_alloc x4, math tables, heap_reserve_arena, subsystem inits (stubs)
    std::cerr << "[boot] engine_init returned\n";

    // The four small blocks engine_init allocates must be distinct arena addresses.
    const unsigned p[4] = {D_001F21C0, D_001F21C4, D_001F21C8, D_001F21CC};
    for (unsigned a : p) RR_CHECK(rr::compat::in_arena(a, 16));
    RR_CHECK(p[0] != p[1] && p[1] != p[2] && p[2] != p[3]);

    heap_reset_ranges(); // as game_mode_init does: carve the reserved block into the game heap's free ranges
    {
        auto g = [](int off) { return *rr::compat::ptr<unsigned>(rr::compat::kGameGp + off); };
        std::cerr << "[boot] heap: arena_base=" << std::hex << g(-0x2764) << " size=" << g(-0x2768) << " ranges=" << g(-0x2750)
                  << " count=" << std::dec << int(g(-0x2754)) << "\n";
    }
    // The game's heap (arena modes) now serves requests out of the big block reserved by heap_reserve_arena.
    const unsigned a = heap_alloc(0x1000, 2, 0x10);
    const unsigned b = heap_alloc(0x2000, 1, 0x40);
    std::cerr << "[boot] heap_alloc -> " << std::hex << a << " " << b << std::dec << "\n";
    RR_CHECK(rr::compat::in_arena(a, 0x1000) && rr::compat::in_arena(b, 0x2000));
    RR_CHECK(a != b && (b & 0x3F) == 0);
    std::memset(rr::compat::ptr<void>(a), 0xAB, 0x1000);
    heap_free(rr::compat::ptr<void>(a));
    heap_free(rr::compat::ptr<void>(b));
    const unsigned c = heap_alloc(0x1000, 2, 0x10);
    RR_CHECK(rr::compat::in_arena(c, 0x1000));
    std::cout << "engine_init ok: blocks " << std::hex << p[0] << " " << p[1] << " " << p[2] << " " << p[3]
              << ", heap_alloc -> " << a << " " << b << " " << c << std::dec << "\n";
    const unsigned stubs = rr_stub_report(nullptr, 0);
    std::cout << "unported functions called: " << stubs << "\n";
    std::cout << "rr_legacy_boot: PASS\n";
    return 0;
}
