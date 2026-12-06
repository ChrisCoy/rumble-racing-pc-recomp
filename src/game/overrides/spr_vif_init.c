/* @orig func_001C0770 0x001C0770 */
#include "ps2types.h"
extern void rr_spr_dma_kick(void);

typedef struct SprVifInitView {
    u8           _pad_00[0x1d];
    volatile u8  dma_busy;      /* 0x1D */
    u8           _pad_1e[2];
    volatile u32 dma_mem_addr;  /* 0x20 */
    volatile u32 dma_qwc_rem;   /* 0x24 */
} SprVifInitView;

extern SprVifInitView *D_001ED950;

/* Resets the scratchpad VIF DMA transfer state fields on D_001ED950. */
void spr_vif_init(void) {
    SprVifInitView *ctx = D_001ED950;
    ctx->dma_mem_addr = 0;
    ctx->dma_qwc_rem = 0;
    ctx->dma_busy = 0;
}
