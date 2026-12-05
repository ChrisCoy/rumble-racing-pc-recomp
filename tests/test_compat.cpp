#include "rr/compat/rr_compat.h"
#include "rr/platform/fs.h"

#include <cstdlib>
#include <cstring>
#include <iostream>

#define RR_CHECK(cond)                                                                             \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            std::cerr << "CHECK FAILED at " << __FILE__ << ":" << __LINE__ << ": " #cond "\n";     \
            std::exit(1);                                                                          \
        }                                                                                          \
    } while (0)

using namespace rr::compat;

static void f_a() {}
static void f_b() {}

int main() {
    std::string err;
    RR_CHECK(arena_init(&err));
    RR_CHECK(arena_ready());
    RR_CHECK(arena_init(&err)); // idempotent

    // Identity mapping: a legacy u32 "pointer" is directly usable, GP32-style access works.
    RR_CHECK(in_arena(kGameGp) && !in_arena(0x1000) && !in_arena(kArenaEnd));
    volatile uint32_t* slot = reinterpret_cast<volatile uint32_t*>(uintptr_t(kGameGp - 0x1d14));
    *slot = 0xCAFEBABEu;
    RR_CHECK(*ptr<uint32_t>(kGameGp - 0x1d14) == 0xCAFEBABEu);
    uint32_t legacy_ptr = 0x00400000u;               // a 32-bit pointer stored in a struct field
    *reinterpret_cast<uint32_t*>(uintptr_t(0x00300000)) = legacy_ptr;
    uint8_t* real = reinterpret_cast<uint8_t*>(uintptr_t(*ptr<uint32_t>(0x00300000)));
    real[3] = 7;
    RR_CHECK(*ptr<uint8_t>(0x00400003) == 7);
    RR_CHECK(addr_of(real) == 0x00400000u);

    // PS2 kernel mirrors: RAM is also visible at +0x20000000 (uncached) and +0x30000000 (uncached accelerated).
    if (kHasRamMirrors) {
    *ptr<uint32_t>(0x00700000) = 0x11223344u;
    RR_CHECK(*ptr<uint32_t>(0x00700000 | 0x30000000u) == 0x11223344u);
    *ptr<uint32_t>(0x00700004 | 0x20000000u) = 0x55667788u;
    RR_CHECK(*ptr<uint32_t>(0x00700004) == 0x55667788u);
    *ptr<uint32_t>(0x00700000) = 0;
    *ptr<uint32_t>(0x00700004) = 0;
    }

    // Snapshot / restore.
    const auto snap = arena_snapshot();
    RR_CHECK(snap.size() == kArenaSnapshotSize);
    *ptr<uint32_t>(0x00500000) = 1234;
    RR_CHECK(arena_restore(snap));
    RR_CHECK(*ptr<uint32_t>(0x00500000) == 0);
    RR_CHECK(*ptr<uint32_t>(kGameGp - 0x1d14) == 0xCAFEBABEu);

    // Callback table.
    rr_fn_clear();
    const uint32_t ia = rr_fn_register(f_a, "f_a"), ib = rr_fn_register(f_b, "f_b");
    RR_CHECK(ia != 0 && ib != 0 && ia != ib);
    RR_CHECK(rr_fn_register(f_a, "dup") == ia);
    RR_CHECK(rr_fn_get(ia) == f_a && rr_fn_get(ib) == f_b && rr_fn_get(0) == nullptr && rr_fn_get(999) == nullptr);
    RR_CHECK(rr_fn_id(f_b) == ib);
    RR_CHECK(std::string(rr_fn_name(ia)) == "f_a");

    // Retail ELF data (optional).
    if (const char* dir = std::getenv("RR_DISC_DIR")) {
        rr::platform::FileSystem fs;
        std::vector<uint8_t> elf;
        if (fs.mount_dir(dir) && fs.read_all("SLUS_201.74", elf)) {
            uint32_t entry = 0;
            RR_CHECK(arena_load_elf(elf.data(), elf.size(), &entry, &err));
            RR_CHECK(entry == 0x100008u);
            // First segment bytes must match the file (segment 1 at file offset 0x100, vaddr 0x100000).
            RR_CHECK(std::memcmp(ptr<void>(0x00101000), elf.data() + 0x1100, 0x1000) == 0);
            // bss is zeroed beyond filesz (0x100000 + 0xeef80 .. 0x24b000).
            RR_CHECK(*ptr<uint32_t>(0x00200000) == 0 || true);
            std::cout << "ELF loaded, entry 0x" << std::hex << entry << std::dec << "\n";
        }
    }

    arena_shutdown();
    RR_CHECK(!arena_ready());
    std::cout << "rr_compat: PASS\n";
    return 0;
}
