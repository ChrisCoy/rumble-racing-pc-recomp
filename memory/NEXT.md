# NEXT â€” Resume Point (read this first, every session)

> Update this file at the end of every work session. Keep it short: it is the "where was I" pointer.
> Full plan: `docs/MIGRATION_PLAN.md`. Checklist: `memory/progress.md`. History: `memory/journal.md`. Lessons: `memory/lessons.md`.

## Current phase
**M3 — Physics, track, drivable car (fast path)** — `rr_compat` foundation done; first game code port next.

## Last step
- `include/rr/compat/rr_compat.h` + `src/compat/rr_compat.cpp` (lib `rr_compat`), `tests/test_compat.cpp`: identity-mapped arena at `[0x00100000,0x02000000)` (VirtualAlloc/mmap fixed), `arena_load_elf(SLUS_201.74)` (entry 0x100008, image 0x100000..0x24b000), snapshot/restore, `rr_fn_register/get/id` callback table.
- DESIGN REFINEMENT (flag to user): plan said "offset arena"; implemented identity mapping (offset base 0) — legacy u32 pointers are valid host pointers, decomp raw-offset code compiles unchanged. Documented in docs/MIGRATION_PLAN.md 3.1.
- Experiment: with the generated host `ps2types.h` (`tools/gen_host_shim.py <ps2-decomp/include/ps2types.h> <out>/ps2types.h`), 54/72 `ps2-decomp/src/game/physics/*.c` pass `gcc -std=gnu11 -fsyntax-only -DPS2_FULL_BUILD -I<shim> -Ips2-decomp/include`. Failures: (a) `_Static_assert` on structs with pointer fields (PhysBody: `PhysBoxBounds *bounds` union at +0x30) -> hand-port/override; (b) `register f32 __res_f24 __asm__("$f24")` register-pinning hacks (strip via macro/sed on host).

## Next step
1. Add CMake integration: configure-time `execute_process(gen_host_shim.py)` into `${CMAKE_BINARY_DIR}/host_shim`, target `rr_game_legacy` (C, gnu11, `-DPS2_FULL_BUILD -w -I host_shim -I ps2-decomp/include`) compiling the compile-clean subset of `ps2-decomp/src/game/physics` (+ engine/math) straight from the submodule (overlay overrides in `src/game/overrides/`); handle `extern D_XXXXXXXX` (fixed-address accessor macros generated per file, or ld `--defsym` with low image base) and `register __res_fNN` pins.
2. First oracle-style test: run `phys_body_step_velocity` etc. on arena memory vs expected (difftest vectors in `ps2-decomp/ps2tr`/`tools/difftest.py`; read `ps2-decomp/docs/TOOLS_OVERVIEW.md`).
3. Then game/track (+ `gmd ` Trck/Grid* data), game/car, camera, `--quick-race`. M1 leftovers (other VIF layouts, car wheels trees) can wait.

## Open questions / blockers
- None.

## Decisions already taken (do not re-litigate without the user)
- Graphics/window/input: Raylib (only inside `src/platform/raylib/`). Audio: miniaudio. Video/FMV: FFmpeg (`libavcodec`+`libswscale`) behind `media.h`.
- `src/game/` may use the `rr_compat.h` arena transition layer (Strangler Fig; implemented as an identity-mapped arena, see 2026-12-05 refinement); `src/platform/` and `src/engine/` are 100% native.
- Fast path to playable: M0 -> M1 -> M3 (`--quick-race` into `SE1.TRK`) before M2.
