/* Host side of the scratchpad->main-memory DMA (channel 8, SPR_FROM) used by spr_vif_*.c.
 * The spr_vif_*.c files in this directory are copies of ps2-decomp/src/engine/graphics/gs/spr_vif_*.c where only the
 * "D8_CHCR = 0x100" start write became rr_spr_dma_kick(): a synchronous memcpy SADR(scratchpad) -> MADR. */
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
unsigned rr_spr_kicks;
void rr_spr_dma_kick(void) {
    uint32_t qwc = *(volatile uint32_t *)0x1000D020u & 0xFFFFu;
    uint32_t madr = *(volatile uint32_t *)0x1000D010u;
    uint32_t sadr = *(volatile uint32_t *)0x1000D080u;
    if (madr >= 0x20000000u && madr < 0x40000000u) madr &= 0x0FFFFFFFu;
    sadr = 0x70000000u | (sadr & 0x3FFFu);
    if (rr_spr_kicks++ < 6 && getenv("RR_GS_TRACE")) fprintf(stderr, "[spr] kick qwc=%u madr=%08x sadr=%08x\n", qwc, madr, sadr);
    if (qwc) memcpy((void *)(uintptr_t)madr, (void *)(uintptr_t)sadr, (size_t)qwc << 4);
    *(volatile uint32_t *)0x1000E010u |= 0x100u; /* channel 8 done: wait loops fall through */
    *(volatile uint32_t *)0x1000D000u = 0;
}
