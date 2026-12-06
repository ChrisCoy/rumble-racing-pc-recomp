/* Host IOP audio boundary: replaces PS2 SIF/IOP audio driver (`audio_iop_*`)
 * with native bank capture (Cvkh/Cvkb/Cshd), command buffer parsing, PS2 SPU2
 * ADPCM (VAG) decoding, and a 32-voice stereo float mixer pulled by miniaudio. */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PS2_GP 0x001F16F0u
#define AUDIO_XFER_IN_FLIGHT (*(volatile int32_t *)(uintptr_t)(PS2_GP + 0x1AE8u))
#define AUDIO_XFER_DONE      (*(volatile int32_t *)(uintptr_t)(PS2_GP + 0x1AECu))
#define AUDIO_IOP_READY      (*(volatile int32_t *)(uintptr_t)(PS2_GP + 0x1FE8u))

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

typedef struct RrAudioBank {
    uint8_t  kind;     /* 0=Cvkh, 1=Cvkb, 2=Cshd */
    uint32_t param1;   /* bank/slot id */
    uint32_t size;
    uint8_t *data;
} RrAudioBank;

typedef struct RrAudioVoice {
    int      active;
    int16_t *pcm;       /* decoded mono PCM16 samples */
    uint32_t num_samples;
    double   pos;       /* fractional sample cursor */
    double   step;      /* source_rate / output_rate */
    float    gain_l;
    float    gain_r;
} RrAudioVoice;

static RrAudioBank  g_banks[RR_MAX_AUDIO_BANKS];
static int          g_num_banks = 0;
static RrAudioVoice g_voices[RR_MAX_VOICES];
static int          g_audio_trace = -1;

