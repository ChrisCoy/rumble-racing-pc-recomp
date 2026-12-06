/* Override of ps2-decomp/src/game/frontend/frontend_play_intro_movies.c (func_00183750).
 * Plays EAGAMES.FLM and INTRO.FLM through mpeg_play_file (libmpeg2 + rr::platform::Video).
 * Skipped when RR_SKIP_MOVIES=1, or when RR_INPUT_SCRIPT is set without RR_PLAY_MOVIES=1
 * (keeps headless test input scripts deterministic). */
#include <stdlib.h>

extern void mpeg_sys_init(void);
extern void mpeg_sys_shutdown(void);
extern void mpeg_play_file(void* path, const void* skip_cb, int a2, int a3);

void frontend_play_intro_movies(void) {
    if (getenv("RR_SKIP_MOVIES")) return;
    if (getenv("RR_INPUT_SCRIPT") && !getenv("RR_PLAY_MOVIES")) return;

    mpeg_sys_init();
    mpeg_play_file((void*)"cdrom0:\\DATA\\OPENING\\EAGAMES.FLM;1", NULL, 0, 0);
    mpeg_play_file((void*)"cdrom0:\\DATA\\OPENING\\INTRO.FLM;1", (const void*)1, 0, 2);
    mpeg_sys_shutdown();
}
