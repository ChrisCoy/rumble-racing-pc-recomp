/*
 * Rumble Racing (SLUS_201.74) — Standalone Debug Sandbox & Trainer Mod — NATIVE PORT
 *
 * Port of ps2-decomp/mods/debug_sandbox/debug_mod.c (decomp commit 670e5c5). On the PS2 the mod is injected at
 * 0x01F40000 and wired with 7 JAL patches (inject_mod.py). Here it is linked into rr_game and wired with linker
 * --wrap on the same native game functions (see the HOOK sections and CMakeLists.txt RR_MOD_WRAPS); every wrapper
 * falls through to the real function unless RR_MOD contains "sandbox". Game RAM is identity-mapped at the PS2
 * addresses in the 32-bit build, so every raw 0x001Fxxxx access below is unchanged from the PS2 mod; only the
 * calls through PS2 code addresses became direct calls to the native functions (legacy_common.py float-first
 * argument order). Keep the logic in sync with the decomp mod: the A/B suite (tools/sandbox/) relies on it.
 *
 * Controls:
 *   - Direct Boot: skips Memory Card dialog & Frontend, spawns straight into Sandbox.
 *   - In-Game:
 *       SELECT or L1+R1       -> Toggle Trainer Menu
 *       D-Pad Up / Down       -> Select menu item
 *       D-Pad Left / Right    -> Change value (Car, Class, Track, Cars, Power-Up)
 *       Cross (X)             -> Execute / Swap / Use Power-Up / Teleport
 *       Square                -> Apply selected Power-Up as Self Buff/Debuff (with HUD)
 *       Triangle              -> Grant selected Power-Up to HUD Slot (or Save Teleport Spot)
 */

/* The PS2 mod is built with ps2dev GCC (r5900), which converts decimal float literals rounding toward zero
   (4.9f -> 0x409CCCCC, 0.1f -> 0x3DCCCCCC; seen in the injected mod image). Clang applies FENV_ROUND to literal
   conversion and constant folding (it warns that runtime FP is not affected: the game thread already runs EE RZ),
   so the native mod's spawn coordinates / tunables are the same bits as the PS2 mod's (memdiff #9). */
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunknown-pragmas"
#pragma STDC FENV_ROUND FE_TOWARDZERO
#pragma clang diagnostic pop

typedef unsigned char      u8;
typedef unsigned short     u16;
typedef unsigned int       u32;
typedef signed char        s8;
typedef signed short       s16;
typedef signed int         s32;

/* ---- Game Globals (verified from SLUS_201.74) ---- */
#define G_GAME_STATE      (*(volatile u8  *)0x001F21E4) /* 4=running, 0xB=exit loop, 0xD=results */
#define G_IS_FRONTEND     (*(volatile u8  *)0x001F21BE) /* 1=Frontend, 0=Race */
#define G_IS_2P           (*(volatile u8  *)0x001F21BF) /* 0=1P, 1=2P */
#define G_RESTART_RACE    (*(volatile u8  *)0x001F21B3) /* 1=reload race without returning to FE */
#define G_PAUSE_FLAG      (*(volatile s8  *)0x001F2145) /* <0=unpaused, >=0=paused */
#define G_RACE_TICKS      (*(volatile s32 *)0x001F22B8) /* 1200 Hz race timer */
#define G_NUM_PLAYERS_CFG (*(volatile u8  *)0x0022871A)
#define G_RACE_MODE_CFG   (*(volatile u8  *)0x0022871B) /* 5=1-car solo */
#define G_IS_ATTRACT      (*(volatile u8  *)0x00228722)
#define G_IS_SERIES       (*(volatile u8  *)0x00228887)
#define G_NUM_CARS        (*(volatile u8  *)0x001F2170) /* 1..8 */
#define G_P1_CAR_ID       (*(volatile u8  *)0x001F2172) /* 0..35 */
#define G_P1_CAR_CLASS    (*(volatile u8  *)0x001F2173) /* 0=Rookie, 1=Pro, 2=Elite */
#define G_TRACK_LOC_IDX   (*(volatile s16 *)0x001F29F6) /* 0..7 */
#define G_TRACK_FILENAME  ((volatile char *)0x001F29B0) /* e.g. "DA1.TRK" */
#define G_FE_CTX_PTR      (*(volatile u32 *)0x001F28FC) /* psGp0000120c */
#define G_FONT_CTX_PTR    (*(volatile u32 *)0x001E9AB0) /* DAT_001e9ab0 */
#define G_HUD_BASE_PTR    (*(volatile u32 *)0x001EEED0) /* DAT_001eeed0 */
#define G_P1_CAR_PTR      (*(volatile u32 *)0x001F22A0) /* Player 1 live car struct */
#define G_PAD1_RAW_BUF    ((volatile u8   *)0x001EF600) /* Processed pad1 buf (+2 = u16 active-high buttons) */
#define G_PAD1_STATE_BUF  ((volatile u8   *)0x001EF390) /* Pad1 state (+2 = 1 when valid) */
#define G_CAR_TABLE_BASE  ((const u32     *)0x001EAC80) /* 36 entries, stride 28 bytes (7 u32s) */
#define G_PUP_TABLE_BASE  ((const u32     *)0x001EB7E0) /* 12 entries, stride 12 bytes (3 u32s) */
#define G_CAM_1P_FLAG     (*(volatile u8  *)0x00228880) /* 1 = 1P camera active */
#define G_DIFFICULTY_CFG  (*(volatile u8  *)0x00228875) /* 0..2 */
#define G_POWERUPS_CFG    (*(volatile u8  *)0x00228876) /* 1 = Power-Ups ON */
#define G_PROFILE_INIT    (*(volatile u8  *)0x00228640) /* 1 = initialized */

/* ---- Native Game Functions (PS2 address -> native name; float parameters first, like legacy_common.py) ---- */
#include "../rr_mods.h"

typedef void (*fn_void_t)(void);
extern void prim_set_viewport(u32 x, u32 y, u32 w, u32 h);           /* 0x00170370 */
extern void text_set_clip_rect(u32 x, u32 y, u32 w, u32 h);          /* 0x0012B810 */
extern void text_set_immediate_mode(u8 immediate);                   /* 0x0012B380 */
extern void text_set_font(u32 slot);                                 /* 0x0012B370 */
extern void text_set_advance_scale(float scale);                     /* 0x0012B870 */
extern void text_set_scale_xy(float sx, float sy);                   /* 0x0012B880 */
extern void text_set_flags(u32 flags);                               /* 0x0012B8F0 */
extern void text_draw(float x, float y, const char *s);              /* 0x0012B3A0 */
extern void gfx_draw_quad_solid(float x, float y, float w, float h, const float *rgba); /* 0x001AEC40 */
extern void car_powerup_activate(void *car, s32 id, s32 is_self, s32 charge);          /* 0x0017F500 */
extern s32  car_apply_powerup_status(void *car, s32 id, s32 duration, s32 flags);      /* 0x0017FDB0 */
extern s32  car_grant_powerup(u8 *car, s32 id);                       /* 0x00180A60 */
extern u32  car_powerup_roll_random(u8 *car);                         /* 0x0017F3D0 */
extern void car_powerup_reset_all(u8 *car);                           /* 0x0017F310 */
extern void hud_powerup_slots_clear_all(s32 player_idx);              /* 0x001D4160 */
extern void hud_powerup_b_add(float scale, void *hud_p1, u32 hud_id); /* 0x001D36F0 */
extern void fx_spawn_impact_burst(float radius, float power, const void *pos4, const void *owner); /* 0x00147430 */
extern void audio_play_ui_sfx(s16 sfx_id, u8 arg2);                   /* 0x001AB7D0 */

