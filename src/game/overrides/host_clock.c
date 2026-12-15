/* Host replacement for the EE COP0 Count register (294.912 MHz), used by timer_get_ticks / perf_frame_begin.
 *
 * The game derives its sim step (gp+0xBC4, clamped 10..40 ticks of 1/1200 s) from this clock. On the PS2 the GS/VU1
 * work is asynchronous DMA and costs the EE ~nothing, and frames are vsync-locked (measured dt == 20 every race
 * frame). The port does that work synchronously on the EE thread (VU1 interpreter, GS draws, present + vsync wait),
 * which would leak into dt and make the physics step jitter (24..40) and blow up contact response. So host-side
 * emulation time is excluded from the game clock via rr_clock_pause/resume. */
#include <windows.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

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

/* RR_DETERMINISTIC=1 (memdiff / parity test runs): the game clock no longer reads the host. It advances by a fixed
 * step per read and jumps to the next vsync boundary at every gs_swap_buffers, like the PS2 in the stepped PCSX2
 * pass, so two native runs of the same scenario produce the same RAM (sim dt, PRNG seeds from Count, perf counters). */
static int g_det = -1;
static uint64_t g_det_counts;
#define RR_DET_STEP 1024ull /* counts per Count read: < 4800 reads per frame stay inside one vsync */

static int deterministic(void) {
    if (g_det < 0) {
        const char *e = getenv("RR_DETERMINISTIC");
        g_det = e && e[0] == '1';
    }
    return g_det;
}

static uint64_t game_counts(void) {
    LARGE_INTEGER n;
    if (deterministic()) return g_det_counts += RR_DET_STEP;
    init_once();
    QueryPerformanceCounter(&n);
    if (g_paused) n = g_pause_at;
    uint64_t d = (uint64_t)(n.QuadPart - g_t0.QuadPart) - g_skip;
    return (d / (uint64_t)g_f.QuadPart) * 294912000ull + (d % (uint64_t)g_f.QuadPart) * 294912000ull / (uint64_t)g_f.QuadPart + g_adv;
}

uint32_t rr_cop0_count(void) { return (uint32_t)game_counts(); }

/* Virtual vsync wait (gs_wait_vsync): jump the game clock to the next 59.94 Hz boundary instead of sleeping, so the
 * sim step is the PS2's vsync-locked 20 ticks (40 if the EE work overran a frame) regardless of host speed. */
/* Deterministic mode has no audio device (tests/rr_game.cpp): the IOP audio model (music/speech PCM rings, voices)
 * is consumed here instead, by the 48 kHz frames the game clock advanced. A real-time device drained the music ring
 * at wall-clock speed while the unpaced game ran faster, so audio_iop_music_ring_free_slots and with it the stream
 * ring indices / buffer pool (D_001EF780/880/884, *D_001EFB90) fell behind the PS2's SPU2 playback (memdiff #15). */
extern void rr_audio_mix(float *out_stereo, uint32_t frame_count, uint32_t sample_rate);
static uint64_t g_det_audio_frames;

static void det_audio_advance(void) {
    static float scratch[2 * 1024];
    uint64_t target = g_det_counts / 6144ull; /* 294.912 MHz / 48 kHz */
    while (g_det_audio_frames < target) {
        uint64_t n = target - g_det_audio_frames;
        if (n > 1024u) n = 1024u;
        memset(scratch, 0, sizeof(float) * 2u * (size_t)n);
        rr_audio_mix(scratch, (uint32_t)n, 48000u);
        g_det_audio_frames += n;
    }
}

static long long g_swaps;   /* rr_clock_vsync calls = presented frames (gs_swap_buffers), not gs_wait_vsync */

void rr_clock_vsync(void) {
    const uint64_t P = 4920120ull; /* 294.912 MHz / 59.94 Hz */
    ++g_swaps;
    if (deterministic()) { g_det_counts = (g_det_counts / P + 1) * P; det_audio_advance(); return; }
    uint64_t g = game_counts();
    g_adv += (g / P + 1) * P - g;
}

/* Field of the current vsync (what sceGsSyncV returns on the PS2: the GS CSR FIELD bit, toggling every vsync). */
int rr_clock_field(void) {
    const uint64_t P = 4920120ull;
    uint64_t c;
    static int phase = -1;
    if (deterministic()) {
        /* The PS2 interlace field at a game frame depends on the disc's seek/read timing during loads (PCSX2 CDVD
         * model, memdiff #23), which the deterministic clock cannot reproduce: RR_DET_FIELD_PHASE=1 flips the
         * vsync-parity phase, the field counterpart of the scenarios' PRNG pokes (memdiff `#! field-phase 1`). */
        if (phase < 0) { const char *e = getenv("RR_DET_FIELD_PHASE"); phase = (e && e[0] == '1') ? 1 : 0; }
        c = g_det_counts;
        return (int)(((c / P) + (uint64_t)phase) & 1u);
    }
    c = game_counts();
    return (int)((c / P) & 1u);
}

/* Presented frames so far under the deterministic clock, -1 when it is host-timed. mc_host.c times IOP-side
 * latencies with it: on PCSX2 they are frame (vsync) time, not game-loop iterations, and counting
 * g_det_counts / P instead ran one frame early (boot gs_wait_vsync calls advance the clock without a frame). */
long long rr_clock_det_frame(void) {
    return deterministic() ? g_swaps : -1;
}

/* gs_wait_vsync (cdrom_host.c): on the PS2 it blocks until the next vsync, so code after it runs at a fixed phase
 * of the frame (game_run_race_mode: gs_wait_vsync -> timer_start, which makes the race's 2nd step exactly 20
 * ticks). The deterministic clock jumps to that boundary too; the host-timed clock already waited in real time
 * (or runs unpaced) and is left alone so movie/fade loops keep their real-time speed. */
void rr_clock_wait_vsync(void) {
    if (deterministic()) { rr_clock_vsync(); --g_swaps; }
}
