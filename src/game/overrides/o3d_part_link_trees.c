/* Override of ps2-decomp/src/engine/graphics/scene/o3d_part_link_trees.c (func_00169D00).
 *
 * The original takes `u8 **obf_table` but its caller (o3d_parse_chunks) passes a `u32 obf_table[32]` on its stack:
 * the PS2 build gets a 4-byte stride from the 32-bit pointer type, the host build would use 8. It also reads
 * obf_table[-1] when an Obf id is -1 (then whatever sits on the stack, 0 on the PS2). Here the table is read as u32
 * and ids outside [0, 32) mean "no tree".
 */
#include "ps2types.h"

void o3d_part_link_trees(u8 *header, s32 unused, u32 *obf_table) {
    s32 i;
    u8 *cursor = header;
    (void)unused;
    for (i = 0; i < 4; i++) {
        s32 idx1 = *(s32 *)(cursor + 0x10);
        s32 idx2 = *(s32 *)(cursor + 0x20);
        u32 entry1 = (idx1 >= 0 && idx1 < 32) ? obf_table[idx1] : 0;
        u32 entry2 = (idx2 >= 0 && idx2 < 32) ? obf_table[idx2] : 0;
        *(u32 *)(cursor + 0x10) = entry1 ? *(u32 *)((u8 *)(uintptr_t)entry1 + 0xc) : 0;
        *(u32 *)(cursor + 0x20) = entry2 ? *(u32 *)((u8 *)(uintptr_t)entry2 + 0xc) : 0;
        cursor += 4;
    }
    {
        u32 offset = *(u32 *)(header + 0xc);
        if (offset != 0) {
            *(u32 *)(header + 0xc) = (u32)(uintptr_t)(header + offset + 0x10);
        }
    }
}
