/* @orig func_001C2550 0x001C2550 */
#include "ps2types.h"
extern void rr_spr_dma_kick(void);

typedef struct {
    u8 _pad0[0x14];
    s32 field_14;
    s32 field_18;
    u8 _pad1[0x10];
    u8 *field_2c;
} Obj_001C2550;

extern Obj_001C2550 *D_001ED950;

/* If either status field at offsets 0x14 or 0x18 is nonzero, set bit 7 of the byte at offset 1 of the buffer pointed to by offset 0x2c. */
void spr_vif_end_batch_c(void)
{
    Obj_001C2550 *obj = D_001ED950;
    u8 has_value;

    if (obj->field_14 != 0) {
        has_value = 1;
    } else {
        has_value = (obj->field_18 != 0) ? 1 : 0;
    }

    if (has_value != 0) {
        u8 *buf = obj->field_2c;
        u8 byte = buf[1];

        byte = (u8)(byte & 0x7F);
        byte = (u8)(byte | 0x80);
        buf[1] = byte;
    }
}
