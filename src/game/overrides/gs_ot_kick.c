/* Override of func_0012C370 gs_ot_kick: instead of poking the VIF1 DMA registers, finalize the frame's layers and walk
 * the kick chain (4 CALL tags -> layer lists of NEXT/REF/RET tags, then END) in host memory. This is the entry of the
 * GS backend: for now it only counts tags/quadwords (rr_gs_stats) so progress is measurable; later it will feed VIF1/GIF
 * decoding. Identity arena: DMA addresses are real pointers. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

extern void gs_ot_finalize_frame(void);
typedef struct { uint32_t layers, kick_tags, current; int32_t layer, layer_offset, frame; } RrOtHead;
extern RrOtHead *g_gs_ot;

unsigned long long rr_gs_kicks, rr_gs_tags, rr_gs_refs, rr_gs_qwords;


/* ---- VIF1 / GIF decode (statistics only for now) ---- */
unsigned long long rr_vif_cmds[128], rr_vif_unpack_qw, rr_gif_tags[4], rr_gif_prims[8], rr_gif_ad_regs[256], rr_gif_images, rr_vif_bad;

static void gif_parse(const uint32_t *p, uint32_t qw) {
    while (qw) {
        uint64_t lo = ((const uint64_t *)p)[0];
        uint32_t nloop = lo & 0x7FFF, flg = (lo >> 58) & 3, nreg = (lo >> 60) & 15;
        if (!nreg) nreg = 16;
        rr_gif_tags[flg]++;
        if (lo & (1ull << 46) /*PRE*/) rr_gif_prims[(lo >> 47) & 7]++;
        p += 4; qw--;
        uint32_t n = 0;
        if (flg == 0) n = nloop * nreg;
        else if (flg == 1) n = (nloop * nreg + 1) / 2;
        else { n = nloop; rr_gif_images++; }
        if (n > qw) { rr_vif_bad++; return; }
        if (flg == 0) {
            uint64_t regs = ((const uint64_t *)(p - 4))[1];
            for (uint32_t i = 0; i < nloop; i++)
                for (uint32_t r = 0; r < nreg; r++)
                    if (((regs >> (4 * r)) & 15) == 0xE) rr_gif_ad_regs[((const uint8_t *)p)[(i * nreg + r) * 16 + 8]]++;
        }
        p += n * 4; qw -= n;
    }
}

/* Host copy of VU1 micro memory (16 KB = 2048 x 64-bit) filled by VIF MPG. */
uint32_t rr_vu1_micro[4096]; unsigned long long rr_vu1_mpg_words, rr_vu1_mpg_blocks;

static void vif_parse_w(const uint32_t *p, uint32_t words) {
    const uint32_t *end = p + words;
    while (p < end) {
        uint32_t w = *p++, cmd = (w >> 24) & 0x7F, num = (w >> 16) & 0xFF, imm = w & 0xFFFF;
        rr_vif_cmds[cmd]++;
        if (cmd == 0x50 || cmd == 0x51) {
            uint32_t n = imm ? imm : 65536;
            if ((uintptr_t)p & 15) p = (const uint32_t *)(((uintptr_t)p + 15) & ~15u);
            if (p + n * 4 > end) { rr_vif_bad++; return; }
            gif_parse(p, n); p += n * 4;
        } else if (cmd >= 0x60) {
            static const uint8_t bits[16] = {32, 16, 8, 4, 32 * 2, 16 * 2, 8 * 2, 16, 32 * 3, 16 * 3, 8 * 3, 16, 32 * 4, 16 * 4, 8 * 4, 16};
            uint32_t b = bits[cmd & 15], cnt = num ? num : 256;
            uint32_t words = (cnt * b + 31) / 32;
            rr_vif_unpack_qw += cnt;
            p += words;
        } else if (cmd == 0x4A) {
            uint32_t n = (num ? num : 256) * 2, dst = imm * 2;   /* imm = dest in 64-bit instr units */
            if (p + n > end) { rr_vif_bad++; return; }
            for (uint32_t i = 0; i < n; i++) rr_vu1_micro[(dst + i) & 4095] = p[i];
            rr_vu1_mpg_words += n; rr_vu1_mpg_blocks++; p += n;
        }
        else if (cmd == 0x20) p += 1;                       /* STMASK */
        else if (cmd == 0x30 || cmd == 0x31) p += 4;        /* STROW / STCOL */
    }
}

static void vif_parse(const uint32_t *p, uint32_t qw) { vif_parse_w(p, qw * 4); }
/* Chain tag with inline data (CNT/NEXT/CALL/END): TTE VIF codes in tag words 2-3, then qwc quadwords right after the tag. */
static void tag_payload(const uint32_t *t, uint32_t qwc) { vif_parse_w(t + 2, 2 + qwc * 4); }

void rr_vif_walk(uint32_t tadr) {
    uint32_t ret[8]; int sp = 0, guard = 0;
    for (;;) {
        if (tadr < 0x10000u || (tadr & 0xF) || ++guard > 2000000) return;
        const uint32_t *t = (const uint32_t *)(uintptr_t)tadr;
        uint32_t id = (t[0] >> 28) & 7, qwc = t[0] & 0xFFFF, addr = t[1];
        rr_gs_tags++;
        switch (id) {
        case 3: rr_gs_refs++; rr_gs_qwords += qwc; if (addr >= 0x10000u && qwc) vif_parse((const uint32_t *)(uintptr_t)addr, qwc); tadr += 16; break;          /* REF: data at addr */
        case 2: rr_gs_qwords += qwc; tag_payload(t, qwc); tadr = addr; break;                        /* NEXT */
        case 5: if (sp < 8) ret[sp++] = tadr + 16 + qwc * 16; rr_gs_qwords += qwc; tag_payload(t, qwc); tadr = addr; break; /* CALL */
        case 6: if (!sp) return; tadr = ret[--sp]; break;                       /* RET */
        case 7: tag_payload(t, qwc); return;                                                          /* END */
        default: tag_payload(t, qwc); tadr += 16 + qwc * 16; break;                                   /* CNT etc. */
        }
    }
}

void gs_ot_kick(void) {
    gs_ot_finalize_frame();
    if (!g_gs_ot) return;
    rr_gs_kicks++;
    rr_vif_walk(g_gs_ot->kick_tags + (uint32_t)g_gs_ot->frame * 0x50u);
    if (getenv("RR_GS_TRACE") && (rr_gs_kicks % 600) == 1) {
        fprintf(stderr, "[vif] MSCAL=%llu MSCNT=%llu DIRECT=%llu UNPACK_qw=%llu MPG=%llu bad=%llu | gif PACKED=%llu REGLIST=%llu IMAGE=%llu prims:",
                rr_vif_cmds[0x14], rr_vif_cmds[0x17], rr_vif_cmds[0x50] + rr_vif_cmds[0x51], rr_vif_unpack_qw, rr_vif_cmds[0x4A],
                rr_vif_bad, rr_gif_tags[0], rr_gif_tags[1], rr_gif_tags[2] + rr_gif_tags[3]);
        for (int i = 0; i < 8; i++) fprintf(stderr, " %llu", rr_gif_prims[i]);
        fprintf(stderr, "\n[vif] A+D regs:");
        for (int i = 0; i < 256; i++) if (rr_gif_ad_regs[i]) fprintf(stderr, " %02x=%llu", i, rr_gif_ad_regs[i]);
        fprintf(stderr, "\n[gs] kicks=%llu tags=%llu refs=%llu qwords=%llu\n",rr_gs_kicks, rr_gs_tags, rr_gs_refs, rr_gs_qwords);
    }
}
