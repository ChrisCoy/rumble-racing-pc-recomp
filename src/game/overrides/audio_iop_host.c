/* Host IOP audio boundary: replaces PS2 SIF/IOP audio driver (`audio_iop_*`)
 * with native bank capture (Cvkh/Cvkb/Cshd), command buffer parsing, PS2 SPU2
 * ADPCM (VAG) decoding, and a 32-voice stereo float mixer pulled by miniaudio. */

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PS2_GP 0x001F16F0u
#define AUDIO_XFER_IN_FLIGHT (*(volatile int32_t *)(uintptr_t)(PS2_GP + 0x1AE8u))
#define AUDIO_XFER_DONE      (*(volatile int32_t *)(uintptr_t)(PS2_GP + 0x1AECu))
#define AUDIO_MUSIC_ENABLED  (*(volatile uint8_t *)(uintptr_t)(PS2_GP + 0x1FD6u))
#define AUDIO_SPEECH_ENABLED (*(volatile uint8_t *)(uintptr_t)(PS2_GP + 0x1FD9u))
#define AUDIO_IOP_READY      (*(volatile int32_t *)(uintptr_t)(PS2_GP + 0x1FE8u))

/* AUDIO.IRX answer to every command buffer (kind 5) transfer (memdiff #30, PCSX2 in all 9 sandbox_drive dumps):
 * the IOP DMAs a reply into the EE transfer buffer D_001F405C (s32 count of 0x40-B entries at +0x40, then status
 * bytes data[4..15]) and sends a SIF packet that audio_iop_sif_handler copies to D_001F3680 (state 3) when the
 * previous reply was consumed. The IOP reply slot +0x1E cycles 0..7 per reply; its IOP source +0x10 alternates
 * between two 0x2C0-B buffers. audio_poll_iop_reply consumes it and acks the slot (table D_001F4080). The host
 * music/speech rings stay authoritative, so its ring entries are informational only. */
#define AUDIO_REPLY_PKT   ((volatile uint8_t *)(uintptr_t)(PS2_GP + 0x1F90u)) /* D_001F3680 */
#define AUDIO_REPLY_STATE (*(volatile uint8_t *)(uintptr_t)(PS2_GP + 0x1FACu))
#define AUDIO_EE_XFER_BUF (*(volatile uint32_t *)(uintptr_t)0x001F405Cu)
#define AUDIO_ACK_TABLE   ((volatile uint8_t *)(uintptr_t)(PS2_GP + 0x2990u)) /* D_001F4080, 8 x 0x40 */
#define AUDIO_TX_TABLE    ((volatile uint8_t *)(uintptr_t)(PS2_GP + 0x3110u)) /* D_001F4800, 8 x 0x40 */

/* AUDIO.IRX answers audio_init's first command buffer twice (PCSX2 boot_menu f0001..f0032, memdiff #62): reply slot 0
 * is consumed by audio_init's poll loop (ack slot 0), slot 1 arrives after it and stays pending (D_001F369C = 3,
 * D_001F31DC = 1, IN_FLIGHT 0) until the first audio_flush poll acks it; replies then number 2, 3, ... one per
 * command buffer, so the EE is one reply ahead of a single-answer model (scn ack30: 272/272 slots). */
static uint32_t g_iop_reply_seq = 0;
static int      g_iop_boot_second_reply;
/* music chunks the IOP started since the last reply -> entries opcode 6 (audio_iop_music_ring_dec on the PS2; the
 * host poll does not dispatch them, the host ring count stays authoritative) */
static int32_t  g_reply_music_prev = -1;
static uint32_t g_reply_music_subs;
int32_t audio_iop_music_ring_count(void);
/* AUDIO.IRX state bytes answered in every reply (data[4..15], memdiff #64; all PS2 dumps of boot/menu/race/sandbox):
 * the IOP keeps the 16-byte state block of the last command buffer it parsed (buf+4, audio_submit_cmd_buffer's copy
 * of $gp+0x1FD0) and echoes bytes 0..11, except the ones the EE reads back: 4 = IOP-owned (0x3B; byte 3 is 0x4B in
 * every dump), 6 = byte 5 * 3/4 (0x38 -> 0x2A, 0x0F -> 0x0B, 0x1B -> 0x14, 0x31 -> 0x24), 9 = byte 8, 11 = byte 10.
 * Boot (f0001): the first buffer carries 0 in 4/6/9/11 and vehicle count byte 2 = 0, the reply 00 01 00 4B 3B 38 2A
 * 40 4B 4B 40 40. Not modeled: byte 7 reads 0x4B instead of the sent 0x40 around screen transitions (never read back). */
static uint8_t g_iop_status[12] = { 0x00, 0x01, 0x00, 0x4B, 0x3B, 0x38, 0x2A, 0x40, 0x4B, 0x4B, 0x40, 0x40 };

static void rr_audio_iop_take_state(const volatile uint8_t *blk) {
    for (int i = 0; i < 12; ++i) {
        if (i == 4 || i == 6 || i == 9 || i == 11) continue;
        g_iop_status[i] = blk[i];
    }
    g_iop_status[6] = (uint8_t)((blk[5] * 3u) >> 2);
    g_iop_status[9] = blk[8];
    g_iop_status[11] = blk[10];
}

/* entry count + opcode-6 entries for the music chunks the host ring consumed since the last count */
static void rr_audio_iop_reply_music(volatile uint8_t *d) {
    int32_t now = audio_iop_music_ring_count();
    int32_t n = (g_reply_music_prev >= 0) ? g_reply_music_prev + (int32_t)g_reply_music_subs - now : 0;
    if (n < 0) n = 0;
    if (n > 10) n = 10;
    g_reply_music_prev = now;
    g_reply_music_subs = 0;
    *(volatile int32_t *)d = n;
    for (int32_t e = 0; e < n; ++e) {
        for (int i = 0; i < 0x40; ++i) d[0x40 + e * 0x40 + i] = 0;
        d[0x40 + e * 0x40] = 6;
    }
}

static void rr_audio_iop_reply(void) {
    uint32_t buf = AUDIO_EE_XFER_BUF;
    uint8_t slot = (uint8_t)(g_iop_reply_seq & 7u);
    g_iop_reply_seq++;
    if (buf != 0) {
        volatile uint8_t *d = (volatile uint8_t *)(uintptr_t)buf;
        rr_audio_iop_reply_music(d);
        for (int i = 0; i < 12; ++i) d[4 + i] = g_iop_status[i];
    }
    if (AUDIO_REPLY_STATE != 0) return; /* audio_iop_sif_handler drops it */
    volatile uint32_t *p = (volatile uint32_t *)AUDIO_REPLY_PKT;
    for (int i = 0; i < 16; ++i) p[i] = 0;
    p[0] = 0x2C0u << 8;                   /* SifCmdHeader: dsize 0x2C0 */
    p[1] = buf;                           /* dest */
    p[4] = 0x924C0u + 0x2C0u * (slot & 1u); /* IOP source buffer */
    p[5] = 0x2C0u;
    AUDIO_REPLY_PKT[0x1D] = 5;            /* kind: cmd reply */
    AUDIO_REPLY_PKT[0x1E] = slot;
    p[8] = buf;                           /* reply data */
    AUDIO_REPLY_STATE = 3;
}

extern void audio_speech_on_iop_done(void);

/* ResNode layout (from ps2-decomp/include/engine/resource/res.h):
 *   +0x00: u32 data   (pointer to payload)
 *   +0x1C: u32 tag
 *   +0x20: u32 param  (bank/slot id)
 *   +0x24: u32 param2 (payload_size)
 */
typedef struct RrResNodeView {
    uint32_t data;
    uint32_t data2;
    uint32_t handler;
    uint32_t next;
    uint32_t prev;
    uint8_t  _unk_14[8];
    uint32_t tag;
    uint32_t param1;
    uint32_t param2;
} RrResNodeView;

#define RR_MAX_AUDIO_BANKS 64
#define RR_MAX_VOICES      32

#define RR_UI_PREVIEW_TAG 0x7FFF0001

typedef struct RrAudioBank {
    uint8_t  kind;     /* 0=Cvkh, 1=Cvkb, 2=Cshd */
    uint32_t param1;   /* bank/slot id */
    uint32_t size;
    uint8_t *data;
} RrAudioBank;

typedef struct RrAudioVoice {
    int      active;
    int      releasing; /* 1 = SPU2 Key-Off exponential release tail */
    int      loop;
    int32_t  tag;       /* 0=one-shot, >0=3D channel id (or RR_UI_PREVIEW_TAG), <0=engine slot -(r+1) */
    uint8_t  vol_ch;    /* 0=fixed 1.0, 1..5=g_ch_vol[vol_ch] */
    int16_t *pcm;       /* decoded mono PCM16 samples */
    uint32_t num_samples;
    uint32_t loop_start;
    double   pos;       /* fractional sample cursor */
    double   step;      /* source_rate / output_rate */
    float    base_rate; /* source sample rate in Hz */
    float    gain_l;
    float    gain_r;
} RrAudioVoice;

static RrAudioBank  g_banks[RR_MAX_AUDIO_BANKS];
static int          g_num_banks = 0;
static RrAudioVoice g_voices[RR_MAX_VOICES];
static int          g_audio_trace = -1;
static int          g_audio_paused = 0;
static int          g_world_paused = 0; /* set by op 0x05/0x19 (pause/stop), cleared by op 0x04 (resume) */
static int          g_engine_preview_mode = 0; /* set by op 0x1F (showroom car_select), cleared by op 0x10/0x05/0x19 */
static float        g_listener_pos[3] = { 0.0f, 0.0f, 0.0f };
static float        g_listener_right[3] = { 1.0f, 0.0f, 0.0f };
static int          g_listener_has_mtx = 0;
static uint32_t     g_racer_bank[8] = { 2, 3, 4, 5, 6, 7, 2, 3 };
static uint32_t     g_racer_active_bank[8] = { 0, 0, 0, 0, 0, 0, 0, 0 };
static int          g_racer_sample[8] = { -1, -1, -1, -1, -1, -1, -1, -1 };
static float        g_racer_rpm_scale[8] = { 1, 1, 1, 1, 1, 1, 1, 1 };
/* Per-channel volumes from func_001AC3F0 (0..127 normalized to 0..1):
 * ch1=SFX (0x4B), ch2=Music (0x38), ch3=Misc (0x40), ch4=Speech (0x4B), ch5=Engine (0x40). */
static float        g_ch_vol[6] = {
    1.0f, 75.0f / 127.0f, 56.0f / 127.0f, 64.0f / 127.0f, 75.0f / 127.0f, 64.0f / 127.0f
};
/* PS2 SPU2 4-point Gaussian interpolation table (256 fractional phases x 4 taps, sigma=0.58). */
static float        g_spu_gauss[256][4];
static int          g_spu_gauss_ready = 0;

static void rr_audio_init_gauss(void) {
    if (g_spu_gauss_ready) return;
    const double inv_2s2 = 1.0 / (2.0 * 0.58 * 0.58);
    for (int i = 0; i < 256; ++i) {
        double f = (double)i / 256.0;
        double d0 = f + 1.0;
        double d1 = f;
        double d2 = 1.0 - f;
        double d3 = 2.0 - f;
        double w0 = exp(-d0 * d0 * inv_2s2);
        double w1 = exp(-d1 * d1 * inv_2s2);
        double w2 = exp(-d2 * d2 * inv_2s2);
        double w3 = exp(-d3 * d3 * inv_2s2);
        double inv_sum = 1.0 / (w0 + w1 + w2 + w3);
        g_spu_gauss[i][0] = (float)(w0 * inv_sum);
        g_spu_gauss[i][1] = (float)(w1 * inv_sum);
        g_spu_gauss[i][2] = (float)(w2 * inv_sum);
        g_spu_gauss[i][3] = (float)(w3 * inv_sum);
    }
    g_spu_gauss_ready = 1;
}

/* Stats for headless verification */
static uint32_t g_stat_cvkh = 0;
static uint32_t g_stat_cvkb = 0;
static uint32_t g_stat_cshd = 0;
static uint32_t g_stat_cmd_bufs = 0;
static uint32_t g_stat_cmds_total = 0;
static uint32_t g_stat_sfx_2d = 0;
static uint32_t g_stat_sfx_3d = 0;
static uint32_t g_stat_voices_started = 0;
static uint32_t g_stat_engine_updates = 0;
static uint32_t g_stat_music_chunks = 0;
static uint32_t g_stat_vagb_chunks = 0;
static uint32_t g_stat_speech_chunks = 0;
static uint32_t g_stat_music_frames = 0;
static uint32_t g_stat_speech_frames = 0;
static uint32_t g_stat_flm_chunks = 0;
static uint32_t g_stat_flm_frames = 0;

