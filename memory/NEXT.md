# NEXT â€” Resume Point (read this first, every session)

> Update this file at the end of every work session. Keep it short: it is the "where was I" pointer.
> Full plan: `docs/MIGRATION_PLAN.md`. Checklist: `memory/progress.md`. History: `memory/journal.md`. Lessons: `memory/lessons.md`.

## Current phase
**M3 — Physics, track, drivable car (fast path)** — legacy code builds and boots natively; next: drive real game code on a race scene.

## Last step
- Legacy set grew to 781 files (adds engine/resource, texture, scene, renderer, prim, gs, vu, stream, game/main, script, decal, shadow). New infra: `rr_compat` maps PS2 hardware windows as plain zeroed memory (0x10000000 MMIO, 0x11000000 VU mem, 0x12000000 GS regs, 0x70000000 scratchpad) so MMIO pokes don't crash; legacy exe image base moved to 0x40000000. Header patcher drops the blanket `sizeof(void*)==4` asserts; `fix_ptr_globals` now handles ANY `extern T *name;` (readable names too, e.g. g_gs_ot). gen_link_support resolves `$gp` aliases incl. negative `D_FFFFxxxx` (gp-(0x10000-xxxx)) and readable names.
- Experiment driver `rr_legacy_exp` (tests/exp_legacy_race.cpp; real engine_init + game_mode_init(a0,a1)); crash tracing: configure a second build dir with `-DRR_LEGACY_TRACE=ON` (`build-trace`, NULL video/audio) and use scratchpad trace.sh/resolve.py idea: `-finstrument-functions` ring buffer + anchor address + `nm` => last functions entered. Result: game_mode_init(0,0) runs through heap_reset_ranges, vu*, gs_ot_init, then crashes in gs_ot_set_mode (rendering OT code) — not needed for the physics slice.
- Reminder: use ABSOLUTE RR_DISC_DIR when running ctest (cwd is the build dir).

## Next step
1. MINIMAL race init instead of game_mode_init: write the experiment to call only the logic subsystems in the order of game_mode_init (heap_reset_ranges, math_rand_sys_init, tex_table_init(14), res_list_init, track_sys_init, phys_pairs_init, actor_sys_init, script_vm_init, spawner/prop pool, cam_director_sys_init...), skipping GS/VU/OT/render/audio/fx inits; then build ResNodes in the arena from native-parsed SE1.TRK chunks (layout: node+0 data ptr, +0x1C tag, +0x20 param, +0x24 size, +0x28 reloc[3]; payload at node+0x40; link into pending list gp-0x1d20/-0x1d24; heap mode 1 for txf/Cpyr/Cact) and call `res_dispatch_chunks`; see which handlers run (stubs for audio/gs ones).
2. Then find the track query entry (`track_query_ground`) and call it with a car position from the SE1 start grid to prove track data works; then physics step with a body on the track.
3. Skipped-file triage via `src/game/legacy_sources.txt.skipped` (assign/typed-pointer members, Cnet/Csac/Cact handlers need `rr_fn` ids for handler fields).

## Open questions / blockers
- None.

## Decisions already taken (do not re-litigate without the user)
- Graphics/window/input: Raylib (only inside `src/platform/raylib/`). Audio: miniaudio. Video/FMV: FFmpeg (`libavcodec`+`libswscale`) behind `media.h`.
- `src/game/` may use the `rr_compat.h` arena transition layer (Strangler Fig; implemented as an identity-mapped arena, see 2026-12-05 refinement); `src/platform/` and `src/engine/` are 100% native.
- Fast path to playable: M0 -> M1 -> M3 (`--quick-race` into `SE1.TRK`) before M2.
