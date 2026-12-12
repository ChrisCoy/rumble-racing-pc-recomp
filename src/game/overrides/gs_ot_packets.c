/* Host overrides of gs_ot_add_ref (func_0012C290), gs_ot_add_copy (func_0012C340) and gs_payload_copy (func_0012C640).
 * The decomp versions rely on MIPS register variables ($v0/$s0), the uncached alias (| 0x30000000) and DMA channel 8;
 * none of that exists on the host. Same data effect: link `qwc` quadwords into the current OT bin as a REF node. */
#include <stdint.h>
#include <string.h>

typedef struct { uint32_t layers, kick_tags, current; int32_t layer, layer_offset, frame; uint32_t payload_pool, payload_base; int32_t payload_offset; } RrOtMgr;
extern RrOtMgr *g_gs_ot;

void gs_ot_add_ref(uint32_t src, uint32_t qwc) {
    uint8_t *base = (uint8_t *)(uintptr_t)g_gs_ot->current;
    uint32_t *dst = *(uint32_t **)(base + 0x2B144);
    uint32_t **p_chain = *(uint32_t ***)(base + 0x2B114);
    uint32_t *p_flag = *(uint32_t **)(base + 0x2B118);
    uint32_t *tag = *p_chain;
    *(uint32_t **)(base + 0x2B144) = dst + 8;
    dst[0] = qwc | 0x30000000u; dst[1] = src; dst[2] = 0; dst[3] = 0;
    if (*p_flag == 1) tag += 4;
    dst[4] = tag[0]; dst[5] = tag[1]; dst[6] = tag[2]; dst[7] = tag[3];
    tag[0] = 0x20000000u; tag[1] = (uint32_t)(uintptr_t)dst; tag[2] = 0; tag[3] = 0;
    *p_chain = dst;
    *p_flag = 1;
}

uint32_t gs_payload_copy(uint32_t src, int32_t qwc) {
    uint32_t dst = g_gs_ot->payload_base + ((uint32_t)g_gs_ot->payload_offset << 4);
    memcpy((void *)(uintptr_t)dst, (const void *)(uintptr_t)src, (size_t)qwc << 4);
    g_gs_ot->payload_offset += qwc;
    return dst;
}

void gs_ot_add_copy(uint32_t src, uint32_t qwc) { gs_ot_add_ref(gs_payload_copy(src, (int32_t)qwc), qwc); }

/* gs_payload_cursor (func_0012C750): returns the uncached alias (| 0x30000000) of the write cursor like the original,
 * so game RAM that stores it (quad-batch base D_001F1B80) matches the PS2. The 32-bit image arena has no mirror
 * mapping: every dereferencing caller masks with 0xCFFFFFFF (spr_vif_* do so in the original; the quad-batch and
 * gfx_build_quad_batch_vif sites get it from tools/legacy_common.py fix_uncached_payload). */
uint32_t gs_payload_cursor(void) {
    return (g_gs_ot->payload_base + ((uint32_t)g_gs_ot->payload_offset << 4)) | 0x30000000u;
}
