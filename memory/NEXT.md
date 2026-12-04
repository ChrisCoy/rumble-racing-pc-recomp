# NEXT — Resume Point (read this first, every session)

> Update this file at the end of every work session. Keep it short: it is the "where was I" pointer.
> Full plan: `docs/MIGRATION_PLAN.md`. Checklist: `memory/progress.md`. History: `memory/journal.md`. Lessons: `memory/lessons.md`.

## Current phase
**M0 — Platform Foundation (Raylib + miniaudio + CMake)** — not started (planning done).

## Last step
- Migration plan written, translated to English, committed (`docs/MIGRATION_PLAN.md`).
- Skill `pc-port-workflow` updated with Strangler Fig transition layer + boot/memory protocol.

## Next step
1. Add Raylib (CMake `FetchContent`, option `RR_VIDEO_BACKEND=RAYLIB`) and `third_party/miniaudio/miniaudio.h`.
2. Expand `include/rr/platform/{video,audio,input,fs,media,time}.h` per plan Section 2.3 (opaque handles, no third-party types).
3. Implement `src/platform/raylib/`, `src/platform/miniaudio/`, `src/platform/common/`; keep `ctest` green.

## Open questions / blockers
- None.

## Decisions already taken (do not re-litigate without the user)
- Graphics/window/input: Raylib (only inside `src/platform/raylib/`). Audio: miniaudio. Video/FMV: FFmpeg (`libavcodec`+`libswscale`) behind `media.h`.
- `src/game/` may use the `rr_compat.h` arena transition layer (Strangler Fig); `src/platform/` and `src/engine/` are 100% native.
- Fast path to playable: M0 -> M1 -> M3 (`--quick-race` into `SE1.TRK`) before M2.
