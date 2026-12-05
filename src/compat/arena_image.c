/* The PS2 RAM window as part of the executable image (32-bit builds only).
 *
 * The 32-bit executable is linked at image base 0x00100000 with this object FIRST and every other section merged
 * into `.arena`, so the kernel maps the image over [0x00100000, 0x02000000) before any user code (and before the
 * Windows heap manager reserves memory there). The 31 MB array below is the zero-filled PS2 RAM from 0x00101000;
 * the program's own code/data follow at 0x02000000. See CMakeLists.txt (RR_ARENA_LINK_OPTIONS).
 *
 * Flags "bxrw": the merged section also holds the executable's code, so it must stay executable and writable.
 */
#if defined(_WIN32) && !defined(_WIN64)
__asm__(".section .arena,\"bxrw\"\n"
        ".globl _rr_arena_image\n"
        "_rr_arena_image:\n"
        ".space 0x1EFF000\n"
        ".text\n");
#endif
