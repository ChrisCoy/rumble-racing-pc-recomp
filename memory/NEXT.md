# NEXT (updated 2026-12-05)

**Phase:** M3 (race sim on legacy decomp). **Build target is now 32-bit** (user approved: "we can use a 32 bits compiler").

## State
- Toolchain: llvm-mingw i686 at `D:\projetos\toolchains\llvm-mingw-*-ucrt-x86_64`; configure with
  `cmake -S . -B build-32 -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-i686-llvm-mingw.cmake`.
- 32-bit arena = the exe image: `src/compat/arena_image.c` (first object) + `RR_ARENA_LINK_OPTIONS` (image-base 0x100000, no ASLR,
  all sections merged into `.arena` flagged "bxrw"). Kernel maps [0x100000,0x2000000) before the heap manager can take it.
- 32-bit prep (`prep(text, mode32=True)`) only handles reg pins/raw asm/malloc; original headers + `ps2types.h` shim (`gen_host_shim.py ... 32`).
  787 files compile (vs 751 w/ heavy codemods in 64-bit). Generated link support: `src/game/generated32/` (RR_NM=llvm-nm RR_SYM_PREFIX=_).
- All 8 ctests pass in build-32 incl. rr_legacy_track (121 actors, 120 frames, 177 ground queries).
- PS2 code addresses in data: `install_ps2_trampolines()` writes `jmp rel32` at each known function's PS2 address (arena exec).
- 64-bit path (build-ninja, generated/, legacy_sources.txt) still exists; decide later whether to delete it.

## Next
1. Regenerate legacy_sources32 skips: remaining ~30 need VU0 asm (lqc2/sqc2/pcpyud) or '=f' asm constraints -> C equivalents (see memory inline-asm lessons).
2. M3: spawn player car at SE1 start grid, step physics (`phys_body_*`), camera, `--quick-race`; compare vs `ps2-decomp/tools/difftest.py`.
3. Verify trampolines actually hit (legacy fn-pointer call through raw PS2 address).
4. Raylib window run in 32-bit (rumble_racing_pc.exe) with arena link options if it needs the arena.