/* Originals of the wrapped hook sites (linker --wrap) */
extern void __real_race_sim_update_frame(void);                       /* 0x00166110 */
extern void __real_race_render_frame(void);                           /* 0x00166480 */
extern void __real_frontend_screen_main_menu(void);                   /* 0x001898F0 */

#define orig_race_update     __real_race_sim_update_frame
#define orig_race_render     __real_race_render_frame
#define gfx_set_2d_viewport(x, y, w, h) prim_set_viewport((u32)(x), (u32)(y), (u32)(w), (u32)(h))
#define font_set_viewport(x, y, w, h)   text_set_clip_rect((u32)(x), (u32)(y), (u32)(w), (u32)(h))
#define font_set_mode_a(v)   text_set_immediate_mode((u8)(v))
#define font_set_mode_b(v)   text_set_font((u32)(v))
#define font_set_z(v)        text_set_advance_scale(v)
#define font_set_scale(a, b) text_set_scale_xy((a), (b))
#define font_set_align(v)    text_set_flags((u32)(v))
#define font_draw_text(x, y, s) text_draw((x), (y), (s))
#define gfx_draw_box(x, y, w, h, c) gfx_draw_quad_solid((x), (y), (w), (h), (c))
#define game_powerup_trigger(car, id, s, c) car_powerup_activate((void *)(car), (id), (s), (c))
#define game_apply_effect(car, id, d, f)    car_apply_powerup_status((void *)(car), (id), (d), (f))
#define game_grant_powerup(car, id)  ((u32)car_grant_powerup((u8 *)(car), (s32)(id)))
#define game_roll_joker(car)         car_powerup_roll_random((u8 *)(car))
#define game_clear_held(car)         car_powerup_reset_all((u8 *)(car))
#define game_hud_clear_held(i)       hud_powerup_slots_clear_all(i)
#define game_hud_add_active(s, h, id) hud_powerup_b_add((s), (void *)(h), (id))
#define game_bomb_detonate(r, p, pos, owner) fx_spawn_impact_burst((r), (p), (pos), (const void *)(owner))
#define game_play_sfx(id, a)         audio_play_ui_sfx((s16)(id), (u8)(a))

/* ---- DualShock 2 Button Bits in *(u16*)(0x001EF600 + 2) ----
 * FUN_00122A00 already does CONCAT11(buf[2], buf[3]) ^ 0xFFFF (active-high, byte-swapped). */
#define PAD_L2       0x0001u
#define PAD_R2       0x0002u
#define PAD_L1       0x0004u
#define PAD_R1       0x0008u
#define PAD_TRIANGLE 0x0010u
#define PAD_CIRCLE   0x0020u
#define PAD_CROSS    0x0040u
#define PAD_SQUARE   0x0080u
#define PAD_SELECT   0x0100u
#define PAD_L3       0x0200u
#define PAD_R3       0x0400u
#define PAD_START    0x0800u
#define PAD_UP       0x1000u
#define PAD_RIGHT    0x2000u
#define PAD_DOWN     0x4000u
#define PAD_LEFT     0x8000u

/* ---- Official Track Catalog (extracted from FE2.TRK TEXTBOX.TXR + 0x001EB9C0) ---- */
typedef struct {
    const char *file;
    const char *label;
    s16         loc_idx;
    u8          sub_idx;
    u8          is_custom;
} TrackEntry;

static const TrackEntry kTracks[] = {
    { "DA1.TRK", "DEBUG SANDBOX ARENA (Custom Map)",    0, 0, 1 },
    { "DA1.TRK", "Flip Out (Daytona - DA1)",              0, 0, 0 },
    { "DA2.TRK", "Gauntlet (Daytona - DA2)",              0, 1, 0 },
    { "MA1.TRK", "Passing Through (Mountain Air - MA1)",  1, 0, 0 },
    { "MA2.TRK", "Falls Down (Mountain Air - MA2)",       1, 1, 0 },
    { "MP1.TRK", "Touch and Go (Metropolis - MP1)",       2, 0, 0 },
    { "MP2.TRK", "High Roller (Metropolis - MP2)",        2, 1, 0 },
    { "BB1.TRK", "Sun Burn (Beach Blast - BB1)",          3, 0, 0 },
    { "BB2.TRK", "Surf and Turf (Beach Blast - BB2)",     3, 1, 0 },
    { "BL1.TRK", "So Refined (Bad Lands - BL1)",          4, 0, 0 },
    { "BL2.TRK", "Coal Cuts (Bad Lands - BL2)",           4, 1, 0 },
    { "SE1.TRK", "True Grits (Southern Expo - SE1)",      5, 0, 0 },
    { "SE2.TRK", "Over Easy (Southern Expo - SE2)",       5, 1, 0 },
    { "JT1.TRK", "Circus Minimus (Joker's Turf - JT1)",   6, 0, 0 },
    { "JT2.TRK", "Outer Limits (Joker's Turf - JT2)",     6, 1, 0 },
    { "DA3.TRK", "Wild Kingdom (Stadium - DA3)",          7, 0, 0 },
    /* is_custom 2: arena terrain on another retail track + Zone F gallery of that track's breakable props */
    { "SE1.TRK", "SANDBOX ARENA + SE1 PROPS (Zone F)",    5, 0, 2 },
    /* (no gallery for JT1: no breakable props; DA1 / DA3: their only one is a 0x480 record, never spawned) */
    { "DA2.TRK", "SANDBOX ARENA + DA2 PROPS (Zone F)",    0, 1, 2 },
    { "MA1.TRK", "SANDBOX ARENA + MA1 PROPS (Zone F)",    1, 0, 2 },
    { "MA2.TRK", "SANDBOX ARENA + MA2 PROPS (Zone F)",    1, 1, 2 },
    { "MP1.TRK", "SANDBOX ARENA + MP1 PROPS (Zone F)",    2, 0, 2 },
    { "MP2.TRK", "SANDBOX ARENA + MP2 PROPS (Zone F)",    2, 1, 2 },
    { "BB1.TRK", "SANDBOX ARENA + BB1 PROPS (Zone F)",    3, 0, 2 },
    { "BB2.TRK", "SANDBOX ARENA + BB2 PROPS (Zone F)",    3, 1, 2 },
    { "BL1.TRK", "SANDBOX ARENA + BL1 PROPS (Zone F)",    4, 0, 2 },
    { "BL2.TRK", "SANDBOX ARENA + BL2 PROPS (Zone F)",    4, 1, 2 },
    { "SE2.TRK", "SANDBOX ARENA + SE2 PROPS (Zone F)",    5, 1, 2 },
    { "JT2.TRK", "SANDBOX ARENA + JT2 PROPS (Zone F)",    6, 1, 2 },
};
#define NUM_TRACKS ((int)(sizeof(kTracks) / sizeof(kTracks[0])))
#define NUM_CARS   36
#define NUM_PUPS   12