/* Streaming stereo PCM ring buffers for VAGM music (kind 3), VAGB/VAGM-A speech (kinds 4/7),
 * and .FLM MGAV movie audio. Per MODULES/AUDIO.IRX @ 0x7e7c & 0x81ec, both VAGM/MGAV streams
 * run at 22,050 Hz stereo with 0x2fc0 bytes/ch (764 blocks * 28 = 21,392 frames/chunk). */
#define RR_MUSIC_RING_CAP   524288u /* ~23.8s @ 22.05 kHz (>24 chunks; holds 10 IOP + 2 SPU2 DMA) */
#define RR_SPEECH_RING_CAP  131072u /* ~5.9s @ 22.05 kHz (>6 chunks) */
#define RR_STREAM_CHUNK_FRM 21392u  /* 764 VAG blocks * 28 samples */

typedef struct RrAudioStreamRing {
    int16_t *buf;       /* interleaved stereo: cap * 2 int16_t */
    uint32_t cap;
    uint32_t read_pos;
    uint32_t write_pos;
    uint32_t count;     /* queued stereo frames */
    double   frac_pos;
    double   src_rate;
    float    gain;
    int      active;
    int32_t  s1[2];
    int32_t  s2[2];
    int16_t  hist[4][2]; /* 4-sample stereo shift register for SPU2 Gaussian interpolation */
    int      hist_primed;
} RrAudioStreamRing;

static RrAudioStreamRing g_music_ring  = { NULL, RR_MUSIC_RING_CAP,  0, 0, 0, 0.0, 22050.0, 0.38f, 0, {0,0}, {0,0}, {{0,0},{0,0},{0,0},{0,0}}, 0 };
static RrAudioStreamRing g_speech_ring = { NULL, RR_SPEECH_RING_CAP, 0, 0, 0, 0.0, 22050.0, 0.58f, 0, {0,0}, {0,0}, {{0,0},{0,0},{0,0},{0,0}}, 0 };
static RrAudioStreamRing g_flm_ring    = { NULL, RR_MUSIC_RING_CAP,  0, 0, 0, 0.0, 22050.0, 0.50f, 0, {0,0}, {0,0}, {{0,0},{0,0},{0,0},{0,0}}, 0 };
static int g_speech_was_playing = 0;

static void rr_stream_ring_reset_hist(RrAudioStreamRing *ring) {
    memset(ring->hist, 0, sizeof(ring->hist));
    ring->hist_primed = 0;
}

static int audio_trace_enabled(void) {
    if (g_audio_trace < 0) {
        const char *e = getenv("RR_AUDIO_TRACE");
        g_audio_trace = (e && e[0] && e[0] != '0') ? 1 : 0;
    }
    return g_audio_trace;
}

/* Standard Sony PS2 SPU2 ADPCM (VAG) predictor coefficients (fixed-point /64). */
static const int32_t kVagF0[5] = { 0,  60,  115,  98,  122 };
static const int32_t kVagF1[5] = { 0,   0,  -52, -55,  -60 };

/* Decode a PS2 SPU2 ADPCM (VAG) stream starting at `vag` (up to `max_bytes`)
 * into a newly allocated PCM16 buffer. Stops at flag bit 0 (loop end / end). */
static int16_t *rr_decode_vag(const uint8_t *vag, uint32_t max_bytes,
                              uint32_t *out_samples, uint32_t *out_loop_start, int *out_loops) {
    uint32_t max_blocks = max_bytes / 16u;
    if (out_loop_start) *out_loop_start = 0;
    if (out_loops) *out_loops = 0;
    if (max_blocks == 0) {
        *out_samples = 0;
        return NULL;
    }
    if (max_blocks > 16384u) {
        max_blocks = 16384u; /* cap ~10s @ 44.1kHz for safety */
    }
    int16_t *pcm = (int16_t *)malloc(max_blocks * 28u * sizeof(int16_t));
    if (!pcm) {
        *out_samples = 0;
        return NULL;
    }
    int32_t s1 = 0, s2 = 0;
    uint32_t n = 0;
    for (uint32_t b = 0; b < max_blocks; ++b) {
        const uint8_t *blk = vag + b * 16u;
        uint8_t shift_filter = blk[0];
        uint8_t flags = blk[1];
        int shift = shift_filter & 0x0F;
        int filter = (shift_filter >> 4) & 0x0F;
        if (filter > 4) filter = 0;
        if (shift > 12) shift = 9;
        if (flags == 7) {
            break; /* end-of-sample silent marker */
        }
        if ((flags & 0x04) && out_loop_start) {
            *out_loop_start = n;
        }
        if ((flags & 0x02) && out_loops) {
            *out_loops = 1;
        }
        int32_t f0 = kVagF0[filter];
        int32_t f1 = kVagF1[filter];
        for (int i = 0; i < 14; ++i) {
            uint8_t byte = blk[2 + i];
            int32_t nibbles[2] = { (int32_t)(byte & 0x0F), (int32_t)(byte >> 4) };
            for (int k = 0; k < 2; ++k) {
                int32_t d = nibbles[k];
                if (d >= 8) d -= 16;
                int32_t sample = (d << 12) >> shift;
                sample += (s1 * f0 + s2 * f1 + 32) >> 6;
                if (sample > 32767) sample = 32767;
                if (sample < -32768) sample = -32768;
                s2 = s1;
                s1 = sample;
                pcm[n++] = (int16_t)sample;
            }
        }
        if (flags & 0x01) {
            break; /* end of sample */
        }
    }
    *out_samples = n;
    return pcm;
}

static void rr_audio_store_bank(uint8_t kind, const RrResNodeView *node) {
    if (!node || !node->data || node->param2 == 0) return;
    const uint8_t *src = (const uint8_t *)(uintptr_t)node->data;
    uint32_t sz = node->param2;

    if (kind == 0) g_stat_cvkh++;
    else if (kind == 1) g_stat_cvkb++;
    else if (kind == 2) g_stat_cshd++;

    if (audio_trace_enabled()) {
        fprintf(stderr, "[audio-bank] kind=%u param1=0x%x size=%u hdr=%02x %02x %02x %02x %02x %02x %02x %02x\n",
                (unsigned)kind, node->param1, sz,
                sz > 0 ? src[0] : 0, sz > 1 ? src[1] : 0, sz > 2 ? src[2] : 0, sz > 3 ? src[3] : 0,
                sz > 4 ? src[4] : 0, sz > 5 ? src[5] : 0, sz > 6 ? src[6] : 0, sz > 7 ? src[7] : 0);
    }

    {
        const char *dump_dir = getenv("RR_AUDIO_DUMP_BANKS");
        if (dump_dir && dump_dir[0]) {
            static const char *kKindName[3] = { "vkh", "vkb", "shd" };
            char path[512];
            /* Cshd param1 is always 1; name it after its bank id (+4) instead. */
            uint32_t id = (kind == 2 && sz >= 6) ? *(const uint16_t *)(src + 4) : node->param1;
            snprintf(path, sizeof(path), "%s/%s_%02x.bin", dump_dir, kKindName[kind], id);
            FILE *f = fopen(path, "wb");
            if (f) {
                fwrite(src, 1, sz, f);
                fclose(f);
            }
        }
    }

    /* AUDIO.IRX keeps one bank per slot, so a reload (every race / menu load re-sends MAIN.VKH,
       the engine banks and the track bank) replaces the old copy. Appending instead filled the
       64-entry table after ~2 loads and silently dropped later track banks. Cshd param1 is always
       1, so Cshd banks are keyed by their bank id (+4). The reloaded bank moves to the end so the
       newest-first searches keep preferring the most recent load. */
    uint32_t key = (kind == 2 && sz >= 6) ? *(const uint16_t *)(src + 4) : node->param1;
    for (int i = 0; i < g_num_banks; ++i) {
        if (g_banks[i].kind == kind && g_banks[i].param1 == key) {
            free(g_banks[i].data);
            memmove(&g_banks[i], &g_banks[i + 1], (size_t)(g_num_banks - i - 1) * sizeof(g_banks[0]));
            g_num_banks--;
            break;
        }
    }
    if (g_num_banks >= RR_MAX_AUDIO_BANKS) return;
    uint8_t *copy = (uint8_t *)malloc(sz);
    if (!copy) return;
    memcpy(copy, src, sz);
    g_banks[g_num_banks].kind = kind;
    g_banks[g_num_banks].param1 = key;
    g_banks[g_num_banks].size = sz;
    g_banks[g_num_banks].data = copy;
    g_num_banks++;
}

static volatile int g_voice_lock = 0;

static void voice_lock(void) {
    while (__sync_lock_test_and_set(&g_voice_lock, 1)) {}
}
static void voice_unlock(void) {
    __sync_lock_release(&g_voice_lock);
}

static void rr_audio_calc_3d_gain(float x, float y, float z, float base_vol,
                                  float *out_l, float *out_r) {
    float dx = x - g_listener_pos[0];
    float dy = y - g_listener_pos[1];
    float dz = z - g_listener_pos[2];
    float dist2 = dx * dx + dy * dy + dz * dz;
    if (dist2 > 250.0f * 250.0f) {
        *out_l = 0.0f;
        *out_r = 0.0f;
        return;
    }
    float dist = sqrtf(dist2);
    float atten = 1.0f / (1.0f + dist2 * 0.0025f);
    float vol = base_vol * atten;
    float pan_proj = g_listener_has_mtx
        ? (dx * g_listener_right[0] + dy * g_listener_right[1] + dz * g_listener_right[2])
        : dx;
    float pan = pan_proj / (dist + 10.0f); /* -1..+1 */
    if (pan < -0.8f) pan = -0.8f;
    if (pan >  0.8f) pan =  0.8f;
    *out_l = vol * (0.707f - 0.5f * pan);
    *out_r = vol * (0.707f + 0.5f * pan);
}

static void rr_audio_stop_tagged(int32_t tag) {
    voice_lock();
    for (int i = 0; i < RR_MAX_VOICES; ++i) {
        if (g_voices[i].active && g_voices[i].tag == tag) {
            if (tag == RR_UI_PREVIEW_TAG || tag < 0 || (tag >= 1 && tag <= 64 /* 0x1C emitters */)) {
                /* SPU2 Key-Off triggers hardware ADSR release rather than instant mute */
                g_voices[i].releasing = 1;
                g_voices[i].tag = 0;
            } else {
                g_voices[i].active = 0;
                g_voices[i].releasing = 0;
            }
        }
    }
    voice_unlock();
}

static void rr_audio_stop_range(int stop_3d, int stop_engines) {
    voice_lock();
    for (int i = 0; i < RR_MAX_VOICES; ++i) {
        if (!g_voices[i].active) continue;
        if (stop_3d && g_voices[i].tag > 0) g_voices[i].active = 0;
        if (stop_engines && g_voices[i].tag < 0) {
            g_voices[i].releasing = 1;
            g_voices[i].tag = 0;
        }
    }
    voice_unlock();
}

static void rr_audio_stop_all_voices(void) {
    voice_lock();
    for (int i = 0; i < RR_MAX_VOICES; ++i) {
        g_voices[i].active = 0;
    }
    voice_unlock();
}

void audio_iop_music_ring_reset(void);
void audio_iop_speech_ring_reset(void);

static void rr_audio_start_voice_ch(int16_t *pcm, uint32_t num_samples, uint32_t loop_start,
                                    int loop, int32_t tag, uint8_t vol_ch, float base_rate,
                                    float pitch, float gain_l, float gain_r) {
    if (!pcm || num_samples == 0) {
        free(pcm);
        return;
    }
    if (pitch < 0.05f) pitch = 0.05f;
    if (pitch > 4.0f)  pitch = 4.0f;
    voice_lock();
    int slot = -1;
    if (tag != 0) {
        for (int i = 0; i < RR_MAX_VOICES; ++i) {
            if (g_voices[i].active && g_voices[i].tag == tag) {
                slot = i;
                break;
            }
        }
    }
    if (slot < 0) {
        for (int i = 0; i < RR_MAX_VOICES; ++i) {
            if (!g_voices[i].active) {
                slot = i;
                break;
            }
        }
    }
    if (slot < 0) {
        /* Prefer stealing a one-shot voice over a persistent engine/3D voice */
        for (int i = 0; i < RR_MAX_VOICES; ++i) {
            if (g_voices[i].tag == 0) {
                slot = i;
                break;
            }
        }
        if (slot < 0) slot = 0;
    }
    if (g_voices[slot].pcm) {
        free(g_voices[slot].pcm);
    }
    g_voices[slot].pcm = pcm;
    g_voices[slot].num_samples = num_samples;
    g_voices[slot].loop_start = (loop_start < num_samples) ? loop_start : 0;
    g_voices[slot].loop = loop;
    g_voices[slot].tag = tag;
    g_voices[slot].vol_ch = (vol_ch <= 5u) ? vol_ch : 1u;
    g_voices[slot].pos = 0.0;
    g_voices[slot].base_rate = base_rate;
    g_voices[slot].step = ((double)base_rate * (double)pitch) / 48000.0;
    g_voices[slot].gain_l = gain_l;
    g_voices[slot].gain_r = gain_r;
    g_voices[slot].releasing = 0;
    g_voices[slot].active = 1;
    g_stat_voices_started++;
    voice_unlock();
}

