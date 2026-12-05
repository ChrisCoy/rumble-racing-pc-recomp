# NEXT â€” Resume Point (read this first, every session)

> Update this file at the end of every work session. Keep it short: it is the "where was I" pointer.
> Full plan: `docs/MIGRATION_PLAN.md`. Checklist: `memory/progress.md`. History: `memory/journal.md`. Lessons: `memory/lessons.md`.

## Current phase
**M3 — Physics, track, drivable car (fast path)** — legacy code builds and boots natively; next: drive real game code on a race scene.

## Last step
- `tests/test_legacy_boot.cpp` (`rr_legacy_boot`, needs RR_DISC_DIR): arena + ELF + REAL `engine_init()` + game heap works; 7 unported funcs stubbed (replay_alloc_buffer, audio_init, pad_init, memcard_init, gs_display_init, cdrom/iop...). Trig tables use host sinf/atanf (PS2 libm may differ in last ulp -> check in oracle compare).
- Prep transforms now in `tools/legacy_common.py`: `fix_ptr_loads_stores` (paren-matching codemod of `*(T **)(x)`), `fix_ptr_globals` (extern pointer globals -> u32), malloc/free/libc_free -> `rr_arena_malloc/free` (arena heap [0x250000,0x1FF0000) in rr_compat), plus earlier asm/pin rules. 466/~530 files compile.
- gen_link_support: readable data names via `ps2-decomp/symbols/data_map.csv`; `D_0000XXXX` = gp-relative alias (gp+XXXX). Regenerate after any list/prep change: `python tools/gen_link_support.py build-ninja/librr_game_legacy.a src/game/generated`.
- KNOWN HAZARDS (not yet handled): (1) `(u32)&local` / stack addresses truncated on host (consider running game thread on an arena-resident stack); (2) pointer-typed *struct locals/statics* fine, but typed pointers inside u128/ps2_copy_qword blobs unchecked; (3) arena heap bookkeeping + file-scope statics are host-side, so arena_snapshot is incomplete.

## Next step
1. Pick the race-slice entry points: read `ps2-decomp/src/game/main/game_run_race_mode.c`, `race_*` and `track_*` to see what a minimal "load track + spawn car + step physics" needs (resource loading = `res_*` + our native chunk parser could feed `gmd `/obf chunks into the arena in the legacy layout). Probe `game/main`, `game/frontend` dirs too.
2. Make a `rr_legacy_race_experiment` that boots, loads SE1.TRK chunks into the arena (RES nodes in legacy layout: 0x34-byte ResNode + payload, `reloc` rebasing), calls `res_dispatch_chunks` (needs `res_loader_poll` fed from our parser) and watches stubs.
3. Oracle compare (difftest vectors) once a function with known PS2 results runs.

## Open questions / blockers
- None.

## Decisions already taken (do not re-litigate without the user)
- Graphics/window/input: Raylib (only inside `src/platform/raylib/`). Audio: miniaudio. Video/FMV: FFmpeg (`libavcodec`+`libswscale`) behind `media.h`.
- `src/game/` may use the `rr_compat.h` arena transition layer (Strangler Fig; implemented as an identity-mapped arena, see 2026-12-05 refinement); `src/platform/` and `src/engine/` are 100% native.
- Fast path to playable: M0 -> M1 -> M3 (`--quick-race` into `SE1.TRK`) before M2.