/* ---- Official Power-Up Names (100% verified from 001463D0 / 0017F500 / 00182120) ---- */
static const char *kPowerUpNames[NUM_PUPS] = {
    "0: Bad Gas [Debuff]",
    "1: Power Surge [Buff/Ram]",
    "2: Freeze [Debuff/Ice]",
    "3: Bomb [Attack/Blast]",
    "4: Joker [Random]",
    "5: Twister [Tornado]",
    "6: Nitro [Speed Boost]",
    "7: Oil Slick [Debuff/Spin]",
    "8: Shield [Force Field]",
    "9: Shockwave [Blast+Boost]",
    "10: Super Grip [Traction]",
    "11: Storm Cloud [Leader]"
};

static const char *kDebuffNames[] = {
    "Blown Engine / Bad Gas",
    "Sliding / Oil Slick",
    "Frozen / Ice Block",
    "Bomb Explosion (Hit Self)",
    "Twister Spin-Launch",
    "Storm Cloud (Slowdown)"
};
#define NUM_DEBUFFS ((int)(sizeof(kDebuffNames) / sizeof(kDebuffNames[0])))

static const char *kClassNames[3] = { "Rookie", "Pro", "Elite" };

/* ---- Mod State (isolated .data/.bss at 0x01F40000+) ---- */
static u16 g_pad_prev       = 0;
static u16 g_pad_held       = 0;
static u16 g_pad_pressed    = 0;

static int g_sandbox_active = 0;
static int g_menu_open      = 0;
static int g_cursor         = 0;
static int g_car_id         = 0;
static int g_car_class      = 0; /* Rookie by default (matches normal game feel) */
static int g_track_idx      = 0; /* Custom Debug Sandbox Arena by default! */
static int g_custom_map_active = 1;
static int g_num_cars       = 1; /* Solo by default */
static int g_powerup_id     = 6; /* Nitro by default */
static int g_debuff_idx     = 0; /* Blown Engine / Bad Gas by default */
static int g_inf_shield     = 0;

static int   g_has_saved_pos = 0;
static float g_saved_mtx[16]; /* Full 4x4 transform (right, up, fwd, pos) from body + 0xA0..0xDC */

static int g_in_race_render = 0; /* native: HOOK 5 only patched race_render_frame's call (not the frontend 3D scene) */

#define MENU_ITEMS 11

/* ---- Tiny Self-Contained String / Formatting Helpers ---- */
static char *str_append(char *dst, const char *src) {
    while (*src) {
        *dst++ = *src++;
    }
    *dst = '\0';
    return dst;
}

static char *int_append(char *dst, int val) {
    char tmp[16];
    int n = 0;
    u32 u;
    if (val < 0) {
        *dst++ = '-';
        u = (u32)(-val);
    } else {
        u = (u32)val;
    }
    if (u == 0) {
        *dst++ = '0';
        *dst = '\0';
        return dst;
    }
    while (u > 0 && n < 15) {
        tmp[n++] = (char)('0' + (u % 10u));
        u /= 10u;
    }
    while (n > 0) {
        *dst++ = tmp[--n];
    }
    *dst = '\0';
    return dst;
}

