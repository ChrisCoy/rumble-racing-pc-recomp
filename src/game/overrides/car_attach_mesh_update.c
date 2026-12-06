/*
 * Host override for func_0013F280 (car attachment mesh update, installed at
 * dst->func_ptr1 by car_attach_mesh_init for rotating car attachments such as
 * police roof lights / sirens).
 *
 * Decoded from SLUS_201.74 @ 0x0013F280..0x0013F4A8:
 *   - Decrements timer at a1+0x10 by dt; when < 0.0f, resets to 0.125f and
 *     advances 4-state rotation counter at a1+0x14 (0..3 -> 0).
 *   - Copies parent physics matrix row 0 (phys+0xA0, where phys = *(u8**)(a0+0x0C))
 *     into a1+0x30 (RenderObj row 0).
 *   - Sets RenderObj rows 1..2 (a1+0x40, a1+0x50) by rotating parent rows 1..2
 *     (phys+0xB0, phys+0xC0) in 90-degree steps according to state (0..3).
 *   - Computes RenderObj world position (a1+0x60) = mat4x4(phys+0xA0) * vec4(a1+0x20)
 *     via VU0 vmulax/vmadday/vmaddaz/vmaddw.
 *
 * Note: Callers in legacy_src (car_create.c, car_mesh_update_base.c) are prepped
 * by fix_float_arg_order, so the cdecl signature is (float dt, void *a0, void *a1).
 */
#include <stdint.h>
#include <string.h>

typedef uint8_t u8;
typedef int32_t s32;
typedef float   f32;

void func_0013F280(f32 dt, void *a0_ptr, void *a1_ptr)
{
    u8 *a0 = (u8 *)a0_ptr;
    u8 *a1 = (u8 *)a1_ptr;
    if (!a0 || !a1) {
        return;
    }

    f32 timer = *(f32 *)(a1 + 0x10u) - dt;
    *(f32 *)(a1 + 0x10u) = timer;
    if (timer < 0.0f) {
        *(f32 *)(a1 + 0x10u) = 0.125f;
        s32 state = *(s32 *)(a1 + 0x14u) + 1;
        if (state >= 4) {
            state = 0;
        }
        *(s32 *)(a1 + 0x14u) = state;
    }

    u8 *phys = *(u8 **)(a0 + 0x0cu);
    if (!phys) {
        return;
    }

    const f32 *r0 = (const f32 *)(phys + 0xa0u);
    const f32 *r1 = (const f32 *)(phys + 0xb0u);
    const f32 *r2 = (const f32 *)(phys + 0xc0u);
    const f32 *r3 = (const f32 *)(phys + 0xd0u);

    f32 *d0 = (f32 *)(a1 + 0x30u);
    f32 *d1 = (f32 *)(a1 + 0x40u);
    f32 *d2 = (f32 *)(a1 + 0x50u);
    f32 *d3 = (f32 *)(a1 + 0x60u);

    memcpy(d0, r0, 16u);

    s32 state = *(s32 *)(a1 + 0x14u);
    if (state == 0) {
        memcpy(d1, r1, 16u);
        memcpy(d2, r2, 16u);
    } else if (state == 1) {
        memcpy(d1, r2, 16u);
        for (int i = 0; i < 4; ++i) {
            d2[i] = -r1[i];
        }
    } else if (state == 2) {
        for (int i = 0; i < 4; ++i) {
            d1[i] = -r1[i];
            d2[i] = -r2[i];
        }
    } else {
        for (int i = 0; i < 4; ++i) {
            d1[i] = -r2[i];
        }
        memcpy(d2, r1, 16u);
    }

    const f32 *v = (const f32 *)(a1 + 0x20u);
    for (int i = 0; i < 4; ++i) {
        d3[i] = r0[i] * v[0] + r1[i] * v[1] + r2[i] * v[2] + r3[i] * v[3];
    }
}
