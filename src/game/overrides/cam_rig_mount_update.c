/*
 * Host override for func_0015A5F0 (multi-mount camera rig update callback,
 * installed at rig+0x20 by cam_rig_mount_create, used for replay cameras).
 *
 * Decoded from SLUS_201.74 @ 0x0015A5F0..0x0015A9AC:
 *   - Looks up target car's world matrix (GP+0x5B8 + car_idx*20) and physics
 *     state (GP+0x5B4 + car_idx*20); if cam or car_mat is NULL, zeroes
 *     rig+0x30 (16 bytes) and returns.
 *   - If (rig+0x140 & 1) and (car_phys+0x1C & 0x01000000): updates the active
 *     mount slot's local offset (rig+0xE0 + slot*0x40) from the car wheel
 *     position + signed wheel radius.
 *   - Computes cam->world_mat (cam+0x2C0) = car_mat * mount_mat (VU0 vcallms 0).
 *   - Calls cam_resolve_world_collision(0.09375f, rig, car_mat+0x30, 1); if
 *     colliding, or if cam+0x5D4->+0xF0 != 0, or if (car_phys+0x1C & 0x20000000),
 *     falls back to slot 2 via cam_orbit_select_slot_2(player_idx).
 *   - Updates rig+0x14 and rig+0x1C speed-scaled shake/FOV factors when
 *     rig+0x10 or rig+0x18 is non-zero.
 *   - Copies 16 bytes from *(u8**)(GP+0x5BC + car_idx*20) to rig+0x30.
 */
#include <stdint.h>
#include <string.h>

typedef uint8_t  u8;
typedef uint32_t u32;
typedef int32_t  s32;
typedef float    f32;

#define RR_GAME_GP 0x001F16F0u

extern s32  cam_resolve_world_collision(f32 param_f12, void *ctx, void *target_pos, s32 flag);
extern void cam_orbit_select_slot_2(s32 player_idx);

static void mat4_mul_colmajor(f32 *dst, const f32 *matB, const f32 *matA)
{
    f32 tmp[16];
    for (s32 c = 0; c < 4; c++) {
        const f32 *v = matA + c * 4;
        f32 x = v[0], y = v[1], z = v[2], w = v[3];
        for (s32 i = 0; i < 4; i++) {
            tmp[c * 4 + i] = matB[i] * x + matB[4 + i] * y + matB[8 + i] * z + matB[12 + i] * w;
        }
    }
    memcpy(dst, tmp, sizeof(tmp));
}

