// Native-vs-R5900 oracle parity runner for core race physics, track ground query,
// chase camera, and car attachment mesh overrides.
//
// Runs deterministic test vectors on the real build-32 compiled decomp C + overrides
// at fixed arena addresses. Use `python tools/oracle_parity.py` to compare every output
// float/uint32 against ps2-decomp/ps2tr/ executing the retail SLUS_201.74 binary.
#include "rr/compat/rr_compat.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

extern "C" {
void phys_body_step_velocity(float dt, float energy, void* body);
float track_query_ground(uint32_t last_poly_slot, float* pos, float* outNormal);
int32_t cam_chase_eval_matrix(uint8_t* obj, uint32_t unused, float* outMat);
void func_0013F280(float dt, void* a0_ptr, void* a1_ptr);
}

static uint32_t f2u(float f) {
    uint32_t u = 0;
    std::memcpy(&u, &f, 4);
    return u;
}

static void write_f32(uint32_t addr, float v) {
    *rr::compat::ptr<float>(addr) = v;
}
static void write_u32(uint32_t addr, uint32_t v) {
    *rr::compat::ptr<uint32_t>(addr) = v;
}
static void write_u16(uint32_t addr, uint16_t v) {
    *rr::compat::ptr<uint16_t>(addr) = v;
}
static void write_u8(uint32_t addr, uint8_t v) {
    *rr::compat::ptr<uint8_t>(addr) = v;
}

static void run_phys_body_step_velocity(bool dump) {
    const uint32_t body = 0x00600000u;
    std::memset(rr::compat::ptr<uint8_t>(body), 0, 0x200);
    write_f32(body + 0x164, 1.75f);   // mass
    write_f32(body + 0x110, 4.5f);    // force.x
    write_f32(body + 0x114, -19.6f);  // force.y
    write_f32(body + 0x118, -2.25f);  // force.z
    write_f32(body + 0x60, 12.0f);    // vel.x
    write_f32(body + 0x64, -0.5f);    // vel.y
    write_f32(body + 0x68, 3.0f);     // vel.z
    write_f32(body + 0x170, 0.35f);   // drag
    write_f32(body + 0xA0, 1.0f);     // identity rot
    write_f32(body + 0xB4, 1.0f);
    write_f32(body + 0xC8, 1.0f);

    phys_body_step_velocity(0.016666668f, 0.25f, rr::compat::ptr<void>(body));

    float vx = *rr::compat::ptr<float>(body + 0x60);
    float vy = *rr::compat::ptr<float>(body + 0x64);
    float vz = *rr::compat::ptr<float>(body + 0x68);
    float fmag = *rr::compat::ptr<float>(body + 0x16C);
    if (dump) {
        std::printf("phys_body_step_velocity vel=%.9g %.9g %.9g fmag=%.9g hex=%08x %08x %08x %08x\n",
                    vx, vy, vz, fmag, f2u(vx), f2u(vy), f2u(vz), f2u(fmag));
    }
    if (!std::isfinite(vx) || !std::isfinite(vy) || !std::isfinite(vz) || !std::isfinite(fmag)) {
        std::fprintf(stderr, "FAIL: phys_body_step_velocity non-finite\n");
        std::exit(1);
    }
}

