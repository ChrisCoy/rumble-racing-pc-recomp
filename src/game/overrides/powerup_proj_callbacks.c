/* @orig func_001470F0 0x001470F0, func_00147140 0x00147140
 * Thrown power-up projectile (Bad Gas / Freeze / Bomb / Oil can) callbacks installed by
 * car_powerup_trigger_fx (0x00147150): sub->+0x08 = func_001470F0 (per-frame update),
 * sub->+0x14->+0x08 = func_00147140 (render). Missing from ps2-decomp/symbols/function_map.csv
 * (gap between 0x001470E8 and car_powerup_trigger_fx), so they fell through to no-op stubs:
 * the thrown can was never integrated (no flight / no hit -> no debuff) nor queued for drawing.
 * Reconstructed directly from SLUS_201.74 0x001470F0..0x00147144.
 */
#include <stdint.h>

extern int32_t phys_obj_update(float dt, uint8_t *obj); /* 0x00149C60 */
extern void func_0014A580(void *arg0);                   /* 0x0014A580 (phys_obj_render_sync.c) */

/* 0x001470F0: called as cb8(dt, sub) by actor_prop_dispatch (R5900 EABI: $f12 = dt, $a0 = sub).
 * Counts down the optional timer at *(sub+0x30)+0x10 (clamped to 0), then tail-calls phys_obj_update. */
int32_t func_001470F0(float dt, uint8_t *sub) {
    uint8_t *t = *(uint8_t **)(sub + 0x30);
    if (t != 0) {
        float v = *(float *)(t + 0x10);
        if (!(v <= 0.0f)) {                     /* c.le.s v,0 ; bc1t skip */
            v -= dt;
            *(float *)(t + 0x10) = v;           /* swc1 in the bc1f delay slot: always stored */
            if (v < 0.0f) *(uint32_t *)(t + 0x10) = 0;
        }
    }
    return phys_obj_update(dt, sub);            /* j 0x00149C60 */
}

/* 0x00147140: render hook, j 0x0014A580 (scene_queue_object(*(void **)hook, -1)). */
void func_00147140(void *hook) {
    func_0014A580(hook);
}