static void rr_audio_start_voice_ex(int16_t *pcm, uint32_t num_samples, uint32_t loop_start,
                                    int loop, int32_t tag, float base_rate, float pitch,
                                    float gain_l, float gain_r) {
    uint8_t vol_ch = (tag < 0) ? 5u : 1u;
    rr_audio_start_voice_ch(pcm, num_samples, loop_start, loop, tag, vol_ch,
                            base_rate, pitch, gain_l, gain_r);
}

static void rr_audio_update_tagged(int32_t tag, float pitch, float gain_l, float gain_r) {
    if (pitch < 0.05f) pitch = 0.05f;
    if (pitch > 4.0f)  pitch = 4.0f;
    voice_lock();
    for (int i = 0; i < RR_MAX_VOICES; ++i) {
        if (g_voices[i].active && g_voices[i].tag == tag) {
            g_voices[i].step = ((double)g_voices[i].base_rate * (double)pitch) / 48000.0;
            g_voices[i].gain_l = gain_l;
            g_voices[i].gain_r = gain_r;
            break;
        }
    }
    voice_unlock();
}

static int rr_audio_has_tagged(int32_t tag) {
    int found = 0;
    voice_lock();
    for (int i = 0; i < RR_MAX_VOICES; ++i) {
        if (g_voices[i].active && g_voices[i].tag == tag) {
            found = 1;
            break;
        }
    }
    voice_unlock();
    return found;
}

static const RrAudioBank *rr_audio_find_bank(uint8_t kind, uint32_t param1) {
    for (int i = g_num_banks - 1; i >= 0; --i) {
        if (g_banks[i].kind == kind && g_banks[i].param1 == param1) {
            return &g_banks[i];
        }
    }
    return NULL;
}

/* One AUDIO.IRX sound-table entry (60 B at IOP 0x14a90 + idx*0x3c), rebuilt from the Cshd
 * entries (36 B) that name the sfx id. Per AUDIO.IRX 0x6bdc/0x7b8c/0x9d80, every Cshd entry
 * whose id list (u16 x4 at +8) contains the sfx id adds one sample variant (max 8), and the
 * first one supplies the 3D parameters: +0x10 min distance and +0x14 max distance (20.12),
 * +0x18 linear rolloff (16.16 per 20.12 unit), +0x1c flags, +0x20 random pitch range (16.16). */
#define RR_SFX_MAX_VARIANTS 8
#define RR_SFX_MAX_ID       0x180

typedef struct RrSfxInfo {
    const uint8_t *variants[RR_SFX_MAX_VARIANTS];
    int            num_variants;
    uint16_t       bank_id;
    int32_t        min_dist;  /* 20.12 */
    int32_t        max_dist;  /* 20.12 */
    int32_t        rolloff;   /* 16.16 */
    uint32_t       flags;
    int32_t        pitch_rand; /* 16.16 */
} RrSfxInfo;

/* Per-sfx round-robin variant cursor (sound table +0x21). */
static uint8_t  g_sfx_variant_cursor[RR_SFX_MAX_ID];
static uint32_t g_audio_rand_state = 0x1234567u;

static uint32_t rr_audio_rand(void) {
    g_audio_rand_state = g_audio_rand_state * 1664525u + 1013904223u;
    return g_audio_rand_state;
}

static int rr_cshd_entry_has_id(const uint8_t *ent, uint16_t sfx_id) {
    for (int k = 0; k < 4; ++k) {
        uint16_t id = *(const uint16_t *)(ent + 8 + k * 2);
        if (id != 0 && id == sfx_id) return 1;
    }
    return 0;
}

static int rr_audio_find_sfx(uint16_t sfx_id, RrSfxInfo *info) {
    memset(info, 0, sizeof(*info));
    for (int b = g_num_banks - 1; b >= 0; --b) {
        if (g_banks[b].kind != 2 || g_banks[b].size < 12) continue;
        const uint8_t *cshd = g_banks[b].data;
        uint16_t num_entries = *(const uint16_t *)(cshd + 6);
        uint32_t entries_off = *(const uint32_t *)(cshd + 8);
        for (uint16_t e = 0; e < num_entries; ++e) {
            uint32_t off = entries_off + (uint32_t)e * 36u;
            if (off + 36u > g_banks[b].size) break;
            const uint8_t *ent = cshd + off;
            if (!rr_cshd_entry_has_id(ent, sfx_id)) continue;
            if (info->num_variants == 0) {
                info->bank_id    = *(const uint16_t *)(cshd + 4);
                info->min_dist   = *(const int32_t *)(ent + 0x10);
                info->max_dist   = *(const int32_t *)(ent + 0x14);
                info->rolloff    = *(const int32_t *)(ent + 0x18);
                info->flags      = *(const uint32_t *)(ent + 0x1c);
                info->pitch_rand = *(const int32_t *)(ent + 0x20);
            }
            if (info->num_variants < RR_SFX_MAX_VARIANTS) {
                info->variants[info->num_variants++] = ent;
            }
        }
        if (info->num_variants > 0) return 1;
    }
    return 0;
}

/* AUDIO.IRX 0xa018 with variant=-1: a single variant always plays #0, otherwise the cursor
 * advances first (so the first key-on plays variant #1) and wraps. */
static const uint8_t *rr_audio_next_variant(uint16_t sfx_id, const RrSfxInfo *info) {
    if (info->num_variants <= 1 || sfx_id >= RR_SFX_MAX_ID) {
        if (sfx_id < RR_SFX_MAX_ID) g_sfx_variant_cursor[sfx_id] = 0;
        return info->variants[0];
    }
    uint8_t idx = (uint8_t)(g_sfx_variant_cursor[sfx_id] + 1u);
    if (idx >= info->num_variants) idx = 0;
    g_sfx_variant_cursor[sfx_id] = idx;
    return info->variants[idx];
}

static int rr_audio_play_sfx_variant(uint16_t sfx_id, const RrSfxInfo *info, int32_t tag, int force_loop,
                                     uint8_t vol_ch, float pitch, float gain_l, float gain_r) {
    const uint8_t *ent = rr_audio_next_variant(sfx_id, info);
    uint16_t sample_idx = *(const uint16_t *)(ent + 2);
    const RrAudioBank *cvkh = rr_audio_find_bank(0, info->bank_id);
    const RrAudioBank *cvkb = rr_audio_find_bank(1, info->bank_id);
    if (!cvkh || !cvkb || cvkh->size < 0x10u + ((uint32_t)sample_idx + 1u) * 4u) return 0;

    uint32_t desc_off = *(const uint32_t *)(cvkh->data + 0x10u + (uint32_t)sample_idx * 4u);
    if (desc_off == 0 || desc_off + 24u > cvkh->size) return 0;
    const uint8_t *desc = cvkh->data + desc_off;
    uint32_t vag_off = *(const uint32_t *)(desc + 20);
    if (vag_off >= cvkb->size) return 0;
    uint32_t num_samples = 0, loop_start = 0;
    int vag_loops = 0;
    int16_t *pcm = rr_decode_vag(cvkb->data + vag_off, cvkb->size - vag_off,
                                 &num_samples, &loop_start, &vag_loops);
    uint16_t spu_pitch = *(const uint16_t *)(desc + 0x12);
    float src_rate = (spu_pitch > 0) ? ((float)spu_pitch * (48000.0f / 4096.0f)) : 22050.0f;
    if (audio_trace_enabled()) {
        fprintf(stderr, "[audio-play] sfx=%u bank=0x%x var=%u/%d idx=%u pitch=0x%04x(%.0fHz) vag_off=0x%x samples=%u loop=%d tag=%d\n",
                (unsigned)sfx_id, (unsigned)info->bank_id,
                (sfx_id < RR_SFX_MAX_ID) ? (unsigned)g_sfx_variant_cursor[sfx_id] : 0u, info->num_variants,
                (unsigned)sample_idx, (unsigned)spu_pitch, src_rate,
                vag_off, num_samples, force_loop ? 1 : vag_loops, (int)tag);
    }
    if (!pcm || num_samples == 0) {
        free(pcm);
        return 0;
    }
    rr_audio_start_voice_ch(pcm, num_samples, loop_start,
                            force_loop ? 1 : vag_loops, tag, vol_ch,
                            src_rate, pitch, gain_l, gain_r);
    return 1;
}

static void rr_audio_play_sfx_ch(uint16_t sfx_id, int32_t tag, int force_loop, uint8_t vol_ch,
                                 float pitch, float gain_l, float gain_r) {
    RrSfxInfo info;
    if (!rr_audio_find_sfx(sfx_id, &info)) return;
    rr_audio_play_sfx_variant(sfx_id, &info, tag, force_loop, vol_ch, pitch, gain_l, gain_r);
}

/* --- 3D ambient emitters (cmd 0x1C), per AUDIO.IRX 0x6380 (dispatch), 0x66c8 (start),
 * 0x67ec (update), 0x6878 (stop) and 0x6400 (per-tick key-on/volume update). ---
 * The IOP owns the voice: while the emitter is in range, every tick either updates the live
 * voice's L/R volume or, once the previous voice has ended (key-on callback 0x66ac clears the
 * handle), keys on the NEXT variant. Nothing is force-looped: one-shot clips (e.g. sfx 229/233
 * with 3-4 variants) chain through their variants, and VAGs with repeat flags (sfx 288) loop by
 * themselves. Out of range (beyond the Cshd max distance) the voice is released. */
#define RR_MAX_EMITTERS 64
#define RR_EMITTER_TAG(ch) ((int32_t)(ch) + 1) /* 1..64; op 0x1A uses 0x10000+id */

typedef struct RrEmitter {
    int      active;
    uint16_t sfx_id;
    float    pos[3];
    float    vol;
    float    pitch;
} RrEmitter;

static RrEmitter g_emitters[RR_MAX_EMITTERS];
static float     g_listener_col0[3] = { 1.0f, 0.0f, 0.0f }; /* listener matrix column 0 (IRX 0x56b4 x') */

/* AUDIO.IRX 0x5d14 (distance volume) + 0x5ed4 (pan) + 0x6050 (L/R) for a single listener.
 * Returns 0 when out of range. Gains are in mixer units (SPU volume / 0x7FFF, the same scale as
 * the 0x1FFF -> 0.25 UI click); the SFX channel volume (g_ch_vol[1], IRX `master<<7`) is applied
 * by the mixer. */
static int rr_audio_irx_3d_gain(const RrSfxInfo *info, const float pos[3], float vol,
                                float *out_l, float *out_r) {
    float rel[3] = { pos[0] - g_listener_pos[0], pos[1] - g_listener_pos[1], pos[2] - g_listener_pos[2] };
    float d = sqrtf(rel[0] * rel[0] + rel[1] * rel[1] + rel[2] * rel[2]);
    float min_d = (float)info->min_dist * (1.0f / 4096.0f);
    float max_d = (float)info->max_dist * (1.0f / 4096.0f);
    float v;
    if (d > max_d) {
        v = 0.0f;
    } else if (d <= min_d) {
        v = 1.0f;
    } else {
        /* 0x10000 - ((d - min) [20.12] * rolloff [16.16] >> 16) */
        v = 1.0f - (d - min_d) * (float)info->rolloff * (1.0f / 1048576.0f);
    }
    if (vol != 1.0f) v *= vol;
    if (v <= 0.0f) {
        *out_l = *out_r = 0.0f;
        return 0;
    }
    float pan = 0.0f;
    if (g_listener_has_mtx && d >= (2.0f / 4096.0f)) {
        float x = rel[0] * g_listener_col0[0] + rel[1] * g_listener_col0[1] + rel[2] * g_listener_col0[2];
        pan = -x / d;
        if (pan < -1.0f) pan = -1.0f;
        if (pan >  1.0f) pan =  1.0f;
    }
    const float base = v * (16256.0f / 32767.0f); /* (127 << 7) / 0x7FFF; master folded into g_ch_vol[1] */
    *out_l = base * (1.0f - pan) * 0.5f;
    *out_r = base * (1.0f + pan) * 0.5f;
    return 1;
}