static void run_track_query_ground(bool dump) {
    // Set up a synthetic 2x2 grid track world with 2 stacked quads (overpass test):
    // quad 0 (plain, flags=0): flat at y=2.0 on x in [0,10], z in [0,10]
    // quad 1 (ambiguous, flags=1): sloped at y = 5.0 + 0.1*x on x in [0,10], z in [0,10]
    const uint32_t desc  = 0x00610000u;
    const uint32_t world = 0x00610100u;
    const uint32_t verts = 0x00610400u;
    const uint32_t polys = 0x00610800u;
    const uint32_t cell  = 0x00610C00u;
    const uint32_t pos   = 0x00610E00u;
    const uint32_t norm  = 0x00610E20u;
    const uint32_t slot  = 0x00610E40u;

    std::memset(rr::compat::ptr<uint8_t>(desc), 0, 0x1000);
    write_u32(0x001F1EBCu, desc);
    write_u32(desc + 0x0C, world);

    write_u16(world + 0x10, 4);      // width
    write_u16(world + 0x12, 4);      // height
    write_f32(world + 0x20, 0.0f);   // minX
    write_f32(world + 0x28, 0.0f);   // minZ
    write_u32(world + 0x40, verts);
    write_u32(world + 0x48, polys);
    // cell (1, 1) -> grid index 1 + 4*1 = 5
    write_u32(world + 0x50 + 5 * 4, cell);

    // 4 vertices for quad 0 (y = 2.0 + 0.2*x - 0.1*z)
    auto set_v = [&](uint32_t idx, float x, float y, float z) {
        uint32_t a = verts + idx * 16;
        write_f32(a + 0, x);
        write_f32(a + 4, y);
        write_f32(a + 8, z);
        write_f32(a + 12, 1.0f);
    };
    set_v(0, 0.0f, 2.0f, 0.0f);
    set_v(1, 4.0f, 2.8f, 0.0f);
    set_v(2, 4.0f, 2.4f, 4.0f);
    set_v(3, 0.0f, 1.6f, 4.0f);

    // quad 0: v = {0, 3, 2, 1}, flags = 0 (CW in XZ for track_point_in_quad)
    write_u16(polys + 0, 0);
    write_u16(polys + 2, 3);
    write_u16(polys + 4, 2);
    write_u16(polys + 6, 1);
    write_u16(polys + 14, 0);

    // cell: count = 1, poly_index[0] = 0
    write_u8(cell + 0, 1);
    write_u16(cell + 2, 0);

    // Query at (1.5, 4.0, 1.5) -> cell (1, 1)
    write_f32(pos + 0, 1.5f);
    write_f32(pos + 4, 4.0f);
    write_f32(pos + 8, 1.5f);
    write_f32(pos + 12, 1.0f);
    write_u32(slot, 0);

    float h = track_query_ground(slot, rr::compat::ptr<float>(pos), rr::compat::ptr<float>(norm));
    float nx = *rr::compat::ptr<float>(norm + 0);
    float ny = *rr::compat::ptr<float>(norm + 4);
    float nz = *rr::compat::ptr<float>(norm + 8);
    uint32_t lp = *rr::compat::ptr<uint32_t>(slot);
    if (dump) {
        std::printf("track_query_ground h=%.9g n=%.9g %.9g %.9g lp=%08x hex=%08x %08x %08x %08x\n",
                    h, nx, ny, nz, lp, f2u(h), f2u(nx), f2u(ny), f2u(nz));
    }
    if (!std::isfinite(h) || std::fabs(h - 2.15f) > 1e-3f) {
        std::fprintf(stderr, "FAIL: track_query_ground h=%.6f (expected ~2.15)\n", h);
        std::exit(1);
    }
}

static void run_cam_chase_eval_matrix(bool dump) {
    const uint32_t obj    = 0x00620000u;
    const uint32_t rec    = 0x00620200u;
    const uint32_t outMat = 0x00620400u;
    const uint32_t entry  = 0x00620500u;
    std::memset(rr::compat::ptr<uint8_t>(obj), 0, 0x1000);

    // D_001F1CA4 = D_000005B4 (entry table), D_001F1CA8 = rec table
    write_u32(0x001F1CA4u, entry);
    write_u32(0x001F1CA8u, rec);
    write_u32(entry + 0x1C, 0); // no special mode override

    // rec: 4x4 car matrix (rotated 30 deg around Y, translated to (10, 2, -5))
    float c = 0.8660254f, s = 0.5f;
    write_f32(rec + 0x00, c);    write_f32(rec + 0x04, 0.0f); write_f32(rec + 0x08, -s);   write_f32(rec + 0x0C, 0.0f);
    write_f32(rec + 0x10, 0.0f); write_f32(rec + 0x14, 1.0f); write_f32(rec + 0x18, 0.0f); write_f32(rec + 0x1C, 0.0f);
    write_f32(rec + 0x20, s);    write_f32(rec + 0x24, 0.0f); write_f32(rec + 0x28, c);    write_f32(rec + 0x2C, 0.0f);
    write_f32(rec + 0x30, 10.0f); write_f32(rec + 0x34, 2.0f); write_f32(rec + 0x38, -5.0f); write_f32(rec + 0x3C, 1.0f);

    write_u32(obj + 0x00, 1);      // active
    write_u32(obj + 0x40, 0);      // slot 0
    write_f32(obj + 0xA4, -4.5f);  // offset X (along row 2 = forward)
    write_f32(obj + 0xA8, 1.75f);  // offset Y (along row 1 = up)
    write_f32(obj + 0xAC, 0.5f);   // target Y offset
    write_u16(obj + 0xC4, 2);      // use row 2 (forward)

    int32_t ret = cam_chase_eval_matrix(rr::compat::ptr<uint8_t>(obj), 0, rr::compat::ptr<float>(outMat));
    float* m = rr::compat::ptr<float>(outMat);
    if (dump) {
        std::printf("cam_chase_eval_matrix ret=%d pos=%.9g %.9g %.9g r2=%.9g %.9g %.9g hex=%08x %08x %08x %08x %08x %08x\n",
                    ret, m[12], m[13], m[14], m[8], m[9], m[10],
                    f2u(m[12]), f2u(m[13]), f2u(m[14]), f2u(m[8]), f2u(m[9]), f2u(m[10]));
    }
    if (ret != 1 || !std::isfinite(m[12]) || !std::isfinite(m[13]) || !std::isfinite(m[14])) {
        std::fprintf(stderr, "FAIL: cam_chase_eval_matrix ret=%d\n", ret);
        std::exit(1);
    }
}

