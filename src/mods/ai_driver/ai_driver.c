/*
 * AI driver mod — NATIVE PORT of `tools/campaign.py --ai-driver` v2 (ps2-decomp, decomp commit 670e5c5):
 * run the game's own CPU-driver routines on the human car (player 1 = gp+0xBB0).
 *
 * Per frame race_update_cars (func_0017AE50) updates human cars from the pad (race_update_player_car -> controls
 * in car+0xEC: +0x34 flags, +0x38 steer, +0x3C throttle, +0x40 brake) and CPU cars through the AI list gp+0x1178
 * (linked by car+0x15C, AI struct at car+0x158): ai_update_path_lookahead + ai_update_car_steering per car, then
 * ai_update_car_throttle_steer(dt) (the `jal 0x1760B0` at 0x0017B0D8), then a loop copies the AI controls into
 * car+0xEC.
 *
 * The PS2 RAM patch replaces that jal with a stub; here __wrap_ai_update_car_throttle_steer is the stub, 1:1:
 * for the human car it swaps in a private AI struct (built once per race by ai_car_init_state WITHOUT its list
 * link and without car_actor_init — the PS2 stub runs a RAM copy of func_00179E50 with those three instructions
 * NOPed), makes the AI list just [human], runs the three AI routines, copies the controls exactly like the
 * game's loop, restores everything, then calls the real ai_update_car_throttle_steer for the CPU list.
 *
 * Enabled by RR_MOD=ai_driver (or by setting bit RR_MOD_AI_DRIVER of rr_mod_flags at run time). Works with or
 * without the sandbox mod.
 */
#include "../rr_mods.h"

#include <stdint.h>

typedef uint8_t u8;
typedef int8_t s8;
typedef uint32_t u32;
typedef int32_t s32;

#define GP 0x001F16F0u
#define GPW(off) (*(volatile u32 *)(uintptr_t)(GP + (off)))
#define W32(a) (*(volatile u32 *)(uintptr_t)(a))
#define F32(a) (*(volatile float *)(uintptr_t)(a))
#define U8(a) (*(volatile u8 *)(uintptr_t)(a))

extern void __real_ai_update_car_throttle_steer(u32 dt); /* func_001760B0 */
extern void __real_car_actor_init(u8 *obj, u32 param_2); /* func_00175790 */
extern void __real_car_powerup_reset_all(void *car);      /* func_0017F310 */
extern void ai_car_init_state(u8 *car, u32 param_2);     /* func_00179E50 */
extern void ai_update_path_lookahead(void *car);         /* func_00178140 */
extern void ai_update_car_steering(void *car, u32 dt);   /* func_00178C90 */

/* Same layout/meaning as the PS2 stub's AI_DATA block (0x000F5000), for the harness / campaign status line. */
static u32 ai_drv_struct = 0;     /* +0x00 private AI struct for the human car */
static u32 ai_drv_car = 0;        /* +0x08 car it was built for */
static s32 ai_drv_last_clock = 0; /* +0x0C last race clock (gp+0xBC8) */
static u32 ai_drv_runs = 0;       /* +0x10 frames driven */
static u32 ai_drv_inits = 0;      /* +0x1C AI structs built */

static int g_suppress_car_init = 0;
static u32 g_swap_human_info = 0; /* PS2 AI_DATA+0x20: human car+0x158 while the swap window is open, else 0 */

/* PS2: car_respawn_at_node's jal 0x17F310 -> AI_RESET_STUB. A respawn inside the swap window
 * (ai_update_path_lookahead -> race_check_car_respawn -> car_respawn_at_node) would read the private AI struct's
 * byte 0 (low byte of a float) as the HUD player index (native FAULT, memdiff #58): put the human player_info back
 * around the call. */
