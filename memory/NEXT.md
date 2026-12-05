# NEXT â€” Resume Point (read this first, every session)

> Update this file at the end of every work session. Keep it short: it is the "where was I" pointer.
> Full plan: `docs/MIGRATION_PLAN.md`. Checklist: `memory/progress.md`. History: `memory/journal.md`. Lessons: `memory/lessons.md`.

## Current phase
**M3 — Physics, track, drivable car (fast path)** — `rr_compat` foundation done; first game code port next.

## Last step
- Legacy pipeline (all committed under `tools/` + CMake): `gen_host_shim.py` (host ps2types.h), `gen_host_headers.py` (patches ps2-decomp/include: pointer & function-pointer struct members -> `u32`, keeps PS2 layout so `_Static_assert`s pass), `legacy_common.py::prep` (strips `__asm__("$reg")` pins, file-scope `register` -> `static`), `legacy_prep.py` (writes prepped copies to `${build}/legacy_src`), `probe_legacy.py` (compiles+assembles each file; writes `src/game/legacy_sources.txt` + `.skipped`). Regenerate list: `python tools/probe_legacy.py build-ninja/host_shim/inc src/game/legacy_sources.txt <dirs...>` (needs `build-ninja/host_shim/inc` from a configure).
- 469 files build as `rr_game_legacy`; tests (6/6) pass incl. native physics step.
- GOTCHA: this harness mangles backslashes in heredoc python (
 -> newline): write code files with the Write/Edit tools, never via python-in-heredoc strings containing escapes.

## Next step
1. Try to LINK something bigger: a test that references track/car/camera entry points and see unresolved externals (`D_XXXXXXXX` data symbols, `func_XXXXXXXX`, SDK/IOP/hardware functions). Decide the D_ strategy: extend `legacy_common.prep` to rewrite `extern T D_XXXXXXXX;` / `extern T D_XXXXXXXX[];` into fixed-address accessor macros (needs the type from the extern line), and `func_XXXXXXXX` externs to the named C function or a stub list (`src/game/stubs.c`).
2. Typed-pointer breakage in the 13 skipped actor files / pointer-assign files: add `RR_P(T,x)` casts via prep rules or hand overrides in `src/game/overrides/`.
3. Oracle comparison: read `ps2-decomp/docs/TOOLS_OVERVIEW.md` + `tools/difftest.py` for PS2 reference vectors; compare native physics/track queries.
4. Track data into arena: `gmd ` chunk (Trck/Suni/Visi/Curv/Grid*), arena heap (replace heap_alloc), then `--quick-race`.

## Open questions / blockers
- None.

## Decisions already taken (do not re-litigate without the user)
- Graphics/window/input: Raylib (only inside `src/platform/raylib/`). Audio: miniaudio. Video/FMV: FFmpeg (`libavcodec`+`libswscale`) behind `media.h`.
- `src/game/` may use the `rr_compat.h` arena transition layer (Strangler Fig; implemented as an identity-mapped arena, see 2026-12-05 refinement); `src/platform/` and `src/engine/` are 100% native.
- Fast path to playable: M0 -> M1 -> M3 (`--quick-race` into `SE1.TRK`) before M2.