void func_0015A5F0(f32 dt, void *rig_ptr, s32 player_idx)
{
    (void)dt;
    u8 *rig = (u8 *)rig_ptr;
    if (!rig) {
        return;
    }

    u8 *cam = *(u8 **)rig;
    if (!cam) {
        memset(rig + 0x30u, 0, 16);
        return;
    }

    s32 car_idx = *(s32 *)(rig + 0x40u);
    u32 entry_off = (u32)car_idx * 20u;
    u8 *car_mat = *(u8 **)(uintptr_t)(RR_GAME_GP + 0x5b8u + entry_off);
    if (!car_mat) {
        memset(rig + 0x30u, 0, 16);
        return;
    }

    if ((*(u32 *)(rig + 0x140u) & 1u) != 0u) {
        u8 *car_phys = *(u8 **)(uintptr_t)(RR_GAME_GP + 0x5b4u + entry_off);
        if (car_phys && (*(u32 *)(car_phys + 0x1cu) & 0x01000000u) != 0u) {
            s32 slot = *(s32 *)(rig + 0x13cu);
            u8 *wheel_arr = *(u8 **)(car_phys + 0x14u);
            s32 wheel_idx = *(s32 *)(rig + 0x130u + (u32)slot * 4u);
            f32 wx = *(f32 *)(wheel_arr + (u32)wheel_idx * 16u + 0x10u);
            f32 rad = *(f32 *)(car_phys + 0x1c0u + (u32)wheel_idx * 4u);
            f32 signed_rad = (wx < 0.0f) ? -rad : rad;

            u8 *base_off = rig + 0x90u + (u32)slot * 0x10u;
            u8 *dst_off  = rig + 0xe0u + (u32)slot * 0x40u;
            *(f32 *)(dst_off + 0x0u) = signed_rad + (*(f32 *)(base_off + 0x0u) + wx);
            *(f32 *)(dst_off + 0x8u) = *(f32 *)(base_off + 0x8u) + *(f32 *)(wheel_arr + (u32)wheel_idx * 16u + 0x18u);
            *(f32 *)(dst_off + 0x4u) = *(f32 *)(base_off + 0x4u) + *(f32 *)(wheel_arr + (u32)wheel_idx * 16u + 0x14u);
        }
    }

    {
        s32 slot = *(s32 *)(rig + 0x13cu);
        const f32 *mount_mat = (const f32 *)(rig + 0xb0u + (u32)slot * 0x40u);
        car_idx = *(s32 *)(rig + 0x40u);
        entry_off = (u32)car_idx * 20u;
        cam = *(u8 **)rig;
        car_mat = *(u8 **)(uintptr_t)(RR_GAME_GP + 0x5b8u + entry_off);
        mat4_mul_colmajor((f32 *)(cam + 0x2c0u), (const f32 *)car_mat, mount_mat);
    }

    {
        car_idx = *(s32 *)(rig + 0x40u);
        entry_off = (u32)car_idx * 20u;
        car_mat = *(u8 **)(uintptr_t)(RR_GAME_GP + 0x5b8u + entry_off);
        if (cam_resolve_world_collision(0.09375f, rig, car_mat + 0x30u, 1) != 0) {
            cam_orbit_select_slot_2(player_idx);
        }
    }

    {
        cam = *(u8 **)rig;
        u8 *sub = *(u8 **)(cam + 0x5d4u);
        if (sub && *(u32 *)(sub + 0xf0u) != 0u) {
            cam_orbit_select_slot_2(player_idx);
        } else {
            car_idx = *(s32 *)(rig + 0x40u);
            entry_off = (u32)car_idx * 20u;
            u8 *car_phys = *(u8 **)(uintptr_t)(RR_GAME_GP + 0x5b4u + entry_off);
            if (car_phys && (*(u32 *)(car_phys + 0x1cu) & 0x20000000u) != 0u) {
                cam_orbit_select_slot_2(player_idx);
            }
        }
    }

    if (*(f32 *)(rig + 0x10u) != 0.0f || *(f32 *)(rig + 0x18u) != 0.0f) {
        car_idx = *(s32 *)(rig + 0x40u);
        entry_off = (u32)car_idx * 20u;
        u8 *car_phys = *(u8 **)(uintptr_t)(RR_GAME_GP + 0x5b4u + entry_off);
        f32 scale = 0.0f;
        if (car_phys && (*(u32 *)(car_phys + 0x1cu) & 0x10000000u) != 0u) {
            u8 *sub12 = *(u8 **)(car_phys + 0x0cu);
            f32 spd = *(f32 *)(sub12 + 0x154u);
            scale = spd / 15.769588470458984f; /* 0x417c503c */
            if (scale > 1.0f) {
                scale = 1.0f;
            }
        }
        *(f32 *)(rig + 0x14u) = *(f32 *)(rig + 0x10u) * scale;
        *(f32 *)(rig + 0x1cu) = *(f32 *)(rig + 0x18u) * scale;
    }

    car_idx = *(s32 *)(rig + 0x40u);
    entry_off = (u32)car_idx * 20u;
    u8 *vel_ptr = *(u8 **)(uintptr_t)(RR_GAME_GP + 0x5bcu + entry_off);
    if (vel_ptr) {
        memcpy(rig + 0x30u, vel_ptr, 16);
    }
}
