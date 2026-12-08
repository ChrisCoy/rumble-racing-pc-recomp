/* Host replacement for the EE COP0 Count register (294.912 MHz), used by timer_get_ticks / perf_frame_begin.
 *
 * The game derives its sim step (gp+0xBC4, clamped 10..40 ticks of 1/1200 s) from this clock. On the PS2 the GS/VU1
 * work is asynchronous DMA and costs the EE ~nothing, and frames are vsync-locked (measured dt == 20 every race
 * frame). The port does that work synchronously on the EE thread (VU1 interpreter, GS draws, present + vsync wait),
 * which would leak into dt and make the physics step jitter (24..40) and blow up contact response. So host-side
 * emulation time is excluded from the game clock via rr_clock_pause/resume. */
#include <windows.h>
#include <stdint.h>

static LARGE_INTEGER g_f, g_t0, g_pause_at;
static uint64_t g_skip;     /* excluded QPC ticks */
static uint64_t g_adv;      /* game-clock counts added by rr_clock_vsync (virtual vsync waits) */
static int g_paused;

static void init_once(void) {
    if (!g_f.QuadPart) { QueryPerformanceFrequency(&g_f); QueryPerformanceCounter(&g_t0); }
}

void rr_clock_pause(void) {
    init_once();
    if (g_paused++ == 0) QueryPerformanceCounter(&g_pause_at);
}

void rr_clock_resume(void) {
    LARGE_INTEGER n;
    if (g_paused <= 0) return;
    if (--g_paused == 0) { QueryPerformanceCounter(&n); g_skip += (uint64_t)(n.QuadPart - g_pause_at.QuadPart); }
}

static uint64_t game_counts(void) {
    LARGE_INTEGER n;
    init_once();
    QueryPerformanceCounter(&n);
    if (g_paused) n = g_pause_at;
    uint64_t d = (uint64_t)(n.QuadPart - g_t0.QuadPart) - g_skip;
    return (d / (uint64_t)g_f.QuadPart) * 294912000ull + (d % (uint64_t)g_f.QuadPart) * 294912000ull / (uint64_t)g_f.QuadPart + g_adv;
}

uint32_t rr_cop0_count(void) { return (uint32_t)game_counts(); }

/* Virtual vsync wait (gs_wait_vsync): jump the game clock to the next 59.94 Hz boundary instead of sleeping, so the
 * sim step is the PS2's vsync-locked 20 ticks (40 if the EE work overran a frame) regardless of host speed. */
void rr_clock_vsync(void) {
    const uint64_t P = 4920120ull; /* 294.912 MHz / 59.94 Hz */
    uint64_t g = game_counts();
    g_adv += (g / P + 1) * P - g;
}
