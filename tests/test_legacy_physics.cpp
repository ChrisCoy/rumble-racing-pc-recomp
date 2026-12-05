// Runs REAL decompiled PS2 physics code (ps2-decomp/src/game/physics) natively on arena memory.
#include "rr/compat/rr_compat.h"
#include "rr/platform/fs.h"

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iostream>

extern "C" {
void phys_body_add_force(float* body_force, const float* force);
void phys_body_step_velocity(float dt, float energy, void* body);
extern unsigned D_001E12A0; // a legacy global, linked as an absolute symbol at its PS2 address
extern unsigned D_001EAC04;
}

#define RR_CHECK(cond)                                                                             \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            std::cerr << "CHECK FAILED at " << __FILE__ << ":" << __LINE__ << ": " #cond "\n";     \
            std::exit(1);                                                                          \
        }                                                                                          \
    } while (0)

static bool near(float a, float b, float eps = 1e-5f) { return std::fabs(a - b) <= eps * (1.0f + std::fabs(b)); }

int main() {
    std::string err;
    RR_CHECK(rr::compat::arena_init(&err));

    // A PhysBody-sized block living in the arena (offsets from ps2-decomp/include/game/physics.h).
    const uint32_t body = 0x00600000u; // a legacy "pointer"
    uint8_t* b = rr::compat::ptr<uint8_t>(body);
    std::memset(b, 0, 0x200);
    auto F = [&](uint32_t off) { return reinterpret_cast<float*>(b + off); };
    F(0x164)[0] = 2.0f;               // mass
    F(0x110)[1] = -20.0f;             // gravity force
    F(0x60)[0] = 1.0f;                // velocity
    F(0x170)[0] = 0.5f;               // drag
    F(0xa0)[0] = F(0xa0)[5] = F(0xa0)[10] = 1.0f; // identity rotation rows (m[0], m[5], m[10])

    float f[4] = {1, 2, 3, 4}, acc[4] = {10, 20, 30, 40};
    phys_body_add_force(acc, f);
    RR_CHECK(acc[0] == 11 && acc[1] == 22 && acc[2] == 33 && acc[3] == 44);

    phys_body_step_velocity(0.1f, 0.0f, b);
    // force = gravity - drag*vel = (-0.5, -20, 0); vel += force*dt/mass
    RR_CHECK(near(F(0x60)[0], 1.0f - 0.025f));
    RR_CHECK(near(F(0x60)[1], -1.0f));
    RR_CHECK(near(F(0x60)[2], 0.0f));
    RR_CHECK(near(F(0x16c)[0], std::sqrt(0.25f + 400.0f)));
    std::cout << "legacy physics step ok: vel = (" << F(0x60)[0] << ", " << F(0x60)[1] << ", " << F(0x60)[2] << ")\n";

    // D_XXXXXXXX globals are absolute symbols at their PS2 addresses inside the arena.
    RR_CHECK(reinterpret_cast<uintptr_t>(&D_001E12A0) == 0x001E12A0u);
    D_001E12A0 = 0x1234;
    RR_CHECK(*rr::compat::ptr<uint32_t>(0x001E12A0) == 0x1234);
    if (const char* dir = std::getenv("RR_DISC_DIR")) {
        rr::platform::FileSystem fs;
        std::vector<uint8_t> elf;
        if (fs.mount_dir(dir) && fs.read_all("SLUS_201.74", elf)) {
            RR_CHECK(rr::compat::arena_load_elf(elf.data(), elf.size(), nullptr, &err));
            RR_CHECK(D_001E12A0 == 0x12u); // initial value from the retail .data
            std::cout << "D_001E12A0 initial value from ELF: 0x" << std::hex << D_001E12A0 << std::dec << "\n";
        }
    }

    rr::compat::arena_shutdown();
    std::cout << "rr_legacy_physics: PASS\n";
    return 0;
}
