/* Host replacements for the EE kernel heap calls behind newlib's malloc: sbrk (func_001099F8) and EndOfHeap (syscall).
 *
 * The 32-bit build runs the game's own newlib malloc/free (ps2-decomp/src/sdk/libc: _malloc_r, _free_r,
 * malloc_extend_top, _malloc_trim_r; heap_sys_alloc reaches them through the malloc -> rr_arena_malloc rename in
 * tools/legacy_common.py). Its state (bins at D_001DC368, sbrk_base D_001DC780, ...) and the break D_001DBF64 live in
 * the identity-mapped arena at the PS2 addresses, so every heap_sys_alloc block, the game heap arena
 * (heap_reserve_arena) and everything carved from it land at the same addresses as on the PS2: native and PCSX2 RAM
 * dumps compare word for word (tools/memdiff).
 *
 * Heap limit = what the PS2 kernel reports for the running ELF:
 *   retail SLUS_201.74: SetupHeap(0x0024B010, -1) -> heap ends where the 64 KB main-thread stack starts (0x01FF0000)
 *   debug sandbox mod: inject_mod.py caps SetupHeap at (0x01F30000 - start) & ~0xFFFF -> ends at 0x01F2B010, which
 *                      shrinks heap_reserve_arena's request (it retries 0x1000 smaller until malloc succeeds)
 * RR_HEAP_END=0x... overrides it. The native host stack/heap never use [0x0024B010, 0x02000000) in the 32-bit build. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32) && !defined(_WIN64)

#define BRK (*(volatile uint32_t *)0x001DBF64u) /* D_001DBF64: current break, initialised by the ELF to _end */
#define IMPURE_PTR (*(volatile uint32_t *)0x001DC34Cu) /* _impure_ptr: libc_get_reent() returns it, errno at +0 */

static uint32_t g_end_of_heap;

static int mod_has_sandbox(const char *e) {
    char buf[128];
    if (!e) return 0;
    snprintf(buf, sizeof buf, "%s", e);
    for (char *tok = strtok(buf, ","); tok; tok = strtok(NULL, ","))
        if (strcmp(tok, "sandbox") == 0 || strcmp(tok, "debug_sandbox") == 0) return 1;
    return 0;
}

uint32_t rr_ps2_heap_end(void) {
    if (!g_end_of_heap) {
        const char *e = getenv("RR_HEAP_END");
        if (e && *e) g_end_of_heap = (uint32_t)strtoul(e, NULL, 0);
        else if (mod_has_sandbox(getenv("RR_MOD"))) {
            const uint32_t start = 0x0024B010u;
            g_end_of_heap = start + ((0x01F30000u - start) & ~0xFFFFu);
        } else
            g_end_of_heap = 0x01FF0000u;
        fprintf(stderr, "[heap] EE heap 0x%08X..0x%08X (newlib malloc on the PS2 break)\n", BRK, g_end_of_heap);
    }
    return g_end_of_heap;
}

uint32_t EndOfHeap(void) { return rr_ps2_heap_end(); }

/* sbrk.c without the DI/EI interrupt bracket (no interrupts on the host). */
void *sbrk(int32_t increment) {
    const uint32_t old_brk = BRK;
    const uint32_t new_brk = old_brk + (uint32_t)increment;
    if (rr_ps2_heap_end() < new_brk) {
        *(volatile int32_t *)(uintptr_t)IMPURE_PTR = 12; /* *libc_get_reent() = ENOMEM, as sbrk.c */
        return (void *)-1;
    }
    BRK = new_brk;
    return (void *)(uintptr_t)old_brk;
}

#endif
