/* Host override of vu1_init_double_buffer (@orig func_001B9B30): the original sends a scratchpad VIF1 packet
 * (BASE=0x80, OFFSET=0x1C0). We apply it directly to the host VIF1 model. */
#include <stdint.h>
extern void rr_vif_set_double_buffer(uint32_t base, uint32_t off);
void vu1_init_double_buffer(void) { rr_vif_set_double_buffer(0x80, 0x1C0); }
