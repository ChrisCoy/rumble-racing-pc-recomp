/* @orig func_001817D0 0x001817D0
 * Actor class 11 message dispatcher for Stunt Mode time-bonus pickup actors (size 0x110).
 * Missing from ps2-decomp/symbols/function_map.csv (gap between actor_timebonus_update
 * 0x00181780..0x001817C4 and actor_hazard_pick_next_node 0x00181980), reconstructed
 * directly from SLUS_201.74 0x001817D0..0x0018197C.
 */
#include <stdint.h>

extern int32_t actor_base_dispatch(uint32_t cmd, void *obj, void *arg2, int32_t arg3);
extern int32_t actor_timebonus_init(uint8_t *target_obj, uint8_t *source_obj, int32_t dispatch_op);
extern int32_t actor_timebonus_on_collect(uint8_t *arg0, uint8_t *arg1);
extern void actor_timebonus_update(uint8_t *pickup, int32_t dt_ticks);

int32_t func_001817D0(uint32_t cmd, uint8_t *obj, uint32_t arg2, int32_t arg3) {
    uint32_t op = cmd & 0xFFu;

    switch (op) {
    case 1:
        return 272; /* 0x110 */

    case 2:
        return actor_timebonus_init(obj, (uint8_t *)(uintptr_t)arg2, arg3);

    case 3:
        if (*(int32_t *)(obj + 0xEC) > 0) {
            return 0;
        }
        return actor_base_dispatch(cmd, obj, (void *)(uintptr_t)arg2, arg3);

    case 7: {
        if (*(int32_t *)(obj + 0xEC) > 0) {
            return 0;
        }
        uint8_t c = *(uint8_t *)((uintptr_t)arg2 + 0xC6u);
        return (c == 1u || c == 7u) ? 1 : 0;
    }

    case 8:
        if (*(int32_t *)(obj + 0xEC) > 0) {
            return 0;
        }
        if (actor_timebonus_on_collect(obj, (uint8_t *)(uintptr_t)arg2) == 0) {
            return 0;
        }
        /* fall through to case 6 (SLUS_201.74 0x001818E4: bne v0, zero, 0x001818F4) */
        /* FALLTHROUGH */
    case 6:
        if (*(int32_t *)(obj + 0xEC) > 0) {
            *(int32_t *)(obj + 0xEC) -= (int32_t)arg2;
            if (*(int32_t *)(obj + 0xEC) > 0) {
                return 0;
            }
            *(int16_t *)(obj + 0xCC) = *(int16_t *)(obj + 0xF2);
        }
        actor_timebonus_update(obj, (int32_t)arg2);
        return actor_base_dispatch(cmd, obj, (void *)(uintptr_t)arg2, arg3);

    case 10:
        return 0;

    default:
        return actor_base_dispatch(cmd, obj, (void *)(uintptr_t)arg2, arg3);
    }
}
