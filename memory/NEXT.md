# NEXT — Resume Point (read this first, every session)

> Update this file at the end of every work session. Keep it short: it is the "where was I" pointer.
> Full plan: `docs/MIGRATION_PLAN.md`. Checklist: `memory/progress.md`. History: `memory/journal.md`. Lessons: `memory/lessons.md`.

## Current phase
**M0 — Platform Foundation** — mostly done; only the base shader + visual confirmation remain.

## Last step
- Raylib 5.5 (FetchContent, `RR_VIDEO_BACKEND=RAYLIB|NULL`), miniaudio 0.11.22 vendored (`RR_AUDIO_BACKEND=MINIAUDIO|NULL`).
- Headers `video/audio/input/fs/time.h` expanded (opaque handles, pimpl); backends in `src/platform/{raylib,miniaudio,null,common}/`.
- FS: PS2 path normalization, case-insensitive. `ctest` green; `rumble_racing_pc --platform-demo --demo-frames 120 --hidden` runs (cube, quad, RenderTarget, tone, input).
- Build dir used: `build-ninja` (old `build/` was configured with the VS generator).

## Next step
1. Visually confirm the demo (`build-ninja\rumble_racing_pc.exe --platform-demo`, no `--hidden`) at 1280x720@60 with the user/screenshot.
2. Base GLSL 330 shader (PS2 colour scale 128==1.0, alpha test, fog, blend modes) in `src/platform/raylib/` + `media.h` stub; tick M0 done.
3. Start M1: 4CC chunk dispatcher + `txf` decoder in `src/engine/` (needs `--disc-dir` with extracted retail files).

## Open questions / blockers
- None. (Need the user's extracted disc dir path for M1 asset work.)

## Decisions already taken (do not re-litigate without the user)
- Graphics/window/input: Raylib (only inside `src/platform/raylib/`). Audio: miniaudio. Video/FMV: FFmpeg (`libavcodec`+`libswscale`) behind `media.h`.
- `src/game/` may use the `rr_compat.h` arena transition layer (Strangler Fig); `src/platform/` and `src/engine/` are 100% native.
- Fast path to playable: M0 -> M1 -> M3 (`--quick-race` into `SE1.TRK`) before M2.