static void rr_emitter_stop(int ch) {
    if (ch < 0 || ch >= RR_MAX_EMITTERS) return;
    g_emitters[ch].active = 0;
    rr_audio_stop_tagged(RR_EMITTER_TAG(ch));
}

static void rr_emitters_stop_all(void) {
    for (int ch = 0; ch < RR_MAX_EMITTERS; ++ch) {
        if (g_emitters[ch].active) rr_emitter_stop(ch);
    }
}

static void rr_emitter_cmd(const uint8_t *pkt) {
    int8_t subop = (int8_t)pkt[1];
    if (subop == 2) {
        rr_emitter_stop((int)(int8_t)pkt[4]);
        return;
    }
    int ch = (int)pkt[4];
    if (ch >= RR_MAX_EMITTERS) return;
    RrEmitter *em = &g_emitters[ch];
    float pos[3] = {
        (float)(*(const int32_t *)(pkt + 0x08)) * (1.0f / 4096.0f),
        (float)(*(const int32_t *)(pkt + 0x0C)) * (1.0f / 4096.0f),
        (float)(*(const int32_t *)(pkt + 0x10)) * (1.0f / 4096.0f),
    };
    float vol = (float)(*(const int32_t *)(pkt + 0x14)) * (1.0f / 65536.0f);
    float pitch = (float)(*(const int32_t *)(pkt + 0x18)) * (1.0f / 65536.0f);
    if (subop == 0) {
        uint16_t sfx_id = *(const uint16_t *)(pkt + 2);
        if (em->active) rr_audio_stop_tagged(RR_EMITTER_TAG(ch));
        em->sfx_id = sfx_id;
        memcpy(em->pos, pos, sizeof(pos));
        em->vol = vol;
        em->pitch = pitch;
        /* 0x66c8: random detune in [-range, +range) from the sound table (+0x38). */
        RrSfxInfo info;
        if (rr_audio_find_sfx(sfx_id, &info) && info.pitch_rand > 0) {
            uint32_t span = (uint32_t)info.pitch_rand * 2u;
            int32_t det = (int32_t)(((uint64_t)span * rr_audio_rand()) >> 32) - info.pitch_rand;
            em->pitch += (float)det * (1.0f / 65536.0f);
        }
        em->active = 1;
        if (audio_trace_enabled()) {
            fprintf(stderr, "[audio-emit] start ch=%d id=0x%x vol=%.3f pitch=%.3f\n", ch, sfx_id, vol, em->pitch);
        }
    } else if (subop == 1) {
        /* 0x67ec: position always; volume/pitch only while a voice is keyed on. */
        memcpy(em->pos, pos, sizeof(pos));
        if (em->active && rr_audio_has_tagged(RR_EMITTER_TAG(ch))) {
            em->vol = vol;
            em->pitch = pitch;
        }
    }
}

static void rr_emitters_tick(void) {
    for (int ch = 0; ch < RR_MAX_EMITTERS; ++ch) {
        RrEmitter *em = &g_emitters[ch];
        if (!em->active) continue;
        int32_t tag = RR_EMITTER_TAG(ch);
        RrSfxInfo info;
        if (!rr_audio_find_sfx(em->sfx_id, &info)) {
            rr_audio_stop_tagged(tag);
            continue;
        }
        float gl = 0.0f, gr = 0.0f;
        int audible = rr_audio_irx_3d_gain(&info, em->pos, em->vol, &gl, &gr);
        int has_voice = rr_audio_has_tagged(tag);
        if (!audible) {
            if (has_voice) rr_audio_stop_tagged(tag);
        } else if (has_voice) {
            rr_audio_update_tagged(tag, em->pitch, gl, gr);
        } else {
            rr_audio_play_sfx_variant(em->sfx_id, &info, tag, 0, 1u, em->pitch, gl, gr);
        }
    }
}

static void rr_audio_play_boot_click(void) {
    /* Built-in boot/memcard dialog UI click from MODULES/AUDIO.IRX:
     * 0x001dc..0x001fc transfers 0x2C0 bytes of VAG ADPCM from .data VA 0x0F0D0
     * (file offset 0x0F160) to SPU2 RAM 0x15010; Batch 1 at 0x0F390 configures
     * VOLL/VOLR=0x1FFF (0.25f), PITCH=0x0400 (12,000 Hz), and op 0x20 (0x00290)
     * keys on the next core-0 voice. */
    static uint8_t g_boot_click_vag[0x2C0];
    static int g_boot_click_loaded = 0; /* 0=unloaded, 1=ok, -1=missing */

    if (g_boot_click_loaded == 0) {
        const char *dir = getenv("RR_DISC_DIR");
        if (!dir || !dir[0]) dir = "ps2gamefiles/extracted";
        char path[512];
        snprintf(path, sizeof(path), "%s/MODULES/AUDIO.IRX", dir);
        FILE *f = fopen(path, "rb");
        if (f) {
            if (fseek(f, 0x0F160L, SEEK_SET) == 0 &&
                fread(g_boot_click_vag, 1, sizeof(g_boot_click_vag), f) == sizeof(g_boot_click_vag)) {
                g_boot_click_loaded = 1;
            } else {
                g_boot_click_loaded = -1;
            }
            fclose(f);
        } else {
            g_boot_click_loaded = -1;
        }
    }
    if (g_boot_click_loaded != 1) return;

    uint32_t num_samples = 0, loop_start = 0;
    int vag_loops = 0;
    int16_t *pcm = rr_decode_vag(g_boot_click_vag, sizeof(g_boot_click_vag),
                                 &num_samples, &loop_start, &vag_loops);
    if (!pcm || num_samples == 0) {
        free(pcm);
        return;
    }
    if (audio_trace_enabled()) {
        fprintf(stderr, "[audio-play] op=0x20 boot_click pitch=0x0400(12000Hz) samples=%u\n",
                num_samples);
    }
    rr_audio_start_voice_ch(pcm, num_samples, loop_start, 0, 0, 0u,
                            12000.0f, 1.0f, 0.25f, 0.25f);
}

static void rr_audio_play_sfx_ex(uint16_t sfx_id, int32_t tag, int force_loop,
                                 float pitch, float gain_l, float gain_r) {
    uint8_t vol_ch = (tag < 0) ? 5u : 1u;
    rr_audio_play_sfx_ch(sfx_id, tag, force_loop, vol_ch, pitch, gain_l, gain_r);
}

static void rr_audio_start_engine_bank(int racer_idx, int sample_idx, float pitch, float gain_l, float gain_r) {
    uint32_t bank_id = (racer_idx >= 0 && racer_idx < 8) ? g_racer_bank[racer_idx] : (2u + (uint32_t)(racer_idx % 6));
    const RrAudioBank *cvkh = rr_audio_find_bank(0, bank_id);
    const RrAudioBank *cvkb = rr_audio_find_bank(1, bank_id);
    if (!cvkh || !cvkb || cvkh->size < 0x14u) return;
    uint8_t num_samp = cvkh->data[4];
    if (sample_idx < 0 || (uint8_t)sample_idx >= num_samp) sample_idx = 0;
    if (0x10u + ((uint32_t)sample_idx + 1u) * 4u > cvkh->size) return;
    uint32_t desc_off = *(const uint32_t *)(cvkh->data + 0x10u + (uint32_t)sample_idx * 4u);
    if (desc_off == 0 || desc_off + 24u > cvkh->size) return;
    const uint8_t *desc = cvkh->data + desc_off;
    uint16_t spu_pitch = *(const uint16_t *)(desc + 0x12u);
    float base_rate = (spu_pitch > 0) ? ((float)spu_pitch * (48000.0f / 4096.0f)) : 24000.0f;
    uint32_t vag_off = *(const uint32_t *)(desc + 20u);
    if (vag_off >= cvkb->size) return;
    uint32_t num_samples = 0, loop_start = 0;
    int vag_loops = 0;
    int16_t *pcm = rr_decode_vag(cvkb->data + vag_off, cvkb->size - vag_off,
                                 &num_samples, &loop_start, &vag_loops);
    if (audio_trace_enabled()) {
        fprintf(stderr, "[audio-engine] racer=%d bank=0x%x samp=%d pitch=0x%04x(%.0fHz) vag_off=0x%x samples=%u loop_start=%u\n",
                racer_idx, bank_id, sample_idx, (unsigned)spu_pitch, base_rate, vag_off, num_samples, loop_start);
    }
    if (racer_idx >= 0 && racer_idx < 8) {
        g_racer_active_bank[racer_idx] = bank_id;
        g_racer_sample[racer_idx] = sample_idx;
    }
    rr_audio_start_voice_ex(pcm, num_samples, loop_start, 1, -(racer_idx + 1),
                            base_rate, pitch, gain_l, gain_r);
}

