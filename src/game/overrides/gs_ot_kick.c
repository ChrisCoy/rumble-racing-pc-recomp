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

static void walk(uint32_t tadr) {
    uint32_t ret[8]; int sp = 0, guard = 0;
    for (;;) {
        if (tadr < 0x10000u || (tadr & 0xF) || ++guard > 2000000) return;
        const uint32_t *t = (const uint32_t *)(uintptr_t)tadr;
        uint32_t id = (t[0] >> 28) & 7, qwc = t[0] & 0xFFFF, addr = t[1];
        rr_gs_tags++;
        switch (id) {
        case 3: rr_gs_refs++; rr_gs_qwords += qwc; tadr += 16; break;          /* REF: data at addr */
        case 2: rr_gs_qwords += qwc; tadr = addr; break;                        /* NEXT */
        case 5: if (sp < 8) ret[sp++] = tadr + 16; rr_gs_qwords += qwc; tadr = addr; break; /* CALL */
        case 6: if (!sp) return; tadr = ret[--sp]; break;                       /* RET */
        case 7: return;                                                          /* END */
        default: tadr += 16 + qwc * 16; break;                                   /* CNT etc. */
        }
    }
}

void gs_ot_kick(void) {
    gs_ot_finalize_frame();
    if (!g_gs_ot) return;
    rr_gs_kicks++;
    walk(g_gs_ot->kick_tags + (uint32_t)g_gs_ot->frame * 0x50u);
    if (getenv("RR_GS_TRACE") && (rr_gs_kicks % 600) == 1)
        fprintf(stderr, "[gs] kicks=%llu tags=%llu refs=%llu qwords=%llu\n", rr_gs_kicks, rr_gs_tags, rr_gs_refs, rr_gs_qwords);
}
