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

/* Override of vu1_init_all (0x001B9BC0): the original = upload + double-buffer setup + MMIO pokes at 0x1100Cxxx
 * (VU1 data-mem init, no host meaning). Only the microcode capture is needed for now. */
extern void vu1_init_double_buffer(void);
void vu1_init_all(void) { vu1_upload_microcode(); vu1_init_double_buffer(); }
