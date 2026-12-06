/* Override of ps2-decomp/src/game/frontend/frontend_play_intro_movies.c (func_00183750).
 * Plays EAGAMES.FLM -> SPLASH1.LSC (IPU) -> INTRO.FLM through mpeg_play_file and the real
 * GS/IPU backend. Skipped when RR_SKIP_MOVIES=1, or when RR_INPUT_SCRIPT is set without
 * RR_PLAY_MOVIES=1 (keeps headless test input scripts deterministic). */
#include <stdint.h>
#include <stdlib.h>

extern void mpeg_sys_init(void);
extern void mpeg_sys_shutdown(void);
extern void mpeg_play_file(void* path, const void* skip_cb, int a2, int a3);
extern int cdrom_load_file(const void* path, uint32_t* out_size);
extern uint32_t ipu_decode_image(int buf, uint32_t size);
extern void heap_free(int ptr);
extern void ui_select_bimg(int id);
extern void ui_draw_wave_background(int mask);
extern void gfx_init_frame_state(void);
extern void gfx_begin_frame(void);
extern void gfx_clear_screen(float r, float g, float b);
extern void gs_swap_buffers(void);
extern void gs_ot_kick(void);

extern uint32_t D_001F2B1C; /* GP32(0x142c): active IPU bimg/loadscreen handle */

void frontend_play_intro_movies(void) {
    if (getenv("RR_SKIP_MOVIES")) return;
    if (getenv("RR_INPUT_SCRIPT") && !getenv("RR_PLAY_MOVIES")) return;

    ui_select_bimg(-1);
    mpeg_sys_init();
    gfx_init_frame_state();
    mpeg_play_file((void*)"cdrom0:\\DATA\\OPENING\\EAGAMES.FLM;1", NULL, 0, 0);
    mpeg_sys_shutdown();

    /* Show SPLASH1.LSC (original plays 310 frames = ~5.2s; RR_MAX_SPLASH_FRAMES caps headless runs). */
    uint32_t sz = 0;
    int res = cdrom_load_file("\\DATA\\OPENING\\SPLASH1.LSC", &sz);
    if (res != 0) {
        D_001F2B1C = ipu_decode_image(res, sz);
        heap_free(res);
    } else {
        D_001F2B1C = 0;
    }

    int splash_frames = 0x136;
    const char* max_sf = getenv("RR_MAX_SPLASH_FRAMES");
    if (max_sf) {
        int n = atoi(max_sf);
        if (n >= 0 && n < splash_frames) splash_frames = n;
    }

    for (int i = 0; i < splash_frames; ++i) {
        gfx_begin_frame();
        gfx_clear_screen(0.0f, 0.0f, 0.0f);
        if (D_001F2B1C != 0) {
            ui_draw_wave_background(0x800);
        }
        gs_swap_buffers();
        gs_ot_kick();
    }

    ui_select_bimg(-1);

    mpeg_sys_init();
    mpeg_play_file((void*)"cdrom0:\\DATA\\OPENING\\INTRO.FLM;1", (const void*)1, 0, 2);
    mpeg_sys_shutdown();
    ui_select_bimg(-1);
}
