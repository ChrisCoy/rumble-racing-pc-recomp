/* Host stand-ins for PS2 functions that exist in the retail ELF but have no decompiled source, so no host symbol.
 * Their PS2 address appears as data (callback pointers); register a host function at that address. */
extern void rr_fn_register_ps2(unsigned addr, void *fn);

/* 0x001C0440: fx mesh-grid per-frame callback (set by fx_mesh_grid_sys_init). Cosmetic effect: no-op for now. */
static void fx_mesh_grid_callback_001C0440(void) {}

/* 0x001C1560: byte-identical to spr_vif_set_gif_eop (func_001C0EE0): sets the EOP bit of D_001ED950->gif_tag_ptr when work is pending.
 * It is slot [2] of the colour-strip vtable D_001ED910 that spr_vif_flush calls. */
extern void spr_vif_set_gif_eop(void);

__attribute__((constructor)) static void rr_missing_functions_init(void) {
    rr_fn_register_ps2(0x001C0440u, (void *)fx_mesh_grid_callback_001C0440);
    rr_fn_register_ps2(0x001C1560u, (void *)spr_vif_set_gif_eop);
}
