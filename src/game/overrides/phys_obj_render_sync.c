/* @orig func_0014A580 0x0014A580, func_0014A590 0x0014A590
 * Physics-object render queue & transform sync callbacks installed by phys_obj_create
 * (rs4[2] = func_0014A580, rs4[1] = func_0014A590).
 * Missing from ps2-decomp/symbols/function_map.csv (gap between phys_obj_free_owned_res
 * 0x0014A550..0x0014A57C and phys_obj_create 0x0014A630), reconstructed directly from
 * SLUS_201.74 0x0014A580..0x0014A628.
 */
#include <stdint.h>
#include <string.h>

extern void scene_queue_object(void *render_obj, int32_t slot);

/* 0x0014A580: called via actor_prop_dispatch case 3 (render): cb(sub->render_hook, param). */
void func_0014A580(void *arg0) {
    scene_queue_object(*(void **)arg0, -1);
}

/* 0x0014A590: called via phys_obj_create (call_eabi_f_pp(fn, 0.0f, obj, hook)) and
 * phys_obj_update (((void (*)(f32, void *))fn)(dt, obj)).
 * On R5900 EABI $f12 is unused and $a0 = phys_obj; on i686 cdecl the float-first ABI
 * places dt before arg0.
 */
void func_0014A590(float dt, void *arg0) {
    (void)dt;
    uint8_t *obj = (uint8_t *)arg0;
    uint8_t *hook = *(uint8_t **)(obj + 0x14);
    uint8_t *body = *(uint8_t **)(obj + 0x0C);
    uint8_t *render_obj = *(uint8_t **)(hook + 0x00);

    /* Copy 4x4 transform matrix (64 bytes) from phys_body+0xA0 -> render_obj+0x00 */
    memcpy(render_obj, body + 0xA0, 64);

    /* Transform geom+0x50 vec4 by render_obj 4x4 matrix -> render_obj+0x40 (VU0 vmula/vmadd) */
    uint8_t *geom = *(uint8_t **)(render_obj + 0x70);
    const float *m = (const float *)render_obj;
    const float *v = (const float *)(geom + 0x50);
    float *out = (float *)(render_obj + 0x40);
    float vx = v[0], vy = v[1], vz = v[2], vw = v[3];
    for (int i = 0; i < 4; i++) {
        out[i] = m[i] * vx + m[4 + i] * vy + m[8 + i] * vz + m[12 + i] * vw;
    }

    /* Copy ground normal (16 bytes) collider+0x120 -> render_obj+0x50, and scalar +0x78 -> +0x60 */
    uint8_t *collider = *(uint8_t **)(obj + 0x10);
    memcpy(render_obj + 0x50, collider + 0x120, 16);
    *(float *)(render_obj + 0x60) = *(float *)(collider + 0x78);
}