static void rr_audio_parse_cmd_buffer(const uint8_t *buf, uint32_t size) {
    if (!buf || size < 0x40u) return;
    g_stat_cmd_bufs++;
    int32_t count = *(const int32_t *)(buf + 0x00);
    if (count < 0) count = 0;
    if (count > 40) count = 40;
    g_stat_cmds_total += (uint32_t)count;

    /* Update listener position & orientation from buf+0xC40 (written by audio_update_listeners) */
    if (size >= 0xC80u && buf[0xC40u + 0x3Du] != 0) {
        const uint8_t *ls = buf + 0xC40u;
        g_listener_pos[0] = (float)(*(const int32_t *)(ls + 0x00)) * (1.0f / 4096.0f);
        g_listener_pos[1] = (float)(*(const int32_t *)(ls + 0x04)) * (1.0f / 4096.0f);
        g_listener_pos[2] = (float)(*(const int32_t *)(ls + 0x08)) * (1.0f / 4096.0f);
        g_listener_right[0] = (float)(*(const int32_t *)(ls + 0x18)) * (1.0f / 65536.0f);
        g_listener_right[1] = (float)(*(const int32_t *)(ls + 0x1C)) * (1.0f / 65536.0f);
        g_listener_right[2] = (float)(*(const int32_t *)(ls + 0x20)) * (1.0f / 65536.0f);
        /* AUDIO.IRX 0x5c28 copies the 3x3 at +0x18 row-major; 0x56b4 takes x' = rel . column 0. */
        g_listener_col0[0] = (float)(*(const int32_t *)(ls + 0x18)) * (1.0f / 65536.0f);
        g_listener_col0[1] = (float)(*(const int32_t *)(ls + 0x24)) * (1.0f / 65536.0f);
        g_listener_col0[2] = (float)(*(const int32_t *)(ls + 0x30)) * (1.0f / 65536.0f);
        g_listener_has_mtx = 1;
    }

    for (int32_t i = 0; i < count; ++i) {
        const uint8_t *pkt = buf + 0x40u + (uint32_t)i * 0x40u;
        uint8_t op = pkt[0];
        if (audio_trace_enabled() && (op == 0x03 || op == 0x1A)) {
            fprintf(stderr, "[audio-cmd] op=%02x id=0x%x paused=%d\n", op, *(const uint16_t *)(pkt + 2), g_world_paused);
        }
        if (op == 0x20) {
            /* Per AUDIO.IRX 0x08770 -> 0x00290: key-on built-in boot/memcard dialog click. */
            g_stat_sfx_2d++;
            rr_audio_play_boot_click();
        } else if (op == 0x21) {
            /* Per AUDIO.IRX 0x08610 / 0x08a60 / 0x08ca4:
             * pkt[1]==0: audio_stop_ui_sfx() stops the persistent UI preview voice.
             * pkt[1]!=0: (int8_t)pkt[4] < 0 -> one-shot UI click at fixed 0x1FFF vol;
             *            (int8_t)pkt[4] 1..5 -> looping slider preview scaled by g_ch_vol[ch]. */
            if (pkt[1] == 0) {
                rr_audio_stop_tagged(RR_UI_PREVIEW_TAG);
            } else {
                uint16_t sfx_id = *(const uint16_t *)(pkt + 2);
                int8_t ch = (int8_t)pkt[4];
                g_stat_sfx_2d++;
                if (ch < 0) {
                    rr_audio_play_sfx_ch(sfx_id, 0, 0, 0u, 1.0f, 0.25f, 0.25f);
                } else if (ch >= 1 && ch <= 5) {
                    rr_audio_stop_tagged(RR_UI_PREVIEW_TAG);
                    rr_audio_play_sfx_ch(sfx_id, RR_UI_PREVIEW_TAG, 1, (uint8_t)ch, 1.0f, 0.50f, 0.50f);
                }
            }
        } else if (op == 0x13) {
            uint16_t sfx_id = *(const uint16_t *)(pkt + 2);
            g_stat_sfx_2d++;
            if (audio_trace_enabled()) fprintf(stderr, "[audio-sfx] op=13 id=0x%x\n", sfx_id);
            rr_audio_play_sfx_ex(sfx_id, 0, 0, 1.0f, 0.35f, 0.35f);
        } else if (op == 0x03) {
            if (g_world_paused) continue;
            /* audio_cmd_play_3d_sfx: 20.12 pos, 16.16 vol, 16.16 pitch */
            uint16_t sfx_id = *(const uint16_t *)(pkt + 2);
            float x = (float)(*(const int32_t *)(pkt + 0x08)) * (1.0f / 4096.0f);
            float y = (float)(*(const int32_t *)(pkt + 0x0C)) * (1.0f / 4096.0f);
            float z = (float)(*(const int32_t *)(pkt + 0x10)) * (1.0f / 4096.0f);
            float vol = (float)(*(const int32_t *)(pkt + 0x14)) * (1.0f / 65536.0f);
            float pitch = (float)(*(const int32_t *)(pkt + 0x18)) * (1.0f / 65536.0f);
            if (vol <= 0.0f) vol = 0.5f;
            if (vol > 1.0f)  vol = 1.0f;
            if (pitch <= 0.0f) pitch = 1.0f;
            float gl = 0.0f, gr = 0.0f;
            rr_audio_calc_3d_gain(x, y, z, vol * 0.45f, &gl, &gr);
            if (audio_trace_enabled()) {
                fprintf(stderr, "[audio-sfx] op=03 id=0x%x vol=%.3f pitch=%.3f gain=%.3f/%.3f\n", sfx_id, vol, pitch,
                        gl, gr);
            }
            g_stat_sfx_3d++;
            if (gl > 0.002f || gr > 0.002f) {
                rr_audio_play_sfx_ex(sfx_id, 0, 0, pitch, gl, gr);
            }
        } else if (op == 0x1A) {
            if (g_world_paused) continue;
            /* audio_cmd_update_3d_pos: 3D impact/skid SFX (deduped by sfx_id tag so per-frame calls don't stack) */
            uint16_t sfx_id = *(const uint16_t *)(pkt + 2);
            float x = (float)(*(const int32_t *)(pkt + 0x04)) * (1.0f / 4096.0f);
            float y = (float)(*(const int32_t *)(pkt + 0x08)) * (1.0f / 4096.0f);
            float z = (float)(*(const int32_t *)(pkt + 0x0C)) * (1.0f / 4096.0f);
            float scale = (float)(*(const int32_t *)(pkt + 0x10)) * (1.0f / 16.0f);
            if (scale <= 0.0f) scale = 0.5f;
            if (scale > 1.0f)  scale = 1.0f;
            float gl = 0.0f, gr = 0.0f;
            rr_audio_calc_3d_gain(x, y, z, scale * 0.20f, &gl, &gr);
            int32_t tag = 0x10000 + (int32_t)sfx_id;
            if (audio_trace_enabled()) {
                fprintf(stderr, "[audio-sfx] op=1A id=0x%x scale=%.3f raw=%d gain=%.3f/%.3f %s\n", sfx_id, scale,
                        *(const int32_t *)(pkt + 0x10), gl, gr, rr_audio_has_tagged(tag) ? "update" : "start");
            }
            if (rr_audio_has_tagged(tag)) {
                rr_audio_update_tagged(tag, 1.0f, gl, gr);
            } else if (gl > 0.002f || gr > 0.002f) {
                g_stat_sfx_3d++;
                rr_audio_play_sfx_ex(sfx_id, tag, 0, 1.0f, gl, gr);
            }
        } else if (op == 0x10) {
            /* audio_race_init: per-car engine bank index (1..6 -> Cvkh param1 2..7,
             * because AUDIO.IRX cvkh_table[0]=MAIN.VKH param1=1, [1..6]=engines param1=2..7) */
            g_engine_preview_mode = 0;
            int n = (int)pkt[3];
            if (n > 8) n = 8;
            for (int r = 0; r < n; ++r) {
                uint8_t b = pkt[6 + r * 4];
                if (b >= 1 && b <= 6) g_racer_bank[r] = (uint32_t)b + 1u;
                else g_racer_bank[r] = 2u + (uint32_t)(b % 6u);
            }
        } else if (op == 0x1B) {
            /* audio_cmd_set_listener_pos */
            g_listener_pos[0] = (float)(*(const int32_t *)(pkt + 0x04)) * (1.0f / 4096.0f);
            g_listener_pos[1] = (float)(*(const int32_t *)(pkt + 0x08)) * (1.0f / 4096.0f);
            g_listener_pos[2] = (float)(*(const int32_t *)(pkt + 0x0C)) * (1.0f / 4096.0f);
        } else if (op == 0x1C) {
            /* audio_cmd_3d_channel: subop 0=start, 1=update, 2=stop. Emitter state is kept even
               while paused (AUDIO.IRX only skips the 0x6400 tick); see rr_emitter_cmd. */
            rr_emitter_cmd(pkt);
        } else if (op == 0x01) {
            g_music_ring.active = 1;
        } else if (op == 0x02) {
            voice_lock();
            g_speech_ring.read_pos = 0;
            g_speech_ring.write_pos = 0;
            g_speech_ring.count = 0;
            g_speech_ring.frac_pos = 0.0;
            g_speech_ring.active = 0;
            g_speech_ring.s1[0] = g_speech_ring.s2[0] = 0;
            g_speech_ring.s1[1] = g_speech_ring.s2[1] = 0;
            rr_stream_ring_reset_hist(&g_speech_ring);
            voice_unlock();
        } else if (op == 0x18) {
            g_speech_ring.active = 1;
            g_speech_was_playing = 1;
        } else if (op == 0x09) {
            /* audio_stop_music_stream */
            audio_iop_music_ring_reset();
            g_music_ring.active = 0;
        } else if (op == 0x0E) {
            /* audio_stop_speech_stream */
            audio_iop_speech_ring_reset();
            g_speech_ring.active = 0;
            g_speech_was_playing = 0;
        } else if (op == 0x11) {
            /* AUDIO.IRX 0x93e8 -> 0x65e4: drops every 3D emitter */
            rr_emitters_stop_all();
            rr_audio_stop_range(1, 0);
        } else if (op == 0x0F) {
            rr_audio_stop_range(0, 1);
        } else if (op == 0x04) {
            /* audio_set_pause(1): resume world audio */
            g_audio_paused = 0;
            g_world_paused = 0;
        } else if (op == 0x1F) {
            /* audio_set_engine_preview_car: showroom engine preview mode */
            g_engine_preview_mode = 1;
        } else if (op == 0x05 || op == 0x19) {
            /* audio_set_pause(0) / audio_reset_all (race pause): stop all active voices & streams
               and suspend world/engine audio until op 0x04, while keeping UI SFX (op 0x21) active. */
            g_world_paused = 1;
            g_engine_preview_mode = 0;
            /* AUDIO.IRX: op 0x05 (0x9edc(0)) removes all emitters via 0x6604(1); op 0x19
               (0x9f64) only mutes them via 0x6604(0), so they key on again after op 0x04. */
            if (op == 0x05) rr_emitters_stop_all();
            rr_audio_stop_all_voices();
            audio_iop_music_ring_reset();
            g_music_ring.active = 0;
            audio_iop_speech_ring_reset();
            g_speech_ring.active = 0;
            g_speech_was_playing = 0;
        }
    }

    if (!g_world_paused) {
        rr_emitters_tick();
    }

    /* Per-frame car engine telemetry at buf+0xA40 (8 slots x 0x40 bytes) */
    if (!g_world_paused && size >= 0xC40u && buf[0x14] != 0) {
        for (int r = 0; r < 8; ++r) {
            const uint8_t *slot = buf + 0xA40u + (uint32_t)r * 0x40u;
            int32_t tag = -(r + 1);
            if (slot[0] == 0) {
                rr_audio_stop_tagged(tag);
                continue;
            }
            /* Per AUDIO.IRX 0x0a2c4: slot[0x3c] overrides 1-based engine bank index (1..6 -> param1 2..7) */
            if (slot[0x3c] >= 1 && slot[0x3c] <= 6) {
                g_racer_bank[r] = (uint32_t)slot[0x3c] + 1u;
            }
            /* Per AUDIO.IRX 0x0c2c0: slot[0x22] initializes per-car RPM scale into [0x1000..0x74aa] */
            if (slot[0x22] != 0) {
                int32_t car_max = *(const int32_t *)(slot + 0x30);
                int32_t car_min = *(const int32_t *)(slot + 0x34);
                g_racer_rpm_scale[r] = (car_max > car_min)
                    ? ((float)(0x74AA - 0x1000) / (float)(car_max - car_min))
                    : 1.0f;
            }
            float x = (float)(*(const int32_t *)(slot + 0x04)) * (1.0f / 4096.0f);
            float y = (float)(*(const int32_t *)(slot + 0x08)) * (1.0f / 4096.0f);
            float z = (float)(*(const int32_t *)(slot + 0x0C)) * (1.0f / 4096.0f);
            /* Per AUDIO.IRX 0x0a6e4 + 0x0a9d0: map rpm_fp -> [0x1000..0x74aa], divide by ref 0x5b00 */
            int32_t rpm_fp = *(const int32_t *)(slot + 0x14);
            float clamped_fp = (rpm_fp > 0x1000)
                ? (4096.0f + (float)(rpm_fp - 0x1000) * g_racer_rpm_scale[r])
                : 4096.0f;
            if (clamped_fp < 4096.0f)  clamped_fp = 4096.0f;
            if (clamped_fp > 29866.0f) clamped_fp = 29866.0f;
            float pitch = clamped_fp / 23296.0f; /* 0x5b00 = 91 RPS = 5460 RPM */
            int sample_idx = (slot[3] != 0) ? 0 : 1; /* 0x0aa9c: thr=1 -> s0, thr=0 -> s1 */
            /* Per AUDIO.IRX 0x0aa64..0x0aaa8: off-throttle (slot[3]==0) keeps high-RPM coasting
               audible (~0.18f), while idle (pitch<=0.25, e.g. 6-car starting grid) stays at 0.11f
               and showroom preview (op 0x1F) / on-throttle (slot[3]!=0) plays at 0.22f. */
            float base_vol;
            if (slot[3] != 0 || g_engine_preview_mode) {
                base_vol = 0.22f;
            } else {
                float rpm_t = (pitch - 0.25f) * 4.0f;
                if (rpm_t < 0.0f) rpm_t = 0.0f;
                if (rpm_t > 1.0f) rpm_t = 1.0f;
                base_vol = 0.11f + 0.07f * rpm_t;
            }
            float gl = 0.0f, gr = 0.0f;
            rr_audio_calc_3d_gain(x, y, z, base_vol, &gl, &gr);
            if (gl < 1e-4f && gr < 1e-4f) {
                /* Out of audible range (e.g. distant AI car or car_select exit teleport):
                   release any active voice smoothly without respawning a silent voice. */
                rr_audio_stop_tagged(tag);
            } else if (!rr_audio_has_tagged(tag) ||
                g_racer_active_bank[r] != g_racer_bank[r] ||
                g_racer_sample[r] != sample_idx) {
                rr_audio_start_engine_bank(r, sample_idx, pitch, gl, gr);
            } else {
                rr_audio_update_tagged(tag, pitch, gl, gr);
            }
            g_stat_engine_updates++;
        }
    } else {
        rr_audio_stop_range(0, 1);
    }
}

/* --- Streaming VAG decoder & ring helpers --- */

static uint32_t rr_decode_vag_stream_ch(const uint8_t *vag, uint32_t num_blocks,
                                        int16_t *out_mono, int32_t *io_s1, int32_t *io_s2) {
    int32_t s1 = *io_s1;
    int32_t s2 = *io_s2;
    uint32_t n = 0;
    for (uint32_t b = 0; b < num_blocks; ++b) {
        const uint8_t *blk = vag + b * 16u;
        uint8_t sf = blk[0];
        uint8_t flags = blk[1];
        if (flags == 7) break;
        int shift = sf & 0x0F;
        int filter = (sf >> 4) & 0x0F;
        if (filter > 4) filter = 0;
        if (shift > 12) shift = 9;
        int32_t f0 = kVagF0[filter];
        int32_t f1 = kVagF1[filter];
        for (int i = 0; i < 14; ++i) {
            uint8_t byte = blk[2 + i];
            for (int nib = 0; nib < 2; ++nib) {
                int32_t raw = (nib == 0) ? (byte & 0x0F) : (byte >> 4);
                int32_t d = (raw << 28) >> 16; /* sign-extend 4-bit to 16-bit */
                int32_t sample = (d >> shift) + ((s1 * f0 + s2 * f1 + 32) >> 6);
                if (sample > 32767) sample = 32767;
                if (sample < -32768) sample = -32768;
                s2 = s1;
                s1 = sample;
                out_mono[n++] = (int16_t)sample;
            }
        }
    }
    *io_s1 = s1;
    *io_s2 = s2;
    return n;
}

