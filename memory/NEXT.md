# NEXT â€” Resume Point (read this first, every session)

> Update this file at the end of every work session. Keep it short: it is the "where was I" pointer.
> Full plan: `docs/MIGRATION_PLAN.md`. Checklist: `memory/progress.md`. History: `memory/journal.md`. Lessons: `memory/lessons.md`.

## Current phase
**M3 — Physics, track, drivable car (fast path)** — `rr_compat` foundation done; first game code port next.

## Last step
- Whole legacy library links and runs: `tools/gen_link_support.py build-ninja/librr_game_legacy.a src/game/generated` writes `legacy_absyms.s` (every `D_XXXXXXXX` = absolute symbol at 0xXXXXXXXX, valid because rr_compat identity-maps it) and `legacy_stubs.c` (strong stubs for 201 unported functions; each logs once via `rr_stub_hit`). Regenerate after changing `src/game/legacy_sources.txt` or adding real implementations (stubs for now-defined functions disappear). CMake: object lib `rr_legacy_support`, `RR_LEGACY_LINK_OPTIONS` (image base 0x10000000, no ASLR, HEVA) — every exe linking the legacy code must add them. Verified: `rr_legacy_tests` reads `D_001E12A0` == 0x12 from the retail ELF data.
- Prep rules added (tools/legacy_common.py): `register T x __asm__("$r")` -> `T x`, raw `.word` di/ei/sync asm removed, `mfc0` -> `x = 0;`. 472/~530 files compile.
- GOTCHAS: Windows exe linked with `--disable-high-entropy-va` fills the low address range (arena reserve fails, err 487) — keep HEVA. Any scratch g++ link must use `-static-libstdc++ -static-libgcc` (Git's old libstdc++ DLL in PATH segfaults).

## Next step
1. Build a `--legacy-boot` experiment executable: arena_init + load ELF + call real init functions in order (`game_main` chain per `memory/lessons.md`: `engine_init` ...) and watch which stubs are hit (`rr_stub_report`). Replace/implement the first blocking ones natively (heap is real decomp code now; `heap_sys_alloc` -> arena malloc; gs/render/audio -> no-ops or native).
2. Race slice target: instead of full boot, call the physics/track/car update on a hand-initialised scene: needs track data (`gmd ` Trck/Grid*) and `track_query_ground`. Study `ps2-decomp/src/game/track` entry points and what globals they read (use the D_ list).
3. Oracle comparison with `ps2-decomp/tools/difftest.py` vectors (TOOLS_OVERVIEW.md). Skipped files: see `src/game/legacy_sources.txt.skipped`.

## Open questions / blockers
- None.

## Decisions already taken (do not re-litigate without the user)
- Graphics/window/input: Raylib (only inside `src/platform/raylib/`). Audio: miniaudio. Video/FMV: FFmpeg (`libavcodec`+`libswscale`) behind `media.h`.
- `src/game/` may use the `rr_compat.h` arena transition layer (Strangler Fig; implemented as an identity-mapped arena, see 2026-12-05 refinement); `src/platform/` and `src/engine/` are 100% native.
- Fast path to playable: M0 -> M1 -> M3 (`--quick-race` into `SE1.TRK`) before M2.