void __wrap_car_powerup_reset_all(void *car) {
    const u32 c = (u32)(uintptr_t)car;
    if (g_swap_human_info == 0 || c != ai_drv_car) {
        __real_car_powerup_reset_all(car);
        return;
    }
    const u32 ai = W32(c + 0x158);
    W32(c + 0x158) = g_swap_human_info;
    __real_car_powerup_reset_all(car);
    W32(c + 0x158) = ai;
}

/* ai_car_init_state's `jal car_actor_init` is NOPed in the PS2 stub's copy */
void __wrap_car_actor_init(u8 *obj, u32 param_2) {
    if (g_suppress_car_init) return;
    __real_car_actor_init(obj, param_2);
}

/* func_00179E50 minus `sw v0,0x15C(a0)`, `jal func_00175790`, `sw s2,0x1178(gp)` */
static void ai_init_unlinked(u32 car) {
    const u32 saved_link = W32(car + 0x15C);
    const u32 saved_head = GPW(0x1178);
    g_suppress_car_init = 1;
    ai_car_init_state((u8 *)(uintptr_t)car, 0);
    g_suppress_car_init = 0;
    W32(car + 0x15C) = saved_link;
    GPW(0x1178) = saved_head;
}

static void drive_human_car(u32 dt) {
    const u32 car = GPW(0xBB0);
    if (car == 0) return;
    ai_drv_runs++;

    /* new race (other car object, or race clock gp+0xBC8 went backwards) -> build a fresh AI struct */
    const s32 clock = (s32)GPW(0xBC8);
    const int clock_back = clock < ai_drv_last_clock;
    ai_drv_last_clock = clock;
    if (clock_back || ai_drv_car != car || ai_drv_struct == 0) {
        ai_drv_car = car;
        ai_drv_inits++;
        const u32 human_in = W32(car + 0x158);
        ai_init_unlinked(car);
        ai_drv_struct = W32(car + 0x158);
        W32(car + 0x158) = human_in;
    }

    const u32 human_in = W32(car + 0x158);
    W32(car + 0x158) = ai_drv_struct;
    g_swap_human_info = human_in;
    const u32 saved_head = GPW(0x1178);
    const u32 saved_link = W32(car + 0x15C);
    W32(car + 0x15C) = 0;
    GPW(0x1178) = car;

    if (W32(car + 0x10C) == 0) {
        ai_update_path_lookahead((void *)(uintptr_t)car);
        ai_update_car_steering((void *)(uintptr_t)car, dt);
    }
    __real_ai_update_car_throttle_steer(dt);

    /* copy controls exactly like race_update_cars' loop after the jal */
    const u32 ec = W32(car + 0xEC);
    const u32 ai = W32(car + 0x158);
    const u8 gear = U8(ai + 0x38);
    const float thr = F32(ai + 0x34);
    u8 flags;
    if (gear == 2) {
        flags = 3;
        F32(ec + 0x3C) = thr;
    } else if (gear == 1) {
        flags = 5;
        F32(ec + 0x3C) = thr;
    } else if (gear == 0) {
        flags = 9;
        F32(ec + 0x40) = thr;
    } else {
        flags = 1;
    }
    U8(ec + 0x34) = flags;
    F32(ec + 0x38) = F32(ai + 0x2C) / F32(ec + 0x4C);

    GPW(0x1178) = saved_head;
    W32(car + 0x15C) = saved_link;
    W32(car + 0x158) = human_in;
    g_swap_human_info = 0;
}

void __wrap_ai_update_car_throttle_steer(u32 dt) {
    if (rr_mod_enabled(RR_MOD_AI_DRIVER)) drive_human_car(dt);
    __real_ai_update_car_throttle_steer(dt);
}

#define RR_SYM(v) { #v, (void *)&v }
static const RrModSym kAiSyms[] = {
    RR_SYM(ai_drv_struct), RR_SYM(ai_drv_car), RR_SYM(ai_drv_last_clock), RR_SYM(ai_drv_runs), RR_SYM(ai_drv_inits),
    { 0, 0 },
};

__attribute__((constructor)) static void ai_driver_register(void) { rr_mod_register_syms(kAiSyms); }
