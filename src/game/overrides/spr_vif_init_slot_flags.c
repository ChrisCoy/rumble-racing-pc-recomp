/* @orig func_001C0F30 0x001C0F30 */
#include "ps2types.h"
extern void rr_spr_dma_kick(void);

struct SprVifSlotFlags {
    u32 pad_00;
    volatile u32 field_04;
    volatile u32 field_08;
    volatile u32 field_0c;
    volatile u32 field_10;
    volatile u32 field_14;
    volatile u32 field_18;
};

/**
 * Initializes the 6 volatile u32 fields at +0x04..+0x18 to alternating 1 and 0.
 *
 * @orig func_001C0F30
 */
void spr_vif_init_slot_flags(struct SprVifSlotFlags *obj)
{
    obj->field_04 = 1;
    obj->field_08 = 0;
    obj->field_0c = 1;
    obj->field_10 = 0;
    obj->field_14 = 1;
    obj->field_18 = 0;
}