static void rr_stream_ring_push_stereo(RrAudioStreamRing *ring, const int16_t *l, const int16_t *r, uint32_t frames) {
    if (frames == 0) return;
    voice_lock();
    if (!ring->buf) {
        ring->buf = (int16_t *)malloc(ring->cap * 2u * sizeof(int16_t));
        if (!ring->buf) {
            voice_unlock();
            return;
        }
    }
    /* If ring would overflow, drop oldest frames to keep streaming non-blocking. */
    if (frames >= ring->cap) {
        l += (frames - ring->cap);
        if (r) r += (frames - ring->cap);
        frames = ring->cap;
        ring->read_pos = 0;
        ring->write_pos = 0;
        ring->count = 0;
    } else if (ring->count + frames > ring->cap) {
        uint32_t drop = (ring->count + frames) - ring->cap;
        ring->read_pos = (ring->read_pos + drop) % ring->cap;
        ring->count -= drop;
    }
    uint32_t wp = ring->write_pos;
    for (uint32_t i = 0; i < frames; ++i) {
        int16_t sl = l[i];
        int16_t sr = r ? r[i] : sl;
        ring->buf[wp * 2u + 0u] = sl;
        ring->buf[wp * 2u + 1u] = sr;
        if (++wp == ring->cap) wp = 0;
    }
    ring->write_pos = wp;
    ring->count += frames;
    ring->active = 1;
    voice_unlock();
}

static uint32_t rr_stream_submit_stereo_mgav(RrAudioStreamRing *ring, const uint8_t *chunk, uint32_t size) {
    if (!ring || !chunk || size <= 0x40u) return 0;
    uint32_t pay_bytes = size - 0x40u;
    uint32_t half_blocks = (pay_bytes / 2u) / 16u;
    if (half_blocks == 0) return 0;
    if (half_blocks > 2048u) half_blocks = 2048u;
    uint32_t max_samp = half_blocks * 28u;
    int16_t *tmp_l = (int16_t *)malloc(max_samp * 2u * sizeof(int16_t));
    if (!tmp_l) return 0;
    int16_t *tmp_r = tmp_l + max_samp;
    const uint8_t *pay = chunk + 0x40u;
    uint32_t nl = rr_decode_vag_stream_ch(pay, half_blocks, tmp_l, &ring->s1[0], &ring->s2[0]);
    uint32_t nr = rr_decode_vag_stream_ch(pay + half_blocks * 16u, half_blocks, tmp_r, &ring->s1[1], &ring->s2[1]);
    uint32_t n = (nl < nr) ? nl : nr;
    if (n > 0) {
        rr_stream_ring_push_stereo(ring, tmp_l, tmp_r, n);
    }
    free(tmp_l);
    return n;
}

static void rr_stream_submit_music(const uint8_t *chunk, uint32_t size) {
    uint32_t n = rr_stream_submit_stereo_mgav(&g_music_ring, chunk, size);
    if (n > 0) g_stat_music_frames += n;
    if (chunk && size > 0x40u) {
        g_stat_music_chunks++;
        if (audio_trace_enabled() && g_stat_music_chunks <= 6) {
            fprintf(stderr, "[audio-music] chunk=%u size=0x%x frames=%u queued=%u\n",
                    g_stat_music_chunks, size, n, g_music_ring.count);
        }
    }
}

static int g_speech_ring_vagb; /* last speech-ring chunk was VAGB (kind 4) rather than VAGM-A (kind 7) */
static void rr_stream_submit_speech(const uint8_t *chunk, uint32_t size, int is_vagb) {
    g_speech_ring_vagb = is_vagb;
    if (!chunk || size <= 0x40u) return;
    if (!is_vagb && chunk[0x10] == 'M' && chunk[0x11] == 'G' && chunk[0x12] == 'A' && chunk[0x13] == 'V') {
        g_speech_ring.src_rate = 22050.0;
        uint32_t n = rr_stream_submit_stereo_mgav(&g_speech_ring, chunk, size);
        if (n > 0) g_stat_speech_frames += n;
        g_stat_speech_chunks++;
        if (audio_trace_enabled() && (g_stat_vagb_chunks + g_stat_speech_chunks) <= 6) {
            fprintf(stderr, "[audio-speech] kind=VAGM-A(stereo) size=0x%x rate=%.0f frames=%u queued=%u\n",
                    size, g_speech_ring.src_rate, n, g_speech_ring.count);
        }
        return;
    }
    uint32_t pay_bytes = size - 0x40u;
    uint32_t blocks = pay_bytes / 16u;
    if (blocks == 0) return;
    if (blocks > 4096u) blocks = 4096u;
    uint32_t be_rate = ((uint32_t)chunk[0x38] << 8) | (uint32_t)chunk[0x39];
    if (be_rate >= 8000u && be_rate <= 48000u) {
        g_speech_ring.src_rate = (double)be_rate;
    } else {
        g_speech_ring.src_rate = 22050.0;
    }
    int16_t *tmp = (int16_t *)malloc(blocks * 28u * sizeof(int16_t));
    if (!tmp) return;
    uint32_t n = rr_decode_vag_stream_ch(chunk + 0x40u, blocks, tmp, &g_speech_ring.s1[0], &g_speech_ring.s2[0]);
    if (n > 0) {
        rr_stream_ring_push_stereo(&g_speech_ring, tmp, NULL, n);
        g_stat_speech_frames += n;
    }
    free(tmp);
    if (is_vagb) g_stat_vagb_chunks++;
    else g_stat_speech_chunks++;
    if (audio_trace_enabled() && (g_stat_vagb_chunks + g_stat_speech_chunks) <= 6) {
        fprintf(stderr, "[audio-speech] kind=%s size=0x%x rate=%.0f frames=%u queued=%u\n",
                is_vagb ? "VAGB" : "VAGM-A", size, g_speech_ring.src_rate, n, g_speech_ring.count);
    }
}

static void rr_mix_stream_ring(RrAudioStreamRing *ring, float *out_stereo, uint32_t frame_count,
                               uint32_t sample_rate, float ch_scale) {
    if (!ring->active || !ring->buf || (ring->count == 0 && !ring->hist_primed) || sample_rate == 0) return;
    double step = ring->src_rate / (double)sample_rate;
    float g = ring->gain * ch_scale * (1.0f / 32768.0f);
    if (!ring->hist_primed) {
        ring->hist[0][0] = ring->hist[0][1] = 0;
        for (int k = 1; k < 4; ++k) {
            if (ring->count > 0) {
                uint32_t idx = ring->read_pos;
                ring->hist[k][0] = ring->buf[idx * 2u + 0u];
                ring->hist[k][1] = ring->buf[idx * 2u + 1u];
                if (++ring->read_pos == ring->cap) ring->read_pos = 0;
                ring->count--;
            } else {
                ring->hist[k][0] = ring->hist[k - 1][0];
                ring->hist[k][1] = ring->hist[k - 1][1];
            }
        }
        ring->hist_primed = 1;
    }
    for (uint32_t i = 0; i < frame_count; ++i) {
        int fi = (int)(ring->frac_pos * 256.0);
        if (fi < 0) fi = 0;
        if (fi > 255) fi = 255;
        const float *w = g_spu_gauss[fi];
        float sl = w[0] * (float)ring->hist[0][0] + w[1] * (float)ring->hist[1][0] +
                   w[2] * (float)ring->hist[2][0] + w[3] * (float)ring->hist[3][0];
        float sr = w[0] * (float)ring->hist[0][1] + w[1] * (float)ring->hist[1][1] +
                   w[2] * (float)ring->hist[2][1] + w[3] * (float)ring->hist[3][1];
        out_stereo[i * 2u + 0u] += sl * g;
        out_stereo[i * 2u + 1u] += sr * g;
        ring->frac_pos += step;
        while (ring->frac_pos >= 1.0) {
            ring->frac_pos -= 1.0;
            ring->hist[0][0] = ring->hist[1][0]; ring->hist[0][1] = ring->hist[1][1];
            ring->hist[1][0] = ring->hist[2][0]; ring->hist[1][1] = ring->hist[2][1];
            ring->hist[2][0] = ring->hist[3][0]; ring->hist[2][1] = ring->hist[3][1];
            if (ring->count > 0) {
                uint32_t idx = ring->read_pos;
                ring->hist[3][0] = ring->buf[idx * 2u + 0u];
                ring->hist[3][1] = ring->buf[idx * 2u + 1u];
                if (++ring->read_pos == ring->cap) ring->read_pos = 0;
                ring->count--;
            } else {
                ring->hist[3][0] = 0;
                ring->hist[3][1] = 0;
                if (ring->hist[0][0] == 0 && ring->hist[0][1] == 0 &&
                    ring->hist[1][0] == 0 && ring->hist[1][1] == 0 &&
                    ring->hist[2][0] == 0 && ring->hist[2][1] == 0) {
                    ring->hist_primed = 0;
                    return;
                }
            }
        }
    }
}

/* --- IOP boundary overrides --- */

extern uint32_t heap_sys_alloc(int32_t size, int32_t align); /* func_001201F0 (legacy) */
void audio_iop_queue_reset(void);

int32_t audio_iop_init(int32_t arg0, void *arg1) {
    (void)arg1;
    /* audio_iop_init.c: EE transfer buffer (buf_size + 0x40, 64-aligned) from the game heap. Unused on the host,
     * but the allocation keeps newlib's heap layout = PS2 for every later heap_sys_alloc. */
    audio_iop_queue_reset();
    uint32_t raw = heap_sys_alloc(arg0 + 0x40, 0x40);
    *(volatile uint32_t *)(uintptr_t)0x001F401Cu = 1;   /* SIF handler registered */
    *(volatile uint32_t *)(uintptr_t)0x001F4020u = raw; /* raw buffer */
    if (raw != 0)
        *(volatile uint32_t *)(uintptr_t)0x001F405Cu = (raw + 0x3Fu) & ~0x3Fu; /* aligned buffer */
    *(volatile uint32_t *)(uintptr_t)0x001F4058u = 0x00100000u; /* IOP audio heap size (cmd 0x1F answer) */
    *(volatile uint32_t *)(uintptr_t)0x001F4054u = 0x00096E00u; /* IOP audio heap base (cmd 0x1E answer) */
    *(volatile uint32_t *)(uintptr_t)0x001F4024u = 1;           /* bridge ready */
    AUDIO_IOP_READY = 1;
    AUDIO_XFER_IN_FLIGHT = 0;
    AUDIO_XFER_DONE = 1;
    /* the status bytes ($gp+0x1FD0..0x1FDB) stay 0 until audio_init's poll consumes the first reply: audio_init's
     * command buffer (0x2400C0+4) carries them as 0 on the PS2 */
    g_iop_reply_seq = 0;
    g_iop_boot_second_reply = 1;
    return 0;
}

int32_t audio_iop_shutdown(void) {
    memset(g_emitters, 0, sizeof(g_emitters));
    for (int i = 0; i < RR_MAX_VOICES; ++i) {
        g_voices[i].active = 0;
        free(g_voices[i].pcm);
        g_voices[i].pcm = NULL;
    }
    for (int i = 0; i < g_num_banks; ++i) {
        free(g_banks[i].data);
        g_banks[i].data = NULL;
    }
    g_num_banks = 0;
    voice_lock();
    free(g_music_ring.buf);
    g_music_ring.buf = NULL;
    g_music_ring.read_pos = g_music_ring.write_pos = g_music_ring.count = 0;
    g_music_ring.active = 0;
    rr_stream_ring_reset_hist(&g_music_ring);
    free(g_speech_ring.buf);
    g_speech_ring.buf = NULL;
    g_speech_ring.read_pos = g_speech_ring.write_pos = g_speech_ring.count = 0;
    g_speech_ring.active = 0;
    rr_stream_ring_reset_hist(&g_speech_ring);
    free(g_flm_ring.buf);
    g_flm_ring.buf = NULL;
    g_flm_ring.read_pos = g_flm_ring.write_pos = g_flm_ring.count = 0;
    g_flm_ring.active = 0;
    rr_stream_ring_reset_hist(&g_flm_ring);
    voice_unlock();
    return 0;
}

