/* Host overrides for stream_sys_shutdown and stream_drain_reads:
 * On PS2, D_001EF9D5 (async CD read in-flight flag) is cleared by the interrupt-driven
 * CD completion callback (stream_process_packet). On the single-threaded host port,
 * cdrom_host.c only delivers completions via rr_cd_poll() (normally called from gs_wait_vsync).
 * Tight while (D_001EF9D5 != 0) loops therefore need to pump rr_cd_poll(). */
#include "ps2types.h"

extern void stream_speech_abort(void);
extern void stream_voice_release_all_bufs(void);
extern void freelist_pool_destroy(u32 ptr);
extern void stream_slot_close(s32);
extern void res_dispatch_chunks(void);
extern void rr_cd_poll(void);

typedef struct {
    s32 field_00;
    s32 field_04;
    s32 field_08;
    u8 pad_0C[0x10];
    s32 field_1C;
    s32 field_20;
    s32 field_24;
    s32 field_28;
    u8 pad_2C[0xAC];
} Entry_0xD8;

extern s32 D_001EF9DC;
extern Entry_0xD8 D_001EF9E0[];
extern s32 D_001EFB98;
extern volatile s8 D_001EF9D5;
extern u8 D_001EF644;

void stream_sys_shutdown(void) {
    s32 saved_val;
    Entry_0xD8 *entry;
    int guard = 0;

    entry = &D_001EF9E0[D_001EF9DC];
    saved_val = entry->field_00;
    entry->field_00 = -1;

    stream_speech_abort();
    stream_voice_release_all_bufs();

    entry->field_04 = 0;
    entry->field_08 = 0;
    entry->field_1C = 0;
    entry->field_20 = 0;
    entry->field_24 = 0;
    entry->field_28 = 0;

    if (D_001EFB98 != 0) {
        freelist_pool_destroy((u32)D_001EFB98);
        D_001EFB98 = 0;
    }

    while (D_001EF9D5 != 0 && guard++ < 64) {
        rr_cd_poll();
    }
    if (D_001EF9D5 != 0) {
        D_001EF9D5 = 0;
    }

    entry->field_00 = saved_val;
    stream_slot_close(D_001EF9DC);
    entry->field_00 = -1;
}

void stream_drain_reads(void) {
    int guard = 0;
    D_001EF644 = 1;
    do {
        rr_cd_poll();
        res_dispatch_chunks();
    } while (D_001EF9D5 != 0 && guard++ < 64);
    if (D_001EF9D5 != 0) {
        D_001EF9D5 = 0;
    }
    D_001EF644 = 0;
}
