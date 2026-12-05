/* Host stand-ins for PS2 functions that exist in the retail ELF but have no decompiled source, so no host symbol.
 * Their PS2 address appears as data (callback pointers); register a host function at that address. */
extern void rr_fn_register_ps2(unsigned addr, void *fn);

/* 0x001C0440: fx mesh-grid per-frame callback (set by fx_mesh_grid_sys_init). Cosmetic effect: no-op for now. */
static void fx_mesh_grid_callback_001C0440(void) {}

__attribute__((constructor)) static void rr_missing_functions_init(void) {
    rr_fn_register_ps2(0x001C0440u, (void *)fx_mesh_grid_callback_001C0440);
}