static void run_car_attach_mesh_update(bool dump) {
    const uint32_t a0   = 0x00630000u;
    const uint32_t a1   = 0x00630100u;
    const uint32_t phys = 0x00630200u;
    std::memset(rr::compat::ptr<uint8_t>(a0), 0, 0x400);

    write_u32(a0 + 0x0C, phys);
    write_f32(a1 + 0x10, 0.01f); // timer -> will wrap < 0 on dt=0.05 -> resets to 0.125 and state 0->1
    write_u32(a1 + 0x14, 0);     // state = 0
    write_f32(a1 + 0x20, 0.25f); // local offset
    write_f32(a1 + 0x24, 1.1f);
    write_f32(a1 + 0x28, -0.5f);
    write_f32(a1 + 0x2C, 1.0f);

    // phys matrix at phys+0xA0
    write_f32(phys + 0xA0, 1.0f); write_f32(phys + 0xA4, 0.0f); write_f32(phys + 0xA8, 0.0f); write_f32(phys + 0xAC, 0.0f);
    write_f32(phys + 0xB0, 0.0f); write_f32(phys + 0xB4, 1.0f); write_f32(phys + 0xB8, 0.0f); write_f32(phys + 0xBC, 0.0f);
    write_f32(phys + 0xC0, 0.0f); write_f32(phys + 0xC4, 0.0f); write_f32(phys + 0xC8, 1.0f); write_f32(phys + 0xCC, 0.0f);
    write_f32(phys + 0xD0, 10.0f); write_f32(phys + 0xD4, 2.0f); write_f32(phys + 0xD8, -3.0f); write_f32(phys + 0xDC, 1.0f);

    func_0013F280(0.05f, rr::compat::ptr<void>(a0), rr::compat::ptr<void>(a1));

    float timer = *rr::compat::ptr<float>(a1 + 0x10);
    uint32_t state = *rr::compat::ptr<uint32_t>(a1 + 0x14);
    float* p = rr::compat::ptr<float>(a1 + 0x60);
    if (dump) {
        std::printf("car_attach_mesh_update timer=%.9g state=%u pos=%.9g %.9g %.9g hex=%08x %08x %08x %08x\n",
                    timer, state, p[0], p[1], p[2], f2u(timer), f2u(p[0]), f2u(p[1]), f2u(p[2]));
    }
    if (state != 1 || std::fabs(timer - 0.125f) > 1e-6f) {
        std::fprintf(stderr, "FAIL: car_attach_mesh_update state=%u timer=%.6f\n", state, timer);
        std::exit(1);
    }
}

int main(int argc, char** argv) {
    bool dump = (argc > 1 && std::strcmp(argv[1], "--dump") == 0);
    std::string err;
    if (!rr::compat::arena_init(&err)) {
        std::fprintf(stderr, "arena_init failed: %s\n", err.c_str());
        return 1;
    }

    run_phys_body_step_velocity(dump);
    run_track_query_ground(dump);
    run_cam_chase_eval_matrix(dump);
    run_car_attach_mesh_update(dump);

    rr::compat::arena_shutdown();
    if (!dump) {
        std::printf("rr_oracle_parity: PASS\n");
    }
    return 0;
}