static void copy_track_name(const char *src) {
    volatile char *dst = G_TRACK_FILENAME;
    int i = 0;
    while (src[i] && i < 15) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

static const char *get_car_name(int car_id) {
    if (car_id < 0 || car_id >= NUM_CARS) return "Unknown";
    u32 ptr = G_CAR_TABLE_BASE[car_id * 7];
    if (ptr < 0x00100000u || ptr > 0x0024B000u) return "Car";
    return (const char *)ptr;
}

static u32 get_p1_body(u32 car) {
    if (car == 0) return 0;
    u32 phys = *(volatile u32 *)(car + 0xEC);
    if (phys == 0) return 0;
    return *(volatile u32 *)(phys + 0x0C);
}

/* ---- Pad Polling ---- */
static void update_pad(void) {
    u16 cur = 0;
    if (G_PAD1_STATE_BUF[2] != 0 && G_PAD1_RAW_BUF[0] == 0) {
        cur = *(volatile u16 *)(G_PAD1_RAW_BUF + 2);
    }
    g_pad_pressed = (u16)(cur & ~g_pad_prev);
    g_pad_held    = cur;
    g_pad_prev    = cur;
}

static int toggle_combo_pressed(void) {
    if (g_pad_pressed & PAD_SELECT) return 1;
    if ((g_pad_held & PAD_L1) && (g_pad_pressed & PAD_R1)) return 1;
    if ((g_pad_held & PAD_R1) && (g_pad_pressed & PAD_L1)) return 1;
    return 0;
}

/* ---- Native 2D UI Helpers ---- */
static void ui_begin(void) {
    gfx_set_2d_viewport(0, 0, 512, 448);
    font_set_viewport(0, 0, 512, 448);
    font_set_mode_a(1);
    font_set_mode_b(3);
    font_set_z(1.0f);
    font_set_scale(0.85f, 0.85f);
    font_set_align(0);
}

static void ui_set_text_color(u8 r, u8 g, u8 b, u8 a) {
    u32 ctx = G_FONT_CTX_PTR;
    if (ctx == 0) return;
    *(volatile u8  *)(ctx + 0xF0) = 0;
    *(volatile u32 *)(ctx + 0xF8) = 0x3BC49BA6u;
    *(volatile u32 *)(ctx + 0xFC) = 0x3BE56042u;
    *(volatile u8  *)(ctx + 0xDC) = 0x12;
    *(volatile u8  *)(ctx + 0x94) = r;
    *(volatile u8  *)(ctx + 0x95) = g;
    *(volatile u8  *)(ctx + 0x96) = b;
    *(volatile u8  *)(ctx + 0x97) = a;
}

static void ui_draw_text(float x, float y, const char *s, u8 r, u8 g, u8 b) {
    if (G_FONT_CTX_PTR == 0) return;
    ui_set_text_color(r, g, b, 255);
    font_draw_text(x, y, s);
}

/* ---- Power-Up / Buff / Debuff Helpers (with real HUD UI sync!) ---- */
static u32 effect_to_hud_id(int id) {
    switch (id) {
        case 0:  return 13; /* Bad Gas active debuff icon */
        case 2:  return 14; /* Freeze active debuff icon */
        case 3:  return 15; /* Bomb active icon */
        case 6:  return 12; /* Nitro/Boost active buff icon */
        case 7:  return 16; /* Oil Slick active debuff icon */
        case 1:  return 1;  /* Power Surge active buff icon */
        case 8:  return 8;  /* Shield active buff icon */
        case 10: return 10; /* Super Grip active buff icon */
        default: return 0xFFFFFFFFu;
    }
}

/* Effect deferred until a slot frees up (all 4 active-effect slots were full) */
#define PEND_MAX_FRAMES 120
static int g_pend_id     = -1;
static int g_pend_dur    = 0;
static int g_pend_frames = 0;

/* Apply an effect and add its HUD icon ONLY if the game accepted it (FUN_0017FDB0 returns -1 on reject) */
static void apply_effect_and_hud(u32 car, int id, int duration) {
    if (game_apply_effect(car, id, duration, 0) == -1) return;

    /* Add/refresh the active icon & countdown bar in the game's HUD! */
    u32 hud_base = G_HUD_BASE_PTR;
    u32 hud_id   = effect_to_hud_id(id);
    if (hud_base != 0 && hud_id != 0xFFFFFFFFu) {
        game_hud_add_active(1.0f, hud_base + 0x640u, hud_id);
    }
}

/* Called every frame after the game's tick: finish a deferred apply once the expiring slot is freed */
static void pending_effect_tick(u32 car) {
    if (g_pend_id < 0) return;
    if (car == 0 || *(volatile u32 *)(car + 0xEC) == 0 || ++g_pend_frames > PEND_MAX_FRAMES) {
        g_pend_id = -1;
        return;
    }
    if (*(volatile u8 *)(car + 0x136) < 4) {
        int id = g_pend_id;
        g_pend_id = -1;
        apply_effect_and_hud(car, id, g_pend_dur);
    }
}

static void apply_buff_or_debuff_with_hud(u32 car, int id, int duration) {
    if (car == 0 || *(volatile u32 *)(car + 0xEC) == 0) return;

    /* Bomb (3) is an instant detonation, not a timed buff */
    if (id == 3) {
        u32 body = get_p1_body(car);
        if (body != 0) {
            /* 16-byte aligned: game_bomb_detonate reads it with a 128-bit lq (low 4 address bits ignored) */
            float pos4[4] __attribute__((aligned(16)));
            pos4[0] = *(volatile float *)(body + 0xD0);
            pos4[1] = *(volatile float *)(body + 0xD4);
            pos4[2] = *(volatile float *)(body + 0xD8);
            pos4[3] = 1.0f;
            game_bomb_detonate(4.0f, 6.25f, pos4, 0);
        }
        return;
    }

    /* Twister (5) & Storm Cloud (11) are spawned world entities */
    if (id == 5 || id == 11) {
        game_powerup_trigger(car, id, 0, 0);
        return;
    }

    /* Joker (4): roll a random power-up and grant it to HUD slot */
    if (id == 4) {
        u32 rolled = game_roll_joker(car);
        game_grant_powerup(car, rolled & 0xFFu);
        return;
    }

    /* Shockwave (9): triggers radial blast + boost directly */
    if (id == 9) {
        game_powerup_trigger(car, 9, 0, 0);
        return;
    }

    /* Make room if all 4 active effect slots are full and id is not already present */
    u8 count = *(volatile u8 *)(car + 0x136);
    if (count >= 4) {
        int already = 0;
        for (int i = 0; i < 4; i++) {
            if (*(volatile s8 *)(car + 0x138 + i * 8) == (s8)id) {
                already = 1;
                break;
            }
        }
        if (!already) {
            /* FUN_0017FDB0 rejects (-1) while count > 3, and the expiry only runs on the game's next tick:
             * expire the oldest slot now and DEFER the apply until pending_effect_tick sees a free slot. */
            *(volatile s32 *)(car + 0x13C) = 1;
            if (duration == 0) {
                duration = (int)G_PUP_TABLE_BASE[id * 3];
                if (duration <= 0) duration = 9600;
            }
            g_pend_id     = id;
            g_pend_dur    = duration;
            g_pend_frames = 0;
            return;
        }
    }

    if (duration == 0) {
        duration = (int)G_PUP_TABLE_BASE[id * 3]; /* native duration from 0x001EB7E0 */
        if (duration <= 0) duration = 9600;
    }

    apply_effect_and_hud(car, id, duration);
}

static void trigger_powerup_action(u32 car, int id) {
    if (car == 0 || *(volatile u32 *)(car + 0xEC) == 0) return;

    /* Self-buffs: apply directly with HUD timer bar */
    if (id == 1 || id == 6 || id == 8 || id == 10) {
        apply_buff_or_debuff_with_hud(car, id, 0);
        return;
    }
    /* Joker: roll & trigger */
    if (id == 4) {
        u32 rolled = game_roll_joker(car);
        trigger_powerup_action(car, (int)(rolled & 0xFFu));
        return;
    }
    /* Projectiles / World attacks (0=Bad Gas, 2=Freeze, 3=Bomb, 5=Twister, 7=Oil, 9=Shockwave, 11=Storm) */
    game_powerup_trigger(car, id, 0, 0);
}

static void grant_powerup_to_slot(u32 car, int id) {
    if (car == 0) return;
    /* If both held slots are occupied, clear held slots cleanly first so grant always succeeds */
    if (*(volatile s8 *)(car + 0x134) >= 0 && *(volatile s8 *)(car + 0x135) >= 0) {
        /* Held-item HUD belongs to the human player only (car+0xC6 == 1); AI cars must not wipe P1's icons */
        if (*(volatile u8 *)(car + 0xC6) == 1) game_hud_clear_held(0);
        *(volatile s8  *)(car + 0x134) = -1;
        *(volatile s8  *)(car + 0x135) = -1;
        *(volatile s32 *)(car + 0x124) = 0;
        *(volatile s32 *)(car + 0x128) = 0;
        *(volatile s32 *)(car + 0x12C) = 0;
        *(volatile s32 *)(car + 0x130) = 0;
    }
    game_grant_powerup(car, (u32)id);
}

static void apply_enemy_debuff_to_self(u32 car, int debuff_idx) {
    if (car == 0 || *(volatile u32 *)(car + 0xEC) == 0) return;
    u32 phys = *(volatile u32 *)(car + 0xEC);
    u32 body = *(volatile u32 *)(phys + 0x0C);

    switch (debuff_idx) {
        case 0: /* Blown Engine / Bad Gas (id=0, hud=13) */
            apply_buff_or_debuff_with_hud(car, 0, 0);
            break;
        case 1: /* Sliding / Oil Slick (id=7, hud=16) */
            apply_buff_or_debuff_with_hud(car, 7, 0);
            break;
        case 2: /* Frozen / Ice Block (id=2, hud=14) */
            apply_buff_or_debuff_with_hud(car, 2, 0);
            break;
        case 3: /* Bomb Explosion right under car (id=3) */
            apply_buff_or_debuff_with_hud(car, 3, 0);
            break;
        case 4: /* Twister Spin-Launch (exact enemy tornado impact from 00141500.c L70-75) */
            if (body != 0) {
                *(volatile float *)(body + 0xD4) += 0.8f;
                *(volatile float *)(body + 0x64) += 2.75f;
                *(volatile float *)(body + 0x80) += 5.4977875f;
                *(volatile float *)(body + 0x88) += 4.712389f;
                *(volatile u32 *)(phys + 0x1C) |= 0x22000000u;
                *(volatile u8  *)(phys + 0x6B0) = 0;
                g_menu_open = 0;
            }
            break;
        case 5: /* Storm Cloud slowdown */
            game_powerup_trigger(car, 11, 0, 0);
            break;
        default:
            break;
    }
}

static void clear_all_buffs_and_debuffs(u32 car) {
    g_inf_shield = 0;
    if (car == 0) return;

    /* Cleanly clear held power-up slots & held HUD icons */
    game_clear_held(car);

    /* Force ALL active buffs & debuffs (including infinite -1 timers) to expire next tick,
     * so FUN_0017F790 runs full physics/VFX teardown (FUN_001468E0) AND removes HUD icons (FUN_001D40E0)! */
    u8 count = *(volatile u8 *)(car + 0x136);
    if (count > 4) count = 4;
    for (int i = 0; i < (int)count; i++) {
        *(volatile s32 *)(car + 0x13C + i * 8) = 1;
    }
}

static void expire_effect_id(u32 car, s8 effect_id) {
    if (car == 0) return;
    u8 count = *(volatile u8 *)(car + 0x136);
    if (count > 4) count = 4;
    for (int i = 0; i < (int)count; i++) {
        if (*(volatile s8 *)(car + 0x138 + i * 8) == effect_id) {
            *(volatile s32 *)(car + 0x13C + i * 8) = 1;
        }
    }
}

/* ---- Physics Teleport & Launch Helpers (directly modify rigid body @ phys + 0x0C) ---- */
static void launch_car_upward(u32 car) {
    if (car == 0) return;
    u32 phys = *(volatile u32 *)(car + 0xEC);
    u32 body = (phys != 0) ? *(volatile u32 *)(phys + 0x0C) : 0;
    if (body == 0) return;

    *(volatile float *)(body + 0xD4) += 2.0f;  /* lift cleanly off ground */
    *(volatile float *)(body + 0x64) = 6.5f;   /* strong upward linear velocity (vy) */
    *(volatile u8    *)(phys + 0x6B0) = 0;     /* mark airborne for stunt controls */
}

static void save_car_transform(u32 car) {
    u32 body = get_p1_body(car);
    if (body == 0) return;
    const volatile float *src = (const volatile float *)(body + 0xA0);
    for (int i = 0; i < 16; i++) {
        g_saved_mtx[i] = src[i];
    }
    g_has_saved_pos = 1;
}

static void teleport_car_to_saved(u32 car) {
    if (!g_has_saved_pos || car == 0) return;
    u32 phys = *(volatile u32 *)(car + 0xEC);
    u32 body = (phys != 0) ? *(volatile u32 *)(phys + 0x0C) : 0;
    if (body == 0) return;

    /* Restore full 4x4 transform (orientation + position with +0.65m ground clearance) */
    volatile float *dst_body = (volatile float *)(body + 0xA0);
    volatile float *dst_copy = (volatile float *)(phys + 0xA60);
    for (int i = 0; i < 16; i++) {
        float v = g_saved_mtx[i];
        if (i == 13) v += 0.65f; /* Y position */
        dst_body[i] = v;
        dst_copy[i] = v;
    }
    dst_body[15] = 1.0f;
    dst_copy[15] = 1.0f;

    /* Sync cached car pos + collision prev_pos so collision doesn't snag on teleport */
    *(volatile float *)(car + 0x40) = dst_body[12];
    *(volatile float *)(car + 0x44) = dst_body[13];
    *(volatile float *)(car + 0x48) = dst_body[14];
    *(volatile float *)(car + 0x4C) = 1.0f;

    u32 col = *(volatile u32 *)(phys + 0x10);
    if (col != 0) {
        *(volatile float *)(col + 0x130) = dst_body[12];
        *(volatile float *)(col + 0x134) = dst_body[13];
        *(volatile float *)(col + 0x138) = dst_body[14];
        *(volatile float *)(col + 0x13C) = 1.0f;
    }

    /* Zero linear velocity, angular velocity, and accumulated forces (matches FUN_001361F0) */
    volatile u32 *b32 = (volatile u32 *)body;
    for (int i = 0; i < 20; i++) {
        b32[i] = 0; /* 0x00..0x4F forces & torques */
    }
    for (int i = 0; i < 4; i++) {
        *(volatile u32 *)(body + 0x60 + i * 4) = 0; /* linear velocity */
        *(volatile u32 *)(body + 0x80 + i * 4) = 0; /* angular velocity */
    }
    *(volatile u32 *)(body + 0x144) &= ~0x40000000u;
    *(volatile u32 *)(phys + 0x1C)  &= ~0x00100000u;
}

/* ---- Launch / Reload Sandbox Race ---- */
static void setup_car_roster(void) {
    G_NUM_CARS = (u8)g_num_cars;
    for (int i = 0; i < 8; i++) {
        volatile u8 *e = (volatile u8 *)(0x001F2170u + (u32)(i * 8));
        u8 cid = (i == 0) ? (u8)g_car_id : (u8)((g_car_id + i) % NUM_CARS);
        u8 cls = (u8)g_car_class;
        u8 base_model = *(const u8 *)(0x001EAC86u + (u32)cid * 0x1Cu);
        u8 stream_id = (u8)(cls + base_model * 3u);
        if (i == 0) {
            e[1] = 0;                 /* P1 human index */
            e[2] = cid;               /* P1 car ID (0..35) */
            e[3] = cls;               /* Rookie / Pro / Elite */
            e[4] = 0;                 /* Human driver */
            e[5] = 0;
            e[6] = stream_id;         /* GLBLDATA.PS2 car model stream index */
            e[7] = 0;
        } else {
            e[1] = 0xFF;              /* AI driver (-1) */
            e[2] = cid;
            e[3] = cls;
            e[4] = 100;               /* AI driver ('d') */
            e[5] = 0;
            e[6] = stream_id;
            e[7] = 4;
        }
    }
    *(volatile u8 *)0x0022871C = 99;  /* 99 laps for endless sandbox */

    /* Populate the race-config struct at *(u32*)0x001F21C0 (iRam001f21c0) */
    volatile u32 *cfg = *(volatile u32 * volatile *)0x001F21C0;
    if (cfg != 0) {
        cfg[0]  = 0;       /* Difficulty: Forgiving */
        cfg[2]  = 1;       /* 1 human player */
        cfg[3]  = 99;      /* Laps */
        cfg[8]  = 0x3FFFu; /* Unlock bitmask */
        cfg[9]  = 1;       /* Power-Ups: ON */
        cfg[10] = 0;       /* Normal mode */
        cfg[11] = 0;       /* Not replay */
    }
}

static void apply_track_selection(void) {
    g_custom_map_active = (int)kTracks[g_track_idx].is_custom;
    G_TRACK_LOC_IDX = kTracks[g_track_idx].loc_idx;
    *(volatile u8 *)0x002288B0 = (u8)kTracks[g_track_idx].loc_idx;
    *(volatile u8 *)0x002288B1 = kTracks[g_track_idx].sub_idx;
    copy_track_name(kTracks[g_track_idx].file);
}

static void apply_sandbox_race_config(void) {
    G_IS_2P           = 0;
    G_NUM_PLAYERS_CFG = 1;
    G_IS_SERIES       = 0;
    G_IS_ATTRACT      = 0;
    G_RACE_MODE_CFG   = (g_num_cars <= 1) ? 5 : 0;

    setup_car_roster();
    apply_track_selection();
}

static void trigger_in_place_reload(void) {
    g_has_saved_pos = 0; /* clear saved teleport spot on track/car reload */
    setup_car_roster();
    apply_track_selection();
    G_RESTART_RACE  = 1;
    G_GAME_STATE    = 0x0B; /* exits FUN_001670A0 loop -> reloads track & car immediately */
}

#include "sandbox_map.h"

/* ============================================================================
 * HOOK 0: Boot Direct-to-Sandbox (FUN_00168090 @ 0x001680B0 -> jal 0x001D0100)
 * Native: __wrap_frontend_run_screen replaces the boot-screen call of game_main_loop (on_enter == 0x00167730).
 * ============================================================================ */
static void mod_boot_hook(u32 a0, u32 a1, u32 a2, u32 a3) {
    (void)a0; (void)a1; (void)a2; (void)a3;

    /* Minimal defaults normally set by Frontend init (00184A60 & 001A5340) */
    G_CAM_1P_FLAG    = 1;
    G_DIFFICULTY_CFG = 0;
    G_POWERUPS_CFG   = 1;
    G_PROFILE_INIT   = 1;
    *(volatile float *)0x0022873C = 1.0f; /* Physics/AI scale factor */
    *(volatile u8 *)0x0022887A = 2; /* HUD gauges: Full */
    *(volatile u8 *)0x0022887B = 2;
    *(volatile u8 *)0x0022887D = 3;
    *(volatile u8 *)0x0022887E = 3;
    *(volatile u8 *)0x0022889A = 1; /* P1 auto transmission */
    *(volatile u8 *)0x0022889E = 1; /* P1 assist default */
    *(volatile u8 *)0x0022A046 = 1; /* P1 pad enable */

    /* Copy default DualShock 2 button mapping (0x001EB910 -> 0x001F2800, 13 u32s) */
    const volatile u32 *src_map = (const volatile u32 *)0x001EB910u;
    volatile u32 *dst_p1 = (volatile u32 *)0x001F2800u;
    volatile u32 *dst_p2 = (volatile u32 *)0x001F2834u;
    for (int i = 0; i < 13; i++) {
        dst_p1[i] = src_map[i];
        dst_p2[i] = src_map[i];
    }
    /* Unbind SELECT (0x0100) from Reset Vehicle so SELECT cleanly toggles our Trainer Menu */
    dst_p1[6] = 0;

    g_sandbox_active = 1;
    g_menu_open      = 0;
    apply_sandbox_race_config();
    G_IS_FRONTEND    = 0; /* Go straight into Race/Sandbox loop! */
}

/* ============================================================================
 * HOOK 1: 1P / 2P First Screen (FUN_001898F0 @ 0x00189D24 -> jal 0x00189190)
 * Native: that jal is the last statement of frontend_screen_main_menu, so the whole function is wrapped.
 * ============================================================================ */
static void mod_frontend_screen100_hook(void) {
    __real_frontend_screen_main_menu();
    update_pad();

    static const float kBannerBg[4]     = { 0.05f, 0.12f, 0.28f, 0.85f };
    static const float kBannerBorder[4] = { 0.20f, 0.75f, 1.00f, 0.95f };

    ui_begin();
    gfx_draw_box(0.08f, 0.86f, 0.84f, 0.08f, kBannerBg);
    gfx_draw_box(0.08f, 0.86f, 0.84f, 0.005f, kBannerBorder);
    gfx_draw_box(0.08f, 0.935f, 0.84f, 0.005f, kBannerBorder);

    font_set_scale(0.85f, 0.85f);
    font_set_align(0x10002);
    ui_draw_text(0.50f, 0.875f, "DEBUG SANDBOX MOD  -  PRESS [SELECT] OR [L1+R1]", 100, 230, 255);
    ui_draw_text(0.50f, 0.908f, "LAUNCHES SANDBOX + IN-GAME TRAINER MENU", 230, 230, 230);
    font_set_align(0);

    if (toggle_combo_pressed()) {
        g_sandbox_active = 1;
        g_menu_open      = 0;
        apply_sandbox_race_config();
        u32 fe = G_FE_CTX_PTR;
        if (fe != 0) {
            *(volatile s16 *)(fe + 4) = 0x07B6;
        }
        game_play_sfx(0x48, -1);
    }
}

/* ============================================================================
 * HOOK 2: Race Per-Frame Update (FUN_001670A0 @ 0x001674E0 -> jal 0x00166110)
 * ============================================================================ */
static void mod_race_update_hook(void) {
    u32 car = G_P1_CAR_PTR;

    /* Suppress game driving input while Trainer Menu is open */
    if (g_menu_open && car != 0) {
        u32 p_in = *(volatile u32 *)(car + 0x158);
        if (p_in != 0) {
            *(volatile u32 *)(p_in + 0x0C) = 0;
            *(volatile u8  *)(p_in + 0x03) = 0;
        }
    }

    orig_race_update();
    pending_effect_tick(G_P1_CAR_PTR);
    update_pad();
    sandbox_update_objects();

    car = G_P1_CAR_PTR;

    /* Maintain Infinite Shield using native engine effect (3D bubble + physics + HUD icon) */
    if (g_inf_shield && car != 0 && *(volatile u32 *)(car + 0xEC) != 0 && G_RACE_TICKS > 60) {
        if ((*(volatile u32 *)(car + 0x120) & 0x100u) == 0) {
            apply_buff_or_debuff_with_hud(car, 8, -1); /* -1 = native infinite duration! */
        }
    }

    /* Toggle Trainer Menu with SELECT or L1+R1 */
    if (toggle_combo_pressed()) {
        g_menu_open = !g_menu_open;
        g_sandbox_active = 1;
        game_play_sfx(0x46, -1);
        return;
    }

    if (!g_menu_open) return;

    /* Menu navigation */
    if (g_pad_pressed & PAD_UP) {
        g_cursor = (g_cursor + MENU_ITEMS - 1) % MENU_ITEMS;
        game_play_sfx(0x46, -1);
    } else if (g_pad_pressed & PAD_DOWN) {
        g_cursor = (g_cursor + 1) % MENU_ITEMS;
        game_play_sfx(0x46, -1);
    }

    int dir = 0;
    if (g_pad_pressed & PAD_LEFT)  dir = -1;
    if (g_pad_pressed & PAD_RIGHT) dir = +1;

    if (dir != 0) {
        switch (g_cursor) {
            case 0: g_car_id     = (g_car_id + NUM_CARS + dir) % NUM_CARS; break;
            case 1: g_car_class  = (g_car_class + 3 + dir) % 3; break;
            case 2: g_track_idx  = (g_track_idx + NUM_TRACKS + dir) % NUM_TRACKS; break;
            case 3:
                g_num_cars += dir;
                if (g_num_cars < 1) g_num_cars = 8;
                if (g_num_cars > 8) g_num_cars = 1;
                break;
            case 4: g_powerup_id = (g_powerup_id + NUM_PUPS + dir) % NUM_PUPS; break;
            case 5: g_debuff_idx = (g_debuff_idx + NUM_DEBUFFS + dir) % NUM_DEBUFFS; break;
            case 9:
                g_inf_shield = !g_inf_shield;
                if (g_inf_shield) {
                    apply_buff_or_debuff_with_hud(car, 8, -1);
                } else {
                    expire_effect_id(car, 8);
                }
                break;
            default: break;
        }
        game_play_sfx(0x46, -1);
    }

    /* Execute on Cross (X), Square, or Triangle */
    if (g_pad_pressed & PAD_CROSS) {
        switch (g_cursor) {
            case 0: /* Swap Car */
            case 1: /* Apply Car Class */
            case 2: /* Load Selected Track */
            case 3: /* Apply Car Count */
                g_menu_open = 0;
                trigger_in_place_reload();
                break;
            case 4: /* Use / Trigger Power-Up immediately */
                trigger_powerup_action(car, g_powerup_id);
                break;
            case 5: /* Apply Enemy Debuff directly onto P1 (with HUD & VFX!) */
                apply_enemy_debuff_to_self(car, g_debuff_idx);
                break;
            case 6: /* Cleanly clear ALL buffs, debuffs, held slots, and HUD icons */
                clear_all_buffs_and_debuffs(car);
                break;
            case 7: /* Launch Car Upward (Stunt Test) */
                launch_car_upward(car);
                g_menu_open = 0; /* close menu immediately so player can control stunts! */
                break;
            case 8: /* X = Teleport to saved position */
                if (g_has_saved_pos) {
                    teleport_car_to_saved(car);
                    g_menu_open = 0;
                }
                break;
            case 9: /* Toggle Infinite Shield */
                g_inf_shield = !g_inf_shield;
                if (g_inf_shield) {
                    apply_buff_or_debuff_with_hud(car, 8, -1);
                } else {
                    expire_effect_id(car, 8);
                }
                break;
            case 10: /* Exit to Main Menu */
                g_menu_open      = 0;
                g_sandbox_active = 0;
                G_RESTART_RACE   = 0;
                G_GAME_STATE     = 0x0B;
                break;
            default: break;
        }
        game_play_sfx(0x48, -1);
    } else if ((g_pad_pressed & PAD_SQUARE) && car != 0) {
        if (g_cursor == 4) {
            /* Square = Apply selected Power-Up directly onto P1 as a Buff/Debuff (with HUD!) */
            apply_buff_or_debuff_with_hud(car, g_powerup_id, 0);
            game_play_sfx(0x48, -1);
        } else if (g_cursor == 5) {
            apply_enemy_debuff_to_self(car, g_debuff_idx);
            game_play_sfx(0x48, -1);
        }
    } else if ((g_pad_pressed & PAD_TRIANGLE) && car != 0) {
        if (g_cursor == 4) {
            /* Triangle = Grant Power-Up into Held HUD Slot (fire with L1/L2) */
            grant_powerup_to_slot(car, g_powerup_id);
            game_play_sfx(0x48, -1);
        } else if (g_cursor == 8) {
            /* Triangle = Save current position & orientation for Teleport */
            save_car_transform(car);
            game_play_sfx(0x48, -1);
        }
    }
}

/* ============================================================================
 * HOOK 3: Race Per-Frame Render (FUN_001670A0 @ 0x001674E8 -> jal 0x00166480)
 * ============================================================================ */
static void mod_race_render_hook(void) {
    g_in_race_render = 1;
    orig_race_render();
    g_in_race_render = 0;

    u32 car  = G_P1_CAR_PTR;
    u32 body = get_p1_body(car);
    char line[112];

    ui_begin();

    /* Compact corner badge when menu is closed */
    if (!g_menu_open) {
        static const float kBadgeBg[4] = { 0.04f, 0.08f, 0.18f, 0.65f };
        gfx_draw_box(0.02f, 0.02f, 0.48f, 0.045f, kBadgeBg);
        font_set_scale(0.75f, 0.75f);
        char *p = str_append(line, g_custom_map_active ? "SANDBOX ARENA [SEL] " : "SANDBOX [SELECT] ");
        if (body != 0) {
            float bx = *(volatile float *)(body + 0xD0);
            float by = *(volatile float *)(body + 0xD4);
            float bz = *(volatile float *)(body + 0xD8);
            p = str_append(p, "XYZ:");
            p = int_append(p, (int)bx);
            p = str_append(p, ",");
            p = int_append(p, (int)by);
            p = str_append(p, ",");
            p = int_append(p, (int)bz);
            ui_draw_text(0.03f, 0.028f, line, 120, 235, 255);

            /* Proximity tooltip when near a dedicated Power-Up, Hazard Mine, or Golden Egg! */
            const char *near_lbl = sandbox_get_nearby_label(bx, bz);
            if (near_lbl != 0) {
                static const float kNearBg[4] = { 0.05f, 0.16f, 0.25f, 0.78f };
                gfx_draw_box(0.24f, 0.15f, 0.52f, 0.045f, kNearBg);
                font_set_align(0x10002);
                ui_draw_text(0.50f, 0.158f, near_lbl, 255, 245, 110);
                font_set_align(0);
            }
        } else {
            ui_draw_text(0.03f, 0.028f, line, 120, 235, 255);
        }
        return;
    }

    /* Full Trainer Menu Overlay */
    static const float kPanelBg[4]  = { 0.04f, 0.07f, 0.16f, 0.90f };
    static const float kHeaderBg[4] = { 0.10f, 0.25f, 0.55f, 0.95f };
    static const float kSelBg[4]    = { 0.18f, 0.48f, 0.75f, 0.85f };

    const float px = 0.05f;
    const float py = 0.08f;
    const float pw = 0.90f;
    const float row_h = 0.048f;
    const float ph = 0.13f + (float)MENU_ITEMS * row_h + 0.06f;

    gfx_draw_box(px, py, pw, ph, kPanelBg);
    gfx_draw_box(px, py, pw, 0.06f, kHeaderBg);

    font_set_scale(0.92f, 0.92f);
    ui_draw_text(px + 0.02f, py + 0.015f, "RUMBLE RACING - DEBUG SANDBOX TRAINER", 255, 255, 140);

    font_set_scale(0.75f, 0.75f);
    for (int i = 0; i < MENU_ITEMS; i++) {
        float ry = py + 0.072f + (float)i * row_h;
        if (i == g_cursor) {
            gfx_draw_box(px + 0.01f, ry - 0.003f, pw - 0.02f, row_h - 0.004f, kSelBg);
        }

        char *p = line;
        switch (i) {
            case 0:
                p = str_append(p, "Car (X=Swap): < ");
                p = int_append(p, g_car_id);
                p = str_append(p, ": ");
                p = str_append(p, get_car_name(g_car_id));
                p = str_append(p, " >");
                break;
            case 1:
                p = str_append(p, "Car Class (X=Apply): < ");
                p = str_append(p, kClassNames[g_car_class]);
                p = str_append(p, " >");
                break;
            case 2:
                p = str_append(p, "Track (X=Load): < ");
                p = str_append(p, kTracks[g_track_idx].label);
                p = str_append(p, " >");
                break;
            case 3:
                p = str_append(p, "Cars in Race (X=Apply): < ");
                p = int_append(p, g_num_cars);
                p = str_append(p, " >");
                break;
            case 4:
                p = str_append(p, "PowerUp (X=Use Sq=Self Tri=Slot): < ");
                p = str_append(p, kPowerUpNames[g_powerup_id]);
                p = str_append(p, " >");
                break;
            case 5:
                p = str_append(p, "Enemy Debuff (X=Hit Self): < ");
                p = str_append(p, kDebuffNames[g_debuff_idx]);
                p = str_append(p, " >");
                break;
            case 6:
                p = str_append(p, "Clear All Buffs, Debuffs & Slots  [X]");
                break;
            case 7:
                p = str_append(p, "Launch Car Upward (Stunt Test)  [X]");
                break;
            case 8:
                if (!g_has_saved_pos) {
                    p = str_append(p, "Teleport: [Tri]=Save Pos  (no spot saved)");
                } else {
                    p = str_append(p, "Teleport: [X]=Warp (");
                    p = int_append(p, (int)g_saved_mtx[12]);
                    p = str_append(p, ",");
                    p = int_append(p, (int)g_saved_mtx[13]);
                    p = str_append(p, ",");
                    p = int_append(p, (int)g_saved_mtx[14]);
                    p = str_append(p, ")  [Tri]=Re-Save");
                }
                break;
            case 9:
                p = str_append(p, "Infinite Shield: < ");
                p = str_append(p, g_inf_shield ? "ON" : "OFF");
                p = str_append(p, " >");
                break;
            case 10:
                p = str_append(p, "Exit to 1P/2P Main Menu  [X]");
                break;
        }

        if (i == g_cursor) {
            ui_draw_text(px + 0.025f, ry + 0.006f, line, 255, 255, 100);
        } else {
            ui_draw_text(px + 0.025f, ry + 0.006f, line, 230, 235, 245);
        }
    }

    /* Footer with live physics telemetry */
    float fy = py + 0.088f + (float)MENU_ITEMS * row_h;
    font_set_scale(0.72f, 0.72f);
    if (body != 0 && car != 0) {
        char *p = str_append(line, "POS: ");
        p = int_append(p, (int)(*(volatile float *)(body + 0xD0)));
        p = str_append(p, ", ");
        p = int_append(p, (int)(*(volatile float *)(body + 0xD4)));
        p = str_append(p, ", ");
        p = int_append(p, (int)(*(volatile float *)(body + 0xD8)));
        p = str_append(p, "  |  ACTIVE BUFFS: ");
        p = int_append(p, (int)(*(volatile u8 *)(car + 0x136)));
        p = str_append(p, "  |  MAP: ");
        p = str_append(p, (const char *)0x001F29B0);
        ui_draw_text(px + 0.025f, fy, line, 140, 255, 160);
    } else {
        ui_draw_text(px + 0.025f, fy, "D-PAD: Navigate | X: Execute | SELECT: Close", 180, 210, 255);
    }
}

/* ============================================================================
 * NATIVE WIRING: linker --wrap entry points (CMakeLists.txt RR_MOD_WRAPS). Each falls through to the real
 * function unless the sandbox mod is enabled (RR_MOD=sandbox), so the default game is unchanged.
 * ============================================================================ */
extern void __real_frontend_run_screen(u32 on_enter, u32 on_exit, u32 on_frame, u32 arg);
extern void __real_race_spawn_starting_grid(void);
extern void __real_scene_vis_draw_sectors(u32 a0, u32 a1, u32 a2);
extern s32  __real_actor_pickup_on_collect(u32 actor, u32 car);
extern s32  __real_actor_create_id(void *init_args);
extern void __real_scene_update_actor_sounds(s32 list_head);

static int g_boot_hooked = 0;

/* HOOK 0 site: game_main_loop's first call, frontend_run_screen(0x00167730, 0x00167860, 0x00167C20, 0) */
void __wrap_frontend_run_screen(u32 on_enter, u32 on_exit, u32 on_frame, u32 arg) {
    if (rr_mod_enabled(RR_MOD_SANDBOX) && !g_boot_hooked && on_enter == 0x00167730u) {
        g_boot_hooked = 1;
        mod_boot_hook(on_enter, on_exit, on_frame, arg);
        return;
    }
    __real_frontend_run_screen(on_enter, on_exit, on_frame, arg);
}

void __wrap_frontend_screen_main_menu(void) {
    if (rr_mod_enabled(RR_MOD_SANDBOX)) mod_frontend_screen100_hook();
    else __real_frontend_screen_main_menu();
}

void __wrap_race_sim_update_frame(void) {
    if (rr_mod_enabled(RR_MOD_SANDBOX)) mod_race_update_hook();
    else __real_race_sim_update_frame();
}

void __wrap_race_render_frame(void) {
    if (rr_mod_enabled(RR_MOD_SANDBOX)) mod_race_render_hook();
    else __real_race_render_frame();
}

/* HOOK 4 */
void __wrap_race_spawn_starting_grid(void) {
    if (rr_mod_enabled(RR_MOD_SANDBOX)) mod_sandbox_init_hook();
    else __real_race_spawn_starting_grid();
}

/* HOOK 5: only the race_render_frame call site was patched on the PS2 (frontend_render_3d_scene stays original) */
void __wrap_scene_vis_draw_sectors(u32 a0, u32 a1, u32 a2) {
    if (rr_mod_enabled(RR_MOD_SANDBOX) && g_in_race_render) mod_sandbox_render_world_hook(a0, a1, a2);
    else __real_scene_vis_draw_sectors(a0, a1, a2);
}

/* HOOK 6 (actor_pickup_on_collect always returns 0) */
s32 __wrap_actor_pickup_on_collect(u32 actor, u32 car) {
    if (rr_mod_enabled(RR_MOD_SANDBOX)) {
        mod_pickup_collect_hook(actor, car);
        return 0;
    }
    return __real_actor_pickup_on_collect(actor, car);
}

/* HOOK 7: RR_HandleCact's only actor_create_id call (PS2 jal 0x0016C554): Zone F prop gallery capture */
s32 __wrap_actor_create_id(void *init_args) {
    if (rr_mod_enabled(RR_MOD_SANDBOX)) gallery_capture((const u32 *)init_args);
    return __real_actor_create_id(init_args);
}

/* HOOK 8: race_sim_update_frame's scene_update_actor_sounds call (PS2 jal 0x00166408): NULL ground poly fix-up */
void __wrap_scene_update_actor_sounds(s32 list_head) {
    if (rr_mod_enabled(RR_MOD_SANDBOX)) gallery_fix_null_ground_polys();
    __real_scene_update_actor_sounds(list_head);
}

/* Mod variables the A/B harness reads/writes by name (tests/sandbox: s.sym("g_menu_open") ...). The PS2 harness
 * takes them from debug_mod.elf's .symtab; rr_game's control server (RR_CTL_PORT, `sym NAME`) answers from here. */
#define RR_SYM(v) { #v, (void *)&v }
static const RrModSym kSandboxSyms[] = {
    RR_SYM(g_sandbox_active), RR_SYM(g_menu_open), RR_SYM(g_cursor), RR_SYM(g_car_id), RR_SYM(g_car_class),
    RR_SYM(g_track_idx), RR_SYM(g_custom_map_active), RR_SYM(g_num_cars), RR_SYM(g_powerup_id),
    RR_SYM(g_debuff_idx), RR_SYM(g_inf_shield), RR_SYM(g_has_saved_pos), RR_SYM(g_saved_mtx),
    RR_SYM(g_pad_prev), RR_SYM(g_pad_held), RR_SYM(g_pad_pressed), RR_SYM(g_pend_id), RR_SYM(g_pend_dur),
    RR_SYM(g_pend_frames), RR_SYM(g_fixed_pups), RR_SYM(g_hazard_pads), RR_SYM(g_egg_pads),
    RR_SYM(g_next_actor_id), RR_SYM(g_boot_hooked), RR_SYM(g_gallery), RR_SYM(g_gallery_count),
    RR_SYM(g_gallery_captured), RR_SYM(g_gallery_seen), RR_SYM(g_gallery_reset),
    { 0, 0 },
};

/* The time-bonus class (func_001817D0, src/game/overrides/actor_timebonus_dispatch.c) is missing from
 * symbols/function_map.csv, so legacy_fntable.c has no PS2-address trampoline for it; spawn_stunt_bonus stores
 * 0x001817D0 as the class function, exactly like the PS2 mod. */
extern s32 func_001817D0(u32 cmd, u8 *obj, u32 arg2, s32 arg3);
extern void rr_fn_register_ps2(unsigned addr, void *fn);

__attribute__((constructor)) static void sandbox_mod_register(void) {
    rr_mod_register_syms(kSandboxSyms);
    rr_fn_register_ps2(0x001817D0u, (void *)func_001817D0);
}