void rr_audio_iop_frame_end(void);
int32_t audio_poll_iop_reply(void) {
    rr_audio_iop_frame_end(); /* deferred stream chunk releases (see rr_aiq_defer_release) */
    /* audio_poll_iop_reply.c: clears both transfer flags, then applies the reply status bytes */
    AUDIO_IOP_READY = 1;
    AUDIO_XFER_IN_FLIGHT = 0;
    AUDIO_XFER_DONE = 0;
    int processed = 0;
    if (AUDIO_REPLY_STATE == 3) {
        if (AUDIO_REPLY_PKT[0x1D] == 5) {
            const volatile uint8_t *data = (const volatile uint8_t *)(uintptr_t)*(volatile uint32_t *)(AUDIO_REPLY_PKT + 0x20);
            if (data) {
                /* the chunks the SPU2 started during the frame's playback (host: drained at the vsync) ride the
                 * reply the EE reads here, before the frame's refill, so its own kind-5 reply has none (PS2 frame
                 * 304: audio_iop_music_ring_dec from this poll, then the kind-3 refill; reply count 0; memdiff #37) */
                rr_audio_iop_reply_music((volatile uint8_t *)data);
                *(volatile uint8_t *)(uintptr_t)(PS2_GP + 0x1FD4u) = data[8];
                AUDIO_MUSIC_ENABLED  = data[10];
                AUDIO_SPEECH_ENABLED = data[13];
                *(volatile uint8_t *)(uintptr_t)(PS2_GP + 0x1FDBu) = data[15];
                *(volatile uint8_t *)(uintptr_t)(PS2_GP + 0x1FD0u) = data[4];
                /* entries 6 / 8 / 12 = audio_iop_{music,vagb,speech}_ring_dec on the PS2 in-flight words that
                   rr_aiq_job counts up: the IOP's started chunks are the host rings' consumption, so the words
                   follow the host counts (audio_iop_music_ring_count / speech ring) down, never up */
                int32_t mc = audio_iop_music_ring_count();
                volatile int32_t *w = (volatile int32_t *)(uintptr_t)0x001F4028u;
                if (*w > mc) *w = mc;
                voice_lock();
                int32_t sc = (int32_t)((g_speech_ring.count + RR_STREAM_CHUNK_FRM - 1u) / RR_STREAM_CHUNK_FRM);
                voice_unlock();
                w = (volatile int32_t *)(uintptr_t)(g_speech_ring_vagb ? 0x001F4034u : 0x001F4040u);
                if (*w > sc) *w = sc;
            }
        }
        AUDIO_REPLY_STATE = 0;
        /* audio_iop_send_ack: ACK packet (status 3) from the slot's table entry; sceSifSendCmd sets psize 0x40 */
        volatile uint8_t *ack = AUDIO_ACK_TABLE + ((uint32_t)AUDIO_REPLY_PKT[0x1E] << 6);
        ack[0x1C] = 3;
        *(volatile uint32_t *)ack = 0x40u;
        processed = 1;
        if (g_iop_boot_second_reply) {
            /* boot: the second answer to audio_init's command buffer lands after its poll loop (see g_iop_reply_seq) */
            g_iop_boot_second_reply = 0;
            AUDIO_XFER_DONE = 1;
            rr_audio_iop_reply();
        }
    }
    int speech_done = 0;
    voice_lock();
    if (g_speech_was_playing && g_speech_ring.count == 0 && !g_speech_ring.hist_primed) {
        g_speech_was_playing = 0;
        g_speech_ring.active = 0;
        speech_done = 1;
    }
    voice_unlock();
    if (speech_done) {
        audio_speech_on_iop_done();
    }
    return processed;
}

int32_t audio_iop_music_ring_count(void) {
    /* On PS2, AUDIO.IRX pulls 1 chunk out of the 10-slot IOP RAM ring into the SPU2 DMA
       buffer (decrementing D_001F4028 as soon as playback of that chunk starts). Using floor
       division after subtracting that 1-chunk SPU2 buffer keeps D_001EF76C aligned with PS2
       on stop/resume (e.g. car_select). */
    uint32_t iop_rem = (g_music_ring.count > RR_STREAM_CHUNK_FRM)
                     ? (g_music_ring.count - RR_STREAM_CHUNK_FRM) : 0u;
    uint32_t c = iop_rem / RR_STREAM_CHUNK_FRM;
    if (c > 10u) c = 10u;
    return (int32_t)c;
}
int32_t audio_iop_music_ring_free_slots(void) {
    return 10 - audio_iop_music_ring_count();
}
int32_t audio_iop_speech_ring_free_slots(void) {
    uint32_t c = (g_speech_ring.count + RR_STREAM_CHUNK_FRM - 1u) / RR_STREAM_CHUNK_FRM;
    if (c > 3u) c = 3u;
    return 3 - (int32_t)c;
}
void audio_iop_music_ring_reset(void) {
    *(volatile int32_t *)(uintptr_t)0x001F4028u = 0; /* PS2 ring count + write cursor (rr_aiq_job) */
    *(volatile int32_t *)(uintptr_t)0x001F402Cu = 0;
    g_reply_music_prev = -1;
    voice_lock();
    g_music_ring.read_pos = 0;
    g_music_ring.write_pos = 0;
    g_music_ring.count = 0;
    g_music_ring.frac_pos = 0.0;
    g_music_ring.s1[0] = g_music_ring.s2[0] = 0;
    g_music_ring.s1[1] = g_music_ring.s2[1] = 0;
    rr_stream_ring_reset_hist(&g_music_ring);
    voice_unlock();
}
void audio_iop_speech_ring_reset(void) {
    *(volatile int32_t *)(uintptr_t)0x001F4040u = 0;
    *(volatile int32_t *)(uintptr_t)0x001F4044u = 0;
    voice_lock();
    g_speech_ring.read_pos = 0;
    g_speech_ring.write_pos = 0;
    g_speech_ring.count = 0;
    g_speech_ring.frac_pos = 0.0;
    g_speech_ring.s1[0] = g_speech_ring.s2[0] = 0;
    g_speech_ring.s1[1] = g_speech_ring.s2[1] = 0;
    rr_stream_ring_reset_hist(&g_speech_ring);
    voice_unlock();
}
void    audio_iop_queue_reset(void) {
    /* audio_iop_queue_reset.c: 8 outgoing + 8 reply-ACK slots get their slot ids, cursors zeroed */
    for (uint32_t i = 0; i < 8u; ++i) {
        AUDIO_TX_TABLE[(i << 6) + 0x1C] = 0;
        AUDIO_TX_TABLE[(i << 6) + 0x1E] = (uint8_t)i;
        AUDIO_ACK_TABLE[(i << 6) + 0x1E] = (uint8_t)i;
    }
    *(volatile uint32_t *)(uintptr_t)0x001F4010u = 0; /* job count, ring cursors, heap front/top use */
    *(volatile uint32_t *)(uintptr_t)0x001F4018u = 0;
    *(volatile uint32_t *)(uintptr_t)0x001F4014u = 0;
    *(volatile uint32_t *)(uintptr_t)0x001F4050u = 0;
    *(volatile uint32_t *)(uintptr_t)0x001F404Cu = 0;
}
void rr_aiq_reset_stream_ptrs(void);
void    audio_iop_reset_stream_ptrs(void) { rr_aiq_reset_stream_ptrs(); }
static void rr_aiq_job(uint8_t kind, uint32_t src, uint32_t size, uint8_t sub_arg);
void    audio_iop_send_ctrl(int32_t a, int32_t b, int32_t c) {
    (void)b; (void)c;
    rr_aiq_job(6, 0, 0, (uint8_t)a);
    if (a == 2) audio_iop_music_ring_reset();
}
void    audio_iop_sync_ctrl(void) { audio_iop_send_ctrl(0, 0, 0); }

extern void stream_chunk_release_enqueue(void *chunk);

/* Stream chunk jobs (kind 3/4/7) are released by audio_iop_sif_handler when AUDIO.IRX reports the transfer done
 * (status 3), an interrupt that lands after the frame's last stream_chunk_release_drain and before the vsync: the
 * PS2 dump of the music-chunk frame shows the chunk in the released ring (D_001EF890[w], D_001EF990 +1) with the
 * drain index D_001EF994 not yet past it (memdiff #36). The host transfer completes at once, so the release waits
 * for the frame end (gs_swap_buffers) or the next reply poll, whichever comes first. */
static uint32_t g_rel_pending[16];
static uint32_t g_rel_npending;
static void rr_aiq_defer_release(uint32_t chunk) {
    if (g_rel_npending < 16u) g_rel_pending[g_rel_npending++] = chunk;
    else stream_chunk_release_enqueue((void *)(uintptr_t)chunk);
}
void rr_audio_iop_frame_end(void) {
    for (uint32_t i = 0; i < g_rel_npending; ++i) stream_chunk_release_enqueue((void *)(uintptr_t)g_rel_pending[i]);
    g_rel_npending = 0;
}

/* EE-side AUDIO.IRX transfer queue bookkeeping (audio_iop_enqueue.c / audio_iop_pump_queue.c /
 * audio_iop_release_slot.c / audio_iop_alloc_stream_rings.c): the host consumes every transfer at once, but the
 * queue cursors, the 8 tx records (SifCmdHeader + job), the IOP heap/ring words and the ring cursors stay = PS2.
 * The IOP answers each job synchronously (status 3 reply -> audio_iop_sif_handler -> release_slot). */
#define AIQ_W(a) (*(volatile uint32_t *)(uintptr_t)(a))
#define AIQ_COUNT      AIQ_W(0x001F4010u)
#define AIQ_WCUR       AIQ_W(0x001F4014u)
#define AIQ_RCUR       AIQ_W(0x001F4018u)
#define AIQ_READY      AIQ_W(0x001F4024u)
#define AIQ_FRONT_USED AIQ_W(0x001F404Cu)
#define AIQ_TOP_USED   AIQ_W(0x001F4050u)
#define AIQ_HEAP_BASE  AIQ_W(0x001F4054u)
#define AIQ_HEAP_SIZE  AIQ_W(0x001F4058u)
#define AIQ_IOP_HEAP_BASE 0x00096E00u /* AUDIO.IRX answer to init cmd 0x1E (every PS2 dump) */
#define AIQ_IOP_HEAP_SIZE 0x00100000u /* answer to cmd 0x1F */

static void rr_aiq_alloc_stream_rings(void) {
    uint32_t heap_size = AIQ_HEAP_SIZE, top = AIQ_TOP_USED, front = AIQ_FRONT_USED;
    if ((heap_size - top) - front >= 0x6D800u) {
        uint32_t end = AIQ_HEAP_BASE + heap_size;
        AIQ_W(0x001F4028u) = 0;
        AIQ_W(0x001F402Cu) = 0;
        AIQ_TOP_USED = top + 0x66000u;
        AIQ_W(0x001F4030u) = (end - top) - 0x3C000u;
        AIQ_W(0x001F403Cu) = (end - (top + 0x3C000u)) - 0x18000u;
        AIQ_W(0x001F4034u) = 0;
        AIQ_W(0x001F4038u) = 0;
        AIQ_W(0x001F4040u) = 0;
        AIQ_W(0x001F4048u) = (end - (top + 0x54000u)) - 0x12000u;
        AIQ_W(0x001F4044u) = 0;
    }
}

