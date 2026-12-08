/* Override of vu1_upload_microcode (0x001B9AE0): the original starts a VIF1 chain DMA of the microcode at D_001D8730.
 * Host version walks that chain with the VIF decoder, which loads MPG blocks into rr_vu1_micro. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
extern unsigned char D_001D8730[];
extern void rr_vif_walk(uint32_t tadr);
extern uint32_t rr_vu1_micro[4096];
extern unsigned long long rr_vu1_mpg_words, rr_vu1_mpg_blocks;

void vu1_upload_microcode(void) {
    if (getenv("RR_GS_TRACE")) { const uint32_t *w = (const uint32_t *)D_001D8730; fprintf(stderr, "[vu1] chain@%p:", (void *)w); for (int k = 0; k < 16; k++) fprintf(stderr, " %08x", w[k]); fputc(10, stderr); }
    rr_vif_walk((uint32_t)(uintptr_t)D_001D8730);
    if (getenv("RR_GS_TRACE")) {
        uint32_t nz = 0; for (int i = 0; i < 4096; i++) nz += rr_vu1_micro[i] != 0;
        fprintf(stderr, "[vu1] microcode upload: %llu MPG blocks, %llu words, %u nonzero\n", rr_vu1_mpg_blocks, rr_vu1_mpg_words, nz);
    }
}

/* Override of vu1_init_all (0x001B9BC0): upload microcode, set up double-buffer, and initialize
 * the 3 VU1 DMEM quadwords written via 0x1100C450 (DMEM[69]), 0x1100C5E0 (DMEM[94]), and
 * 0x1100C7A0 (DMEM[122]) — the two triangle-fan GIFTAG headers used by the VU1 3D frustum clipper
 * (XGKICK vi7 where vi7=69/94) and the (128,128,128,128) lighting constant. */
extern void vu1_init_double_buffer(void);
extern uint32_t rr_vu1_data[4096];
void vu1_init_all(void) {
    vu1_upload_microcode();
    vu1_init_double_buffer();
    static const uint32_t clip_giftag[4] = { 0x00008004u, 0x300EC000u, 0x00000412u, 0u };
    for (int i = 0; i < 4; i++) {
        rr_vu1_data[69 * 4 + i] = clip_giftag[i];
        rr_vu1_data[94 * 4 + i] = clip_giftag[i];
        rr_vu1_data[122 * 4 + i] = 0x43000000u;
    }
}
