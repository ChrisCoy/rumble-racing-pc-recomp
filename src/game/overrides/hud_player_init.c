/* Host override of game/hud/hud_player_init.c (func_001D2810):
 * The original uses MIPS LIVE_A0() to pass the $a0 register (which still holds s0)
 * to hud_powerup_a_reset_count / hud_powerup_b_reset_count / hud_player_init_widgets.
 * On x86, stripping __asm__("$4") leaves LIVE_A0() uninitialized. Pass s0 explicitly. */
#include "ps2types.h"

extern void hud_player_set_car_state(u8 *obj, u32 val);
extern void hud_anim_mgr_set_origin(f32 x, f32 y, f32 z, s32 mgr);
extern void hud_anim_mgr_init(u8 *mgr);
extern void hud_player_reset_flags(u8 *obj);
extern void hud_powerup_a_reset_count(u8 *base);
extern void hud_powerup_b_reset_count(u8 *base);
extern void hud_player_init_widgets(u8 *obj);
extern void hud_player_reset_banner(u8 *base);

void hud_player_init(u32 a0_in, u32 val)
{
    u8 *s0 = (u8 *)(uintptr_t)a0_in;
    u32 row;

    hud_player_set_car_state(s0, val);
    row = (u32)s0[3142] << 8;
    hud_anim_mgr_set_origin(*(f32 *)(uintptr_t)(0x001F16F0u - 15068u + row),
                            *(f32 *)(uintptr_t)(0x001F16F0u - 15064u + row),
                            *(f32 *)(uintptr_t)(0x001F16F0u - 15060u + row),
                            (s32)(uintptr_t)(s0 + 3056));
    hud_anim_mgr_init(s0 + 3056);
    hud_player_reset_flags(s0);
    hud_powerup_a_reset_count(s0);
    hud_powerup_b_reset_count(s0);
    hud_player_init_widgets(s0);
    hud_player_reset_banner(s0);
}