static void rr_aiq_job(uint8_t kind, uint32_t src, uint32_t size, uint8_t sub_arg) {
    static const uint8_t kType[8] = { 1, 0, 1, 2, 3, 0, 0, 4 }; /* D_001ED110 */
    if (AIQ_READY == 0 || AIQ_COUNT == 8u) return;
    /* audio_iop_enqueue */
    volatile uint8_t *job = AUDIO_TX_TABLE + (AIQ_WCUR << 6);
    int i;
    for (i = 0; i < 8; ++i) {
        if (++AIQ_WCUR == 8u) AIQ_WCUR = 0;
        if (job[0x1C] == 0) break;
        job = (AIQ_WCUR == 0) ? AUDIO_TX_TABLE : job + 0x40;
    }
    if (i == 8) return;
    *(volatile uint32_t *)(job + 0x10) = src;
    *(volatile uint32_t *)(job + 0x14) = size;
    *(volatile uint32_t *)(job + 0x18) = 0;
    job[0x1D] = kind;
    job[0x1F] = sub_arg;
    job[0x1C] = 1;
    if (++AIQ_COUNT != 1u) return;
    /* audio_iop_pump_queue */
    volatile uint8_t *e = AUDIO_TX_TABLE + (AIQ_RCUR << 6);
    for (i = 0; i < 8; ++i) {
        if (++AIQ_RCUR == 8u) AIQ_RCUR = 0;
        if (e[0x1C] == 1) break;
        e = (AIQ_RCUR == 0) ? AUDIO_TX_TABLE : e + 0x40;
    }
    if (i == 8) return;
    uint32_t sz = *(volatile uint32_t *)(e + 0x14), used = AIQ_FRONT_USED, addr = 0;
    if (sz != 0) {
        if (sz & 0xFu) sz += 0x10u - (sz & 0xFu);
        uint32_t al = (sz & 0x3Fu) ? sz + (0x40u - (sz & 0x3Fu)) : sz;
        uint8_t type = kType[e[0x1D] & 7u];
        if (type >= 2) {
            static const uint32_t kBase[3] = { 0x001F4030u, 0x001F403Cu, 0x001F4048u };
            static const uint32_t kLen[3] = { 10u, 4u, 3u };
            uint32_t b = kBase[type - 2];
            if (AIQ_W(b) == 0) rr_aiq_alloc_stream_rings();
            addr = AIQ_W(b) + AIQ_W(b - 4u) * 0x6000u;
            if (++AIQ_W(b - 4u) == kLen[type - 2]) AIQ_W(b - 4u) = 0;
            AIQ_W(b - 8u)++;
            used = AIQ_FRONT_USED;
        } else if (type == 0) {
            used = al;
            addr = AIQ_HEAP_BASE;
        } else {
            AIQ_TOP_USED += al;
            addr = (AIQ_HEAP_BASE + AIQ_HEAP_SIZE) - AIQ_TOP_USED;
            used = AIQ_FRONT_USED;
        }
    }
    AIQ_FRONT_USED = used;
    e[0x1C] = 2;
    *(volatile uint32_t *)(e + 0x20) = addr;
    /* iop_sif_send_cmd_sync(0, e, 0x40, src, addr, sz): sceSifSendCmd fills the SifCmdHeader */
    *(volatile uint32_t *)(e + 0x00) = 0x40u | (sz << 8);
    *(volatile uint32_t *)(e + 0x04) = addr;
    *(volatile uint32_t *)(e + 0x08) = 0;
    *(volatile uint32_t *)(e + 0x0C) = 0;
    /* IOP done (status 3) -> audio_iop_sif_handler -> audio_iop_release_slot; pump finds nothing else */
    if (*(volatile uint32_t *)(e + 0x20) == AIQ_HEAP_BASE) AIQ_FRONT_USED = 0;
    e[0x1C] = 0;
    AIQ_COUNT--;
}

void rr_aiq_reset_stream_ptrs(void) { /* audio_iop_reset_stream_ptrs.c */
    AIQ_TOP_USED = 0;
    AIQ_W(0x001F4030u) = 0;
    AIQ_W(0x001F403Cu) = 0;
    AIQ_W(0x001F4048u) = 0;
}

int32_t audio_iop_submit(uint8_t kind, uint32_t node_addr, uint32_t aligned_size, int32_t a3) {
    (void)a3;
    rr_aiq_job(kind, node_addr, aligned_size, 0);
    if (kind == 0 || kind == 1 || kind == 2) {
        rr_audio_store_bank(kind, (const RrResNodeView *)(uintptr_t)node_addr);
        return 1; /* should_free = 1: EE can free the ResNode */
    }
    if (kind == 3) {
        rr_stream_submit_music((const uint8_t *)(uintptr_t)node_addr, aligned_size);
        g_reply_music_subs++;
        rr_aiq_defer_release(node_addr);
        return 1;
    }
    if (kind == 4) {
        rr_stream_submit_speech((const uint8_t *)(uintptr_t)node_addr, aligned_size, 1);
        rr_aiq_defer_release(node_addr);
        return 1;
    }
    if (kind == 7) {
        rr_stream_submit_speech((const uint8_t *)(uintptr_t)node_addr, aligned_size, 0);
        rr_aiq_defer_release(node_addr);
        return 1;
    }
    if (kind == 5) {
        rr_audio_parse_cmd_buffer((const uint8_t *)(uintptr_t)node_addr, aligned_size);
        rr_audio_iop_take_state((const volatile uint8_t *)(uintptr_t)(node_addr + 4u));
        /* the IOP answer arrives at once: audio_iop_sif_handler sets DONE (and READY); IN_FLIGHT stays 1 as
         * audio_submit_cmd_buffer left it until the next audio_poll_iop_reply, like on the PS2 at a frame end */
        AUDIO_IOP_READY = 1;
        AUDIO_XFER_DONE = 1;
        rr_audio_iop_reply();
        return 0;
    }
    return 1;
}

/* --- Host mixer & stats (called from rr::platform::Audio / tests/rr_game.cpp) --- */

void rr_audio_set_channel_volume(int channel, unsigned vol) {
    if (vol > 127u) vol = 127u;
    if (channel >= 1 && channel <= 5) {
        g_ch_vol[channel] = (float)vol / 127.0f;
        if (audio_trace_enabled()) {
            fprintf(stderr, "[audio-vol] ch=%d vol=%u (%.3f)\n", channel, vol, g_ch_vol[channel]);
        }
    }
}

void rr_audio_flm_reset(void) {
    voice_lock();
    g_flm_ring.read_pos = 0;
    g_flm_ring.write_pos = 0;
    g_flm_ring.count = 0;
    g_flm_ring.frac_pos = 0.0;
    g_flm_ring.active = 0;
    g_flm_ring.s1[0] = g_flm_ring.s2[0] = 0;
    g_flm_ring.s1[1] = g_flm_ring.s2[1] = 0;
    rr_stream_ring_reset_hist(&g_flm_ring);
    voice_unlock();
}

uint32_t rr_audio_flm_submit_mgav(const uint8_t *chunk, uint32_t size) {
    uint32_t n = rr_stream_submit_stereo_mgav(&g_flm_ring, chunk, size);
    if (n > 0) {
        g_stat_flm_chunks++;
        g_stat_flm_frames += n;
        if (audio_trace_enabled() && g_stat_flm_chunks <= 6) {
            fprintf(stderr, "[audio-flm] chunk=%u size=0x%x frames=%u queued=%u\n",
                    g_stat_flm_chunks, size, n, g_flm_ring.count);
        }
    }
    return n;
}

uint32_t rr_audio_flm_queued_frames(void) {
    uint32_t c;
    voice_lock();
    c = g_flm_ring.count;
    voice_unlock();
    return c;
}

void rr_audio_get_flm_stats(uint32_t *chunks, uint32_t *frames) {
    if (chunks) *chunks = g_stat_flm_chunks;
    if (frames) *frames = g_stat_flm_frames;
}

static inline uint32_t rr_voice_idx(const RrAudioVoice *vo, int32_t idx) {
    if (idx < 0) {
        return (vo->loop && vo->num_samples > vo->loop_start) ? (vo->num_samples - 1u) : 0u;
    }
    if ((uint32_t)idx >= vo->num_samples) {
        if (vo->loop && vo->num_samples > vo->loop_start) {
            uint32_t span = vo->num_samples - vo->loop_start;
            return vo->loop_start + (((uint32_t)idx - vo->loop_start) % span);
        }
        return vo->num_samples - 1u;
    }
    return (uint32_t)idx;
}

void rr_audio_mix(float *out_stereo, uint32_t frame_count, uint32_t sample_rate) {
    rr_audio_init_gauss();
    memset(out_stereo, 0, frame_count * 2u * sizeof(float));
    double rate_scale = (sample_rate > 0) ? (48000.0 / (double)sample_rate) : 1.0;
    voice_lock();
    if (!g_audio_paused) {
        for (int v = 0; v < RR_MAX_VOICES; ++v) {
            RrAudioVoice *vo = &g_voices[v];
            if (!vo->active || !vo->pcm || vo->num_samples == 0) continue;
            double step = vo->step * rate_scale;
            float ch_g = g_ch_vol[vo->vol_ch <= 5u ? vo->vol_ch : 1u];
            float gl = vo->gain_l * ch_g * (1.0f / 32768.0f);
            float gr = vo->gain_r * ch_g * (1.0f / 32768.0f);
            float rel_decay = vo->releasing ? expf(-1.0f / (0.06f * (float)sample_rate)) : 1.0f;
            for (uint32_t i = 0; i < frame_count; ++i) {
                if (vo->releasing) {
                    vo->gain_l *= rel_decay;
                    vo->gain_r *= rel_decay;
                    gl = vo->gain_l * ch_g * (1.0f / 32768.0f);
                    gr = vo->gain_r * ch_g * (1.0f / 32768.0f);
                    if (vo->gain_l < 1e-4f && vo->gain_r < 1e-4f) {
                        vo->active = 0;
                        vo->releasing = 0;
                        break;
                    }
                }
                uint32_t idx = (uint32_t)vo->pos;
                if (idx >= vo->num_samples) {
                    if (vo->loop && vo->num_samples > vo->loop_start) {
                        double span = (double)(vo->num_samples - vo->loop_start);
                        vo->pos = (double)vo->loop_start + fmod(vo->pos - (double)vo->loop_start, span);
                        idx = (uint32_t)vo->pos;
                        if (idx >= vo->num_samples) idx = vo->loop_start;
                    } else {
                        vo->active = 0;
                        break;
                    }
                }
                int fi = (int)((vo->pos - (double)idx) * 256.0);
                if (fi < 0) fi = 0;
                if (fi > 255) fi = 255;
                const float *w = g_spu_gauss[fi];
                float s = w[0] * (float)vo->pcm[rr_voice_idx(vo, (int32_t)idx - 1)] +
                          w[1] * (float)vo->pcm[idx] +
                          w[2] * (float)vo->pcm[rr_voice_idx(vo, (int32_t)idx + 1)] +
                          w[3] * (float)vo->pcm[rr_voice_idx(vo, (int32_t)idx + 2)];
                out_stereo[i * 2 + 0] += s * gl;
                out_stereo[i * 2 + 1] += s * gr;
                vo->pos += step;
            }
        }
        {
            /* RR_DET_MUSIC_LAG=N (memdiff `#! music-lag N`, deterministic runs only): the first music stream starts
             * playing N vsyncs late. PCSX2 starts the boot music stream at frame 11 (native 5: IOP module loads take
             * vsyncs there) and AUDIO.IRX's SPU2 start adds ~2 more, so its ring frees a slot 8 frames later at every
             * race chunk (memdiff #36); a load-timing phase like the field phase, seeded like it. */
            static int64_t music_hold = -1;
            uint32_t skip = 0;
            if (music_hold < 0) {
                const char *e = getenv("RR_DET_MUSIC_LAG");
                music_hold = (e && e[0]) ? (int64_t)(atof(e) * 48000.0 * 1001.0 / 60000.0 + 0.5) : 0;
            }
            if (music_hold > 0 && g_music_ring.active && g_music_ring.count > 0) {
                skip = (music_hold < (int64_t)frame_count) ? (uint32_t)music_hold : frame_count;
                music_hold -= skip;
            }
            if (skip < frame_count)
                rr_mix_stream_ring(&g_music_ring, out_stereo + skip * 2u, frame_count - skip, sample_rate, g_ch_vol[2]);
        }
        rr_mix_stream_ring(&g_speech_ring, out_stereo, frame_count, sample_rate, g_ch_vol[4]);
    }
    rr_mix_stream_ring(&g_flm_ring, out_stereo, frame_count, sample_rate, g_ch_vol[3]);
    voice_unlock();
}

void rr_audio_get_stream_stats(uint32_t *music_chunks, uint32_t *vagb_chunks,
                               uint32_t *speech_chunks, uint32_t *music_frames,
                               uint32_t *speech_frames) {
    if (music_chunks) *music_chunks = g_stat_music_chunks;
    if (vagb_chunks) *vagb_chunks = g_stat_vagb_chunks;
    if (speech_chunks) *speech_chunks = g_stat_speech_chunks;
    if (music_frames) *music_frames = g_stat_music_frames;
    if (speech_frames) *speech_frames = g_stat_speech_frames;
}

void rr_audio_get_stats(uint32_t *cvkh, uint32_t *cvkb, uint32_t *cshd,
                        uint32_t *cmd_bufs, uint32_t *cmds_total,
                        uint32_t *sfx_2d, uint32_t *sfx_3d, uint32_t *voices_started) {
    if (cvkh) *cvkh = g_stat_cvkh;
    if (cvkb) *cvkb = g_stat_cvkb;
    if (cshd) *cshd = g_stat_cshd;
    if (cmd_bufs) *cmd_bufs = g_stat_cmd_bufs;
    if (cmds_total) *cmds_total = g_stat_cmds_total;
    if (sfx_2d) *sfx_2d = g_stat_sfx_2d;
    if (sfx_3d) *sfx_3d = g_stat_sfx_3d;
    if (voices_started) *voices_started = g_stat_voices_started;
}
