/* @orig func_001C15B0 0x001C15B0 */
#include "ps2types.h"
extern void rr_spr_dma_kick(void);

struct Unk001C15B0 {
    u32 unk00;
    u32 unk04;
    u32 unk08;
    u32 unk0C;
    u32 unk10;
};

/* Initializes fields at offsets 0x04..0x10 of the given struct. */
void spr_vif_reset_cursor_c(struct Unk001C15B0 *obj) {
    obj->unk04 = 1;
    obj->unk08 = 0;
    obj->unk0C = 1;
    obj->unk10 = 0;
}