/* Stats for headless verification */
static uint32_t g_stat_cvkh = 0;
static uint32_t g_stat_cvkb = 0;
static uint32_t g_stat_cshd = 0;
static uint32_t g_stat_cmd_bufs = 0;
static uint32_t g_stat_cmds_total = 0;
static uint32_t g_stat_sfx_2d = 0;
static uint32_t g_stat_sfx_3d = 0;
static uint32_t g_stat_voices_started = 0;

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
static int16_t *rr_decode_vag(const uint8_t *vag, uint32_t max_bytes, uint32_t *out_samples) {
    uint32_t max_blocks = max_bytes / 16u;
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

    if (g_num_banks >= RR_MAX_AUDIO_BANKS) return;
    uint8_t *copy = (uint8_t *)malloc(sz);
    if (!copy) return;
    memcpy(copy, src, sz);
    g_banks[g_num_banks].kind = kind;
    g_banks[g_num_banks].param1 = node->param1;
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

static void rr_audio_start_voice(int16_t *pcm, uint32_t num_samples, float src_rate, float gain_l, float gain_r) {
    if (!pcm || num_samples == 0) {
        free(pcm);
        return;
    }
    voice_lock();
    int slot = -1;
    for (int i = 0; i < RR_MAX_VOICES; ++i) {
        if (!g_voices[i].active) {
            slot = i;
            break;
        }
    }
    if (slot < 0) slot = 0;
    if (g_voices[slot].pcm) {
        free(g_voices[slot].pcm);
    }
    g_voices[slot].pcm = pcm;
    g_voices[slot].num_samples = num_samples;
    g_voices[slot].pos = 0.0;
    g_voices[slot].step = (double)src_rate / 48000.0;
    g_voices[slot].gain_l = gain_l;
    g_voices[slot].gain_r = gain_r;
    g_voices[slot].active = 1;
    g_stat_voices_started++;
    voice_unlock();
}

static const RrAudioBank *rr_audio_find_bank(uint8_t kind, uint32_t param1) {
    for (int i = g_num_banks - 1; i >= 0; --i) {
        if (g_banks[i].kind == kind && g_banks[i].param1 == param1) {
            return &g_banks[i];
        }
    }
    return NULL;
}

static void rr_audio_play_sfx_id(uint16_t sfx_id, float gain_l, float gain_r) {
    for (int b = g_num_banks - 1; b >= 0; --b) {
        if (g_banks[b].kind != 2 || g_banks[b].size < 12) continue;
        const uint8_t *cshd = g_banks[b].data;
        uint16_t bank_id = *(const uint16_t *)(cshd + 4);
        uint16_t num_entries = *(const uint16_t *)(cshd + 6);
        uint32_t entries_off = *(const uint32_t *)(cshd + 8);
        for (uint16_t e = 0; e < num_entries; ++e) {
            uint32_t off = entries_off + (uint32_t)e * 36u;
            if (off + 36u > g_banks[b].size) break;
            const uint8_t *ent = cshd + off;
            uint32_t ent_id = *(const uint32_t *)(ent + 8);
            if (ent_id != (uint32_t)sfx_id) continue;

            uint16_t sample_idx = *(const uint16_t *)(ent + 2);
            const RrAudioBank *cvkh = rr_audio_find_bank(0, bank_id);
            const RrAudioBank *cvkb = rr_audio_find_bank(1, bank_id);
            if (!cvkh || !cvkb || cvkh->size < 0x10u + ((uint32_t)sample_idx + 1u) * 4u) return;

            uint32_t desc_off = *(const uint32_t *)(cvkh->data + 0x10u + (uint32_t)sample_idx * 4u);
            if (desc_off == 0 || desc_off + 24u > cvkh->size) return;
            const uint8_t *desc = cvkh->data + desc_off;
            uint32_t d0 = *(const uint32_t *)(desc + 0);
            uint32_t d4 = *(const uint32_t *)(desc + 4);
            uint32_t d8 = *(const uint32_t *)(desc + 8);
            uint32_t d12 = *(const uint32_t *)(desc + 12);
            uint32_t d16 = *(const uint32_t *)(desc + 16);
            uint32_t d20 = *(const uint32_t *)(desc + 20);
            if (audio_trace_enabled()) {
                fprintf(stderr, "[audio-desc] sfx=%u bank=0x%x idx=%u off=0x%x d=%08x %08x %08x %08x %08x %08x\n",
                        (unsigned)sfx_id, (unsigned)bank_id, (unsigned)sample_idx,
                        desc_off, d0, d4, d8, d12, d16, d20);
            }
            uint32_t vag_off = d20;
            if (vag_off >= cvkb->size) return;
            uint32_t num_samples = 0;
            int16_t *pcm = rr_decode_vag(cvkb->data + vag_off, cvkb->size - vag_off, &num_samples);
            float src_rate = 22050.0f;
            if (audio_trace_enabled()) {
                fprintf(stderr, "[audio-play] sfx=%u bank=0x%x idx=%u vag_off=0x%x samples=%u rate=%.0f\n",
                        (unsigned)sfx_id, (unsigned)bank_id, (unsigned)sample_idx,
                        vag_off, num_samples, src_rate);
            }
            rr_audio_start_voice(pcm, num_samples, src_rate, gain_l, gain_r);
            return;
        }
    }
}

static void rr_audio_parse_cmd_buffer(const uint8_t *buf, uint32_t size) {
    if (!buf || size < 0x40u) return;
    g_stat_cmd_bufs++;
    int32_t count = *(const int32_t *)(buf + 0x00);
    if (count < 0) count = 0;
    if (count > 40) count = 40;
    g_stat_cmds_total += (uint32_t)count;

    for (int32_t i = 0; i < count; ++i) {
        const uint8_t *pkt = buf + 0x40u + (uint32_t)i * 0x40u;
        uint8_t op = pkt[0];
        if (op == 0x21) {
            if (pkt[1] == 1) {
                uint16_t sfx_id = *(const uint16_t *)(pkt + 2);
                float vol = (float)pkt[4] * (0.4f / 255.0f);
                g_stat_sfx_2d++;
                rr_audio_play_sfx_id(sfx_id, vol, vol);
            }
        } else if (op == 0x13) {
            uint16_t sfx_id = *(const uint16_t *)(pkt + 2);
            g_stat_sfx_2d++;
            rr_audio_play_sfx_id(sfx_id, 0.35f, 0.35f);
        } else if (op == 0x14) {
            uint16_t sfx_id = *(const uint16_t *)(pkt + 2);
            g_stat_sfx_3d++;
            rr_audio_play_sfx_id(sfx_id, 0.25f, 0.25f);
        }
    }
}

/* --- IOP boundary overrides --- */

int32_t audio_iop_init(int32_t arg0, void *arg1) {
    (void)arg0;
    (void)arg1;
    AUDIO_IOP_READY = 1;
    AUDIO_XFER_IN_FLIGHT = 0;
    AUDIO_XFER_DONE = 1;
    return 0;
}

int32_t audio_iop_shutdown(void) {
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
    return 0;
}

int32_t audio_poll_iop_reply(void) {
    AUDIO_IOP_READY = 1;
    AUDIO_XFER_IN_FLIGHT = 0;
    AUDIO_XFER_DONE = 1;
    return 1;
}

int32_t audio_iop_music_ring_free_slots(void) { return 0; }
int32_t audio_iop_speech_ring_free_slots(void) { return 0; }
int32_t audio_iop_music_ring_count(void) { return 0; }
void    audio_iop_music_ring_reset(void) {}
void    audio_iop_speech_ring_reset(void) {}
void    audio_iop_queue_reset(void) {}
void    audio_iop_reset_stream_ptrs(void) {}
void    audio_iop_send_ctrl(int32_t a, int32_t b, int32_t c) { (void)a; (void)b; (void)c; }
void    audio_iop_sync_ctrl(void) {}

int32_t audio_iop_submit(uint8_t kind, uint32_t node_addr, uint32_t aligned_size, int32_t a3) {
    (void)a3;
    if (kind == 0 || kind == 1 || kind == 2) {
        rr_audio_store_bank(kind, (const RrResNodeView *)(uintptr_t)node_addr);
        return 1; /* should_free = 1: EE can free the ResNode */
    }
    if (kind == 5) {
        rr_audio_parse_cmd_buffer((const uint8_t *)(uintptr_t)node_addr, aligned_size);
        AUDIO_IOP_READY = 1;
        AUDIO_XFER_IN_FLIGHT = 0;
        AUDIO_XFER_DONE = 1;
        return 0;
    }
    return 1;
}

/* --- Host mixer & stats (called from rr::platform::Audio / tests/rr_game.cpp) --- */

void rr_audio_mix(float *out_stereo, uint32_t frame_count, uint32_t sample_rate) {
    memset(out_stereo, 0, frame_count * 2u * sizeof(float));
    double rate_scale = (sample_rate > 0) ? (48000.0 / (double)sample_rate) : 1.0;
    voice_lock();
    for (int v = 0; v < RR_MAX_VOICES; ++v) {
        RrAudioVoice *vo = &g_voices[v];
        if (!vo->active || !vo->pcm) continue;
        double step = vo->step * rate_scale;
        for (uint32_t i = 0; i < frame_count; ++i) {
            uint32_t idx = (uint32_t)vo->pos;
            if (idx >= vo->num_samples) {
                vo->active = 0;
                break;
            }
            float s = (float)vo->pcm[idx] * (1.0f / 32768.0f);
            out_stereo[i * 2 + 0] += s * vo->gain_l;
            out_stereo[i * 2 + 1] += s * vo->gain_r;
            vo->pos += step;
        }
    }
    voice_unlock();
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
