/* Host implementation of the CD layer (ps2-decomp/src/engine/platform/cdrom/*): files are read from the extracted
 * disc directory (RR_DISC_DIR) instead of through libcdvd. Slot table D_001EEFB0 keeps the original layout
 * (0x24 bytes: +0 lsn, +4 size, +0x20 in_use) so cdrom_file_size users still work; the host FILE* lives in a
 * side table. A read completes synchronously into memory, but the completion callback (registered through
 * cdrom_set_callback at gp-0x26AC, a PS2 function address) is delivered later from rr_cd_poll() (called by
 * the per-frame gs_wait_vsync below), because callers finish bookkeeping after cdrom_read_async returns. */
#include "ps2types.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern void *rr_fn_resolve(u32 value);
extern u32 heap_sys_alloc(s32 size, s32 align); /* func_001201F0 (legacy) */

extern s32 D_001EEFA4;   /* read-in-progress flag */
extern u8 D_001EEFB0[];  /* 4 x 0x24 slots */
extern u32 D_001EF044;   /* user callback (PS2 fn address) */
extern s32 D_001EF040;

static FILE *g_files[4];
static int g_pending;
static s32 g_pending_size;

s32 cdrom_alloc_slot(void) {
    for (int i = 0; i < 4; i++)
        if (D_001EEFB0[i * 0x24 + 0x20] == 0) return i;
    return -1;
}

s32 cdrom_init(void) {
    D_001EEFA4 = 0;
    D_001EF044 = 0;
    g_pending = 0;
    for (int i = 0; i < 4; i++) D_001EEFB0[i * 0x24 + 0x20] = 0;
    /* cdrom_init.c: 0x2000-byte sceCdInitEeCB buffer from the game heap (unused on the host, but the allocation
     * keeps newlib's heap layout = PS2: every later heap_sys_alloc block lands at the same address). */
    *(volatile u32 *)(uintptr_t)0x001EEFA8u = heap_sys_alloc(0x2000, 0x10); /* D_001EEFA8 */
    return 0;
}

void cdrom_set_callback(u32 fn) { D_001EF044 = fn; }

s32 cdrom_open(const char *path) {
    char full[512];
    const char *dir = getenv("RR_DISC_DIR");
    s32 slot = cdrom_alloc_slot();
    if (slot < 0) return -2;
    while (*path == 0x5C || *path == '/') path++;
    snprintf(full, sizeof full, "%s/%s", dir ? dir : ".", path);
    for (char *p = full; *p; p++) if (*p == 0x5C) *p = '/';
    FILE *f = fopen(full, "rb");
    if (getenv("RR_CD_TRACE")) fprintf(stderr, "[cd] open %s -> %s\n", full, f ? "ok" : "FAIL");
    if (!f) {
        fprintf(stderr, "[cd] open failed: %s\n", full);
        return -1;
    }
    fseek(f, 0, SEEK_END);
    u8 *e = &D_001EEFB0[slot * 0x24];
    *(u32 *)(e + 0) = 0;
    *(u32 *)(e + 4) = (u32)ftell(f);
    e[0x20] = 1;
    g_files[slot] = f;
    return slot;
}

s32 cdrom_close(s32 h) {
    if (h >= 0 && h < 4 && g_files[h]) { fclose(g_files[h]); g_files[h] = 0; }
    D_001EEFB0[h * 0x24 + 0x20] = 0;
    return 0;
}

u32 cdrom_file_size(s32 h) { return *(u32 *)&D_001EEFB0[h * 0x24 + 4]; }

s32 cdrom_read_async(s32 slot, u32 dst, u32 size, u32 offset) {
    if (D_001EEFA4 != 0) return -1;
    if (slot < 0 || slot > 3 || !g_files[slot]) return -1;
    memset((void *)(uintptr_t)dst, 0, size);
    fseek(g_files[slot], (long)offset, SEEK_SET);
    fread((void *)(uintptr_t)dst, 1, size, g_files[slot]);
    D_001EEFA4 = 1;
    D_001EF040 = (s32)size;
    g_pending = 1;
    g_pending_size = (s32)size;
    return 0;
}

void cdrom_ee_callback(u32 mode) { (void)mode; }

extern void *heap_alloc(u32 size, u32 type, u32 align);
void *cdrom_load_file(const char *path, s32 *out_size) {
    s32 h = cdrom_open(path);
    if (h < 0) return NULL;
    u32 sz = cdrom_file_size(h);
    void *mem = heap_alloc((sz + 0x7FF) & ~0x7FFu, 1, 0x40); /* game heap: callers heap_free() it */
    if (!mem) { cdrom_close(h); return NULL; }
    fseek(g_files[h], 0, SEEK_SET);
    fread(mem, 1, sz, g_files[h]);
    cdrom_close(h);
    if (out_size) *out_size = (s32)sz;
    return mem;
}

/* Deliver a finished read to the game's callback (as cdrom_ee_callback would). */
void rr_cd_poll(void) {
    if (!g_pending) return;
    g_pending = 0;
    D_001EEFA4 = 0;
    if (D_001EF044) ((void (*)(s32, s32))rr_fn_resolve(D_001EF044))(g_pending_size, 0);
}

/* gs_wait_vsync: the host frame boundary; also where CD completions are delivered. */
#ifdef _WIN32
#include <windows.h>
/* RR_PACE=1: hold each frame to 60 Hz so timed screens (loadscreen) stay visible. Off by default (tests/headless). */
static void rr_pace_60hz(void) {
    static int mode = -1;
    static LARGE_INTEGER freq, next;
    LARGE_INTEGER now;
    if (mode < 0) { const char *e = getenv("RR_PACE"); mode = (e && e[0] == '1'); QueryPerformanceFrequency(&freq); QueryPerformanceCounter(&next); }
    if (!mode) return;
    next.QuadPart += freq.QuadPart / 60;
    QueryPerformanceCounter(&now);
    if (now.QuadPart > next.QuadPart + freq.QuadPart / 10) { next = now; return; }
    while (now.QuadPart < next.QuadPart) {
        if (next.QuadPart - now.QuadPart > freq.QuadPart / 500) Sleep(1);
        QueryPerformanceCounter(&now);
    }
}
#else
static void rr_pace_60hz(void) {}
#endif

extern void rr_clock_wait_vsync(void);
extern int rr_clock_field(void);
extern s16 D_001EF380; /* interlace field parity ($gp-0x2370) */
/* Retail gs_wait_vsync is `D_001EF380 = (sceGsSyncV() == 0)` (pc 0x122828): every wait re-latches the field, not
 * only gs_swap_buffers. The override skipped the store, so load-loop waits never updated it (memdiff #61). */
void gs_wait_vsync(void) {
    rr_pace_60hz();
    rr_clock_wait_vsync();
    D_001EF380 = (s16)(rr_clock_field() == 0);
    rr_cd_poll();
}
