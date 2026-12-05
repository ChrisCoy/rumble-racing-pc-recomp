# NEXT â€” Resume Point (read this first, every session)

> Update this file at the end of every work session. Keep it short: it is the "where was I" pointer.
> Full plan: `docs/MIGRATION_PLAN.md`. Checklist: `memory/progress.md`. History: `memory/journal.md`. Lessons: `memory/lessons.md`.

## Current phase
**M3 — Physics, track, drivable car (fast path)** — legacy code compiles (701 files) and the minimal race init + real `res_dispatch_chunks` run on SE1.TRK nodes natively; chasing host-pointer hazards one by one.

## Last step
- Experiment driver `rr_legacy_exp` (tests/exp_legacy_race.cpp): engine_init, heap_reset_ranges, math_rand, tex_table_init(14), res_list_init, gs_ot_init/render_init/render_item_pool_sys_init, track_sys_init, phys_pairs_init, actor_sys_init, script_vm_init; queues GLBLDATA `txf` slot 0 + all 300 SE1.TRK chunks as legacy ResNodes (layout in the file header), runs `res_dispatch_chunks`. Windows vectored fault handler prints rip + address; resolve with scratchpad `cycle.sh`/`resolve_fault.py` idea: `nm -n exe` + anchor `&engine_init`. Status: txf banks load (slots 0,1 set), both obf trees parse natively (`obf_parse_node` real), then crashes in `pool_pop` (freelist pool NULL) after stubs `obf_load_current_table`, `RR_HandleCtos`, `track_sample_node_height`.
- rr_compat: arena now backed by a shared section, with PS2 kernel mirrors at +0x20000000/+0x30000000 (game uses `ptr | 0x30000000`); MMIO windows as RAM; legacy exe image base 0x40000000.
- Prep transforms (tools/legacy_common.py): struct/union pointer members -> u32 (also for structs declared inside .c files, brace-stack aware), `*(T **)(x)` loads/stores (any #stars, volatile/const, call-like operands e.g. GP32(..)), pointer globals (any `extern T *name`, readable names, multi-level deref, `&NAME[i]`), `#define NAME (*(T **)(addr))` slot macros, function-scoped `T **p` -> `u32 *p` slot pointers (`p[i]`/`*p` 4-byte accesses) and address-taken pointer locals -> u32. Compile flags downgrade int<->pointer conversion errors (intentional zero-extend/truncate). Overrides in `src/game/overrides/` (tex_bank_load: no GS upload; o3d_part_link_trees: u32 table + OOB guard) are excluded from the probe via `src/game/legacy_exclude.txt` (which also excludes GS/VU/packet-building sources -> logging stubs).
- 4 tests green (7/7 ctest incl. mirrors test). Use ABSOLUTE RR_DISC_DIR with ctest.

## Next step
1. Keep chasing the dispatch faults: `pool_pop` NULL pool (find which `freelist_pool_create` init is skipped -> add to minimal init or fix), then Ctos/Cnet/Cact/o3d handlers; each fault = one hazard: usually (a) typed struct member access in skipped files (47 files fail with `->` on u32: consider a typed-member accessor macro scheme or hand overrides for the important ones: track_sample_node_height, obf_load_current_table (`with` undeclared = weird token), RR_HandleCtos/Csac/Cact/Cnet (handler fn-pointer fields -> rr_fn ids)), (b) `u8 **`/`T **` arrays (now handled), (c) host stack addresses `(u32)&local` (not yet handled).
2. Once dispatch completes: call `track_query_ground`-style functions with SE1 start positions; then physics step with a car body on the track; compare against ps2tr oracle where possible.
3. Skipped-file triage: `src/game/legacy_sources.txt.skipped` (reasons per file); regenerate list with the probe after prep changes (cycle: probe -> cmake -> build -> gen_link_support -> rebuild).

## Open questions / blockers
- None.

## Decisions already taken (do not re-litigate without the user)
- Graphics/window/input: Raylib (only inside `src/platform/raylib/`). Audio: miniaudio. Video/FMV: FFmpeg (`libavcodec`+`libswscale`) behind `media.h`.
- `src/game/` may use the `rr_compat.h` arena transition layer (Strangler Fig; implemented as an identity-mapped arena, see 2026-12-05 refinement); `src/platform/` and `src/engine/` are 100% native.
- Fast path to playable: M0 -> M1 -> M3 (`--quick-race` into `SE1.TRK`) before M2.
