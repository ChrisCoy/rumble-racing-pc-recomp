/* RR_FORCE_SAVE=<present#>: host debug hook. At that present, drive the game's REAL save state machine
 * (memcard_prepare_save_dir -> memcard_ui_update_dialogs states 2..) as if the player confirmed "save new game".
 * Exercises memcard_* + mc_host from inside rr_game. Off by default. */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <malloc.h>

extern int memcard_prepare_save_dir(void);
extern void memcard_ui_update_dialogs(int a0);
extern uint8_t D_0022B1D9, D_0022B1CC;
extern int8_t D_0022B1D8;

/* The real icon buffers come from 'ico ' chunks of DATA/FEND/FE2.TRK (RR_HandleIco -> ctx+0x97C[]),
 * loaded by the frontend resource stream that has not run natively yet. Stand in with zeroed buffers. */
extern void *D_001F28FC;
static void fill_icons(void) {
    uint32_t *c = (uint32_t *)D_001F28FC;
    if (!c) return;
    for (int i = 0; i < 3; i++) {
        if (!c[0x97C/4 + i]) {
            c[0x97C/4 + i] = (uint32_t)(uintptr_t)memset(_aligned_malloc(0x16e18, 64), 0, 0x16e18);
            fprintf(stderr, "[force-save] stub ico buf %d\n", i);
        }
    }
}

void rr_force_save_tick(void) {
    static int target = -2, n = 0, phase = 0, steps = 0, held = 2;
    if (target == -2) { const char *e = getenv("RR_FORCE_SAVE"); target = e ? atoi(e) : -1; }
    if (target < 0 || phase == 2) return;
    n++;
    if (phase == 0 && n >= target) {
        fill_icons();
        D_0022B1CC = 1; D_0022B1D8 = -1;
        int ok = memcard_prepare_save_dir();
        fprintf(stderr, "[force-save] prepare_save_dir=%d state=%u\n", ok, D_0022B1D9);
        D_0022B1D9 = ok ? 2 : 0xFD;
        phase = ok ? 1 : 2; held = D_0022B1D9;
    } else if (phase == 1) {
        /* frontend poll resets these every frame: restore our own state machine values */
        D_0022B1CC = 1; D_0022B1D9 = (int8_t)held;
        memcard_ui_update_dialogs(0);
        held = D_0022B1D9;
        if (++steps < 12 || D_0022B1D9 != 2) fprintf(stderr, "[force-save] step %d state=0x%02x\n", steps, D_0022B1D9);
        if (steps > 2000) phase = 2;
    }
}
