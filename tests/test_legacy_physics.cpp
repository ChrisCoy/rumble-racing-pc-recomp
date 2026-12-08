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
uint32_t actor_prop_dispatch(uint32_t event, uint8_t* obj, uint32_t arg2, uint32_t arg3);
int32_t actor_base_dispatch(uint32_t cmd, void* obj, void* arg3, int32_t flag);
void func_0014A590(float dt, void* arg0);
extern unsigned D_001E12A0; // a legacy global, linked as an absolute symbol at its PS2 address
extern unsigned D_001EAC04;
}

static float g_cb_dt = 0.0f;
static void* g_cb_self = nullptr;
static int g_cb_calls = 0;

extern "C" int32_t test_float_first_cb(float dt, void* self) {
    g_cb_dt = dt;
    g_cb_self = self;
    g_cb_calls++;
    return 0;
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

    // Regression: local/struct-member fn-ptr float-first ABI in actor_prop_dispatch & actor_base_dispatch
    // (previously passed (sub, dt) to float-first phys_obj_update(f32 dt, u8 *obj) -> fault at 0x3D088895).
    {
        uint8_t* prop = rr::compat::ptr<uint8_t>(0x00610000u);
        uint8_t* sub = rr::compat::ptr<uint8_t>(0x00610400u);
        std::memset(prop, 0, 0x200);
        std::memset(sub, 0, 0x100);
        *reinterpret_cast<uint8_t**>(prop + 0xA8) = sub;
        *reinterpret_cast<uint32_t*>(sub + 0x08) = reinterpret_cast<uint32_t>(&test_float_first_cb);

        g_cb_calls = 0;
        g_cb_dt = 0.0f;
        g_cb_self = nullptr;
        actor_prop_dispatch(6, prop, 40u, 0u);
        RR_CHECK(g_cb_calls == 1);
        RR_CHECK(g_cb_self == sub);
        RR_CHECK(near(g_cb_dt, 40.0f / 1200.0f));

        g_cb_calls = 0;
        g_cb_dt = 0.0f;
        g_cb_self = nullptr;
        actor_base_dispatch(6, prop, reinterpret_cast<void*>(static_cast<uintptr_t>(20u)), 0);
        RR_CHECK(g_cb_calls == 1);
        RR_CHECK(g_cb_self == sub);
        RR_CHECK(near(g_cb_dt, 20.0f / 1200.0f));
    }

    // Regression: func_0014A590 (phys_obj render transform sync, oracle-verified against SLUS_201.74).
    {
        uint8_t* obj = rr::compat::ptr<uint8_t>(0x00620000u);
        uint8_t* hook = rr::compat::ptr<uint8_t>(0x00620100u);
        uint8_t* pbody = rr::compat::ptr<uint8_t>(0x00620200u);
        uint8_t* coll = rr::compat::ptr<uint8_t>(0x00620600u);
        uint8_t* robj = rr::compat::ptr<uint8_t>(0x00620A00u);
        uint8_t* geom = rr::compat::ptr<uint8_t>(0x00620C00u);
        std::memset(obj, 0, 0xE00);
        *reinterpret_cast<uint8_t**>(obj + 0x0C) = pbody;
        *reinterpret_cast<uint8_t**>(obj + 0x10) = coll;
        *reinterpret_cast<uint8_t**>(obj + 0x14) = hook;
        *reinterpret_cast<uint8_t**>(hook + 0x00) = robj;
        *reinterpret_cast<uint8_t**>(robj + 0x70) = geom;
        const float mat[16] = {
            0.8f, 0.6f, 0.0f, 0.0f,
            -0.6f, 0.8f, 0.0f, 0.0f,
            0.0f, 0.0f, 1.0f, 0.0f,
            12.5f, -3.25f, 44.0f, 1.0f,
        };
        const float vec[4] = {1.5f, -2.0f, 3.25f, 1.0f};
        const float nrm[4] = {0.0f, 1.0f, 0.0f, 0.0f};
        std::memcpy(pbody + 0xA0, mat, sizeof(mat));
        std::memcpy(geom + 0x50, vec, sizeof(vec));
        std::memcpy(coll + 0x120, nrm, sizeof(nrm));
        *reinterpret_cast<float*>(coll + 0x78) = 7.75f;

        func_0014A590(1.0f / 30.0f, obj);
        RR_CHECK(std::memcmp(robj, mat, sizeof(mat)) == 0);
        const float* out_v = reinterpret_cast<const float*>(robj + 0x40);
        RR_CHECK(near(out_v[0], 14.9f));
        RR_CHECK(near(out_v[1], -3.95f));
        RR_CHECK(near(out_v[2], 47.25f));
        RR_CHECK(near(out_v[3], 1.0f));
        RR_CHECK(std::memcmp(robj + 0x50, nrm, sizeof(nrm)) == 0);
        RR_CHECK(*reinterpret_cast<float*>(robj + 0x60) == 7.75f);
    }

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
