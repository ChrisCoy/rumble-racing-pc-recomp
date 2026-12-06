# Journal (append-only, newest at the bottom)

Format: `YYYY-MM-DD | phase | what was done | commit | next`. One entry per session; never rewrite old entries.

2026-12-03 | planning | Analysed `ps2-decomp/` (2,172 funcs, ~125k lines: sdk 543 / engine 857 / game 772 files). Wrote `docs/MIGRATION_PLAN.md` (Raylib + miniaudio + FFmpeg behind `rr::platform`, Strangler Fig `rr_compat.h` transition layer, phases M0-M7, fast path M0->M1->M3). Translated plan to English. | e19254e | M0
2026-12-04 | planning | Updated skill `pc-port-workflow` with transition layer/stack/fast path; added `memory/` (NEXT, progress, journal, lessons) and boot protocol so work can resume in any conversation. | (see git log) | M0
2026-12-04 | M0 | Raylib+miniaudio integrated, platform headers expanded, raylib/miniaudio/null/common backends, case-insensitive PS2 FS, --platform-demo; ctest green. Gotcha: Windows exists() keeps caller casing, scan dirs. | (this commit) | visual check + base shader, then M1
2026-12-05 | M0 | Base GLSL shader + RenderState API; static MinGW runtime link to fix DLL entry-point error; ctest + demo green. | (this commit) | user visual check, then M1
2026-12-05 | M0 | Fog made visible (grid inside shader, range 3-8); user confirmed demo visually. M0 complete. | (this commit) | M1 chunk dispatcher + txf
2026-12-05 | M1 | EA chunk-stream parser + faithful LZ port, --dump-chunks, unit test; all 16 .TRK parse (4.4k resources). | (this commit) | txf decoder
2026-12-05 | M1 | txf decoder (T4/T8/CT32/CT16/CT24, CLUT swizzle, TEXA) + PNG writer + --dump-txf; all 16 TRK decode, visually verified. | (this commit) | obf/o3d parsers
2026-12-05 | M1 | obf tree parser with VIF-strip geometry (738 nodes/249k verts SE1), test; top-down plot confirmed track shape. | (this commit) | viewer (mesh API + --viewer)
2026-12-05 | M1 | mesh API + --viewer + --screenshot; SE1.TRK renders textured natively (screenshot verified). Artifact: grey band/haze. | (this commit) | investigate artifact, o3d walker
2026-12-05 | M1 | Grey band was the sky obf (table 2): now drawn camera-relative without depth; SE1 screenshot looks right. | (this commit) | o3d/o3da walker, cars
2026-12-05 | M1 | o3d/o3da walker, obf format B (lit), viewer gallery/select/tree/cam; GLBLDATA 141 models parse; car (black widow) + SE1 render textured. M1 done criteria met. | (this commit) | M3 start: rr_compat
2026-12-05 | M3 | rr_compat identity-mapped arena + ELF loader + fn table + tests; host ps2types shim generator; 54/72 physics files compile as-is. | (this commit) | CMake rr_game_legacy + first physics tests
2026-12-05 | M3 | rr_game_legacy CMake target (53 physics + 16 math files from submodule, host shim), real decomp physics step test passes natively. | (this commit) | extend to track/car/camera, D_ symbols, oracle compare
2026-12-05 | M3 | legacy pipeline: patched headers (ptr->u32), prep (reg pins), probe with assemble; 469 decomp files (physics/math/track/car/camera/core/actor/race/ai) build natively. | (this commit) | link bigger set, D_ symbol strategy, oracle compare
2026-12-05 | M3 | whole legacy lib links+runs: absolute D_ symbols (low fixed image base + HEVA), logging stubs for 201 unported funcs, prep rules for asm; 472 files. | (this commit) | legacy-boot experiment, track data, oracle
2026-12-05 | M3 | prep: ptr load/store + ptr global codemods, malloc->arena heap, gen_link_support data_map + gp aliases; REAL engine_init + game heap run natively (rr_legacy_boot). | (this commit) | race slice: load TRK into arena, res_dispatch_chunks
2026-12-05 | M3 | 781 legacy files; MMIO windows as RAM; $gp-negative aliases; any extern T* global codemod; game_mode_init runs to gs_ot_set_mode then crashes (render OT) -> plan minimal race init. | (this commit) | minimal race init + res_dispatch_chunks with TRK nodes
2026-12-05 | M3 | minimal race init + res_dispatch_chunks on SE1.TRK nodes: txf banks + obf trees parse natively; arena mirrors (+0x20/+0x30000000), struct-member/ptr-ptr/ptr-global codemods, overrides dir, exclude list; now at pool_pop fault. | (this commit) | continue dispatch faults
2026-12-05 | M3 | arena-resident game stack, cast-slot codemod, track_query_ground override, qmfc2 rule; SE1 resource dispatch runs to completion on real handlers (23 stubs); boot test fixed (heap_reset_ranges). | (this commit) | fn-pointer call resolution, then real track_query_ground + physics on SE1
2026-12-05 | M3 | rr_legacy_track test: real track_query_ground on real SE1 data (177/177 plausible). | (this commit) | fn-pointer resolution, physics step on the track
2026-12-05 | M3 | fn-pointer call resolution (rr_fn_resolve + generated PS2 address table), FnTypedef* slot codemod; actor_create runs real class fns; fault in actor_pickup_init next. | (this commit) | res_find real, Cact path
2026-12-05 | M3 | ptr-member chain codemod (751 legacy files), res_find real; actor_pickup_init fault still open. | (this commit) | dump Cact descriptor, fix actor spawn
2026-12-05 | M3 | nested pointer-load recursion fix; actor_pickup_init advances to vmul on null target; fault handler dumps regs/list. | (this commit) | actor target pointer
2026-12-05 | M3 | GLBLDATA props loaded; SE1 spawns 121 real actors natively; rr_legacy_track asserts actors+ground. | (this commit) | run sim frames, spawn player car
2026-12-05 | M3 | fn-pointer encode/resolve (ASLR-safe), fn typedef slot derefs; 120 actor update frames over 121 actors run clean. | (this commit) | race sim frame + player car
2026-12-05 | M3 | switched to 32-bit llvm-mingw build; image-backed arena; 787 legacy files; 8/8 ctest in build-32 | (this commit) | VU0 asm skips, spawn player car
2026-12-05 | M3 | 32-bit: car spawns via race_spawn_starting_grid; float-arg order, frame buffer, stub-all, u128 unaligned | (this commit) | step car physics
2026-12-05 | M3 | --race steps 120 frames with the spawned car (finite, static on grid); actor pos @+0x40 found via RR_DUMP_CAR diff. | (this commit) | race start gate + input
2026-12-05 | M3 | fixed float-arg reorder for PC(fn)(...) calls (car_update_wheel_offset_ramp args were swapped); --race now runs phys+race_update_cars, car settles on ground. | (this commit) | throttle input
2026-12-05 | M3 | --race injects button word + seeds pad mask table; no throttle effect yet (motion = slope drift, same with RR_NO_THROTTLE). | (this commit) | trace flags34 consumer
2026-12-05 | M3 | --race registers human player (gp+AE0/BB0) so race_update_player_car runs; throttle still no effect, flags34 stuck 0x09. | (this commit) | trace flags34 writer
2026-12-05 | M3 | throttle works: input struct port/analog init + human car unlinked from AI list (gp+0x1178); asserted displacement. | (this commit) | steering + longer run
2026-12-05 | M3 | --race runs 600 frames (RR_FRAMES), RR_STEER hook; throttle-only stable; seeded 1F2804/08 masks stall car (not steer?). | (this commit) | identify steer mask slots
2026-12-05 | M3 | steer masks 1F2804/08 confirmed from source; --race prints rot rows; car yaws ~180deg even w/o steer (open). | (this commit) | explain unsteered yaw / oracle compare
2026-12-05 | M3 | unsteered 'yaw' was spawn-matrix artifact; --race asserts heading matches travel (cos 0.999). | (this commit) | steering test / oracle compare
2026-12-05 | M3 | steering verified: RR_STEER masks set f38=-+1, heading rotates, assert added; full-lock slows car (plausible). | (this commit) | oracle compare / VU0 lqc2 C equivalents
2026-12-05 | M3 | lqc2/sqc2 asm stripped in 32-bit prep; 7 skipped files (wall contacts, euler, obb terrain, shadows, fx) now compile+link; 8/8 ctest. | (this commit) | oracle compare
2026-12-05 | M3 | regenerated generated32 stubs (stale stubs shadowed 7 newly compiled fns); --race runs real wall-contact code, no crash, 8/8 ctest. | (this commit) | oracle compare
2026-12-05 | M3 | verified item 3 minimal criterion already met (wall contacts run, 8/8 ctest); full oracle trajectory compare deferred, scoped in NEXT. | (this commit) | oracle harness design
2026-12-05 | fix | gate repair: literal newline inside fprintf string in tests/exp_legacy_race.cpp (uncommitted edit) broke build-32; escaped as \n; 8/8 ctest. | (this commit) | resume NEXT
2026-12-05 | M3 | oracle trajectory compare confirmed needs live PCSX2 savestate; deferred in NEXT, camera is next. | (this commit) | camera
2026-12-05 | M3 | chase camera runs in --race (slot 3 + cam_bind_target_car), follows car, asserted; 8/8 ctest. | (this commit) | --quick-race
2026-12-05 | M3 | --quick-race flag (alias of --race: straight into SE1.TRK, car + camera); 8/8 ctest. | (this commit) | ControllerState -> car controls
2026-12-05 | M3 | ControllerState->game button word mapping in --race (mask tables), car accelerates; 8/8 ctest. | (this commit) | renderer/live input hookup
2026-12-05 | M3 | RR_VIEW_DUMP per-frame cam/car CSV feed in --race (600 rows); 8/8 ctest. | (this commit) | raylib viewer or Input::poll
2026-12-05 | M3 | RR_LIVE_INPUT hooks Input::poll into --race button word | see git | raylib viewer
2026-12-05 | M3 | viewer --replay <RR_VIEW_DUMP csv>: recorded chase cam + car box marker over SE1.TRK; headless screenshot ok, 8/8 ctest. | (this commit) | human visual check of axes
2026-12-05 | M3 | viewer --replay car box rotated by motion heading; 8/8 ctest. | (this commit) | steer car along road
2026-12-05 | M3 | RR_STEER_SCRIPT frame-range steering in --race (L/R segments), changes trajectory; 8/8 ctest. | (this commit) | auto-steer along road / AI path nodes
2026-12-05 | M3 | RR_AUTO_STEER: auto-steer along AI waypoint graph (track_ai_get_node_dir) in --race; car follows road ~2500f; 8/8 ctest. | (this commit) | viewer check + lookahead
2026-12-05 | M3 | RR_AUTO_LOOK lookahead for RR_AUTO_STEER (default 6u); fewer stalls; 8/8 ctest. | (this commit) | viewer check of auto-steer replay, live sim in viewer
2026-12-05 | M3 | auto-steer 2500f replay screenshot: car appears off-road at end (grass); no code change. | (this commit) | on-road metric
2026-12-05 | M3 | RR_AUTO_STEER roaddist metric (car->nearest AI node every 100f): 0.5-4.6 over 2500f; 8/8 ctest. | (this commit) | live sim in viewer / road half-width assert
2026-12-05 | M3 | RR_AUTO_STEER roaddist max assert (RR_ROAD_MAX, default 10; observed 4.60 @2500f); 8/8 ctest. | (this commit) | auto-steer ctest / live sim in viewer
2026-12-05 | M3 | ctest rr_legacy_autosteer (--race auto-steer 2500f, roaddist assert; only when disc extracted); 9/9 ctest. | (this commit) | live sim in viewer / oracle compare
2026-12-05 | M3 | viewer --replay tails the dump file per frame (live feed from concurrent --race); static replay verified; 9/9 ctest. | (this commit) | true concurrent check / in-process live sim
2026-12-05 | M3 | concurrent --race + viewer --replay tail check: 6000 rows read, screenshot ok; no code change. | (this commit) | in-process live sim / oracle compare
2026-12-05 | M3 | ViewerOptions::feed hook (per-frame in-process row source) for live sim in viewer; 9/9 ctest. | (this commit) | wire exp --view to feed
2026-12-05 | M3 | simStep lambda refactor + `--view` (run_viewer feed=simStep) added; --view segfaults after camera init (legacy ptr fault), plain --race/9 ctest OK. | (this commit) | debug --view fault
2026-12-05 | M3 | --view fault diagnosed (run_viewer frame clobbered on arena stack; simStep fine; RR_VIEW_PRESTEP env added); no fix yet. | (this commit) | run viewer on native stack, feed switches to arena stack
2026-12-05 | M3 | --view fault not fixed (thread stack + fnptr tried, closure still ASCII-clobbered); reverted; added RR_REALTIME=1 pacing for concurrent viewer --replay; 9/9 ctest. | (this commit) | oracle compare / human live check
2026-12-05 | M3 | --view clobber hypothesis (symbol clash legacy vs platform/engine/compat) refuted via llvm-nm; no code change. | (this commit) | watchpoint closure / viewer before malloc redirect
2026-12-05 | M3 | RR_STACKPROBE: --view body runs on native stack @0x254FB2C (not arena stack; earlier diagnosis wrong); 9/9 ctest. | (this commit) | watchpoint on viewer closure / oracle compare
2026-12-05 | M3 | --view fault localized: rip=libc++ std::string::substr in run_viewer startup before first feed (prestep OK, fresh FileSystem no help); suspect arena malloc redirect of native heap; no code change. | (this commit) | scope malloc redirect away from native C++ / oracle compare
2026-12-05 | M3 | RR_STACKPROBE prints native heap addrs (outside arena) -> malloc-redirect/heap-overlap hypothesis for --view clobber refuted; 9/9 ctest. | (this commit) | find wild writer (guard page / bisect legacy init) / oracle compare
2026-12-05 | M3 | --view fault FIXED: root cause was no-op `_alloca` link stub (gen_link_support LIBC now excludes it); --view runs 30 feeds clean; 9/9 ctest. | (this commit) | human live look / --view rc / oracle compare
2026-12-05 | M3 | --view rc=1 fixed (throttle assert skipped in viewMode); 9/9 ctest. | (this commit) | human live look / oracle compare
2026-12-05 | M3 | iter 42: no code change; remaining NEXT items need a human (live --view look) or live PCSX2 (oracle compare). | (this commit) | human live look / oracle compare
2026-12-05 | M3 | iter 43: no code change; confirmed no PCSX2 savestate on disk (local/ has only agent_loop, slus_functions.csv); oracle compare blocked on human-provided savestate at SE1 race start. | (this commit) | need savestate
2026-12-05 | N1 | DIRECTION CHANGE with user: run real game_main natively + high-level GS backend (GIF/VIF1/VU1 -> GPU); scaffolding frozen; docs/skill/rules/loop prompt/plan updated; old NEXT archived. | (this commit) | rr_game: call real game_main, rank stub hits, find first blocker
- 2026-12-05 N1 slice 1: rr_game runs real game_main; spins in game_wait_load_and_enter_race (CD layer stubbed); 50 stubs; tools/resolve_addrs.py added.
- 2026-12-05 N2 slice 1 (iter 44): host cdrom override (cdrom_host.c); real game leaves load spin, data streams, new first fault RR_HandleTxf2 (D_001F28FC NULL); 9/9 ctest.
- 2026-12-05 N2 slice 2 (iter 45): compiled game/frontend,hud,ui,replay (+279 files); util_mem_set + intro-movies overrides; __divdi3 not stubbed; real game reaches frontend_show_loadscreen (new fault heap_free after ipu_decode_image stub); 9/9 ctest.
- 2026-12-05 N2 slice 3 (iter 46): cdrom_load_file uses game heap; ipu_decode_image/audio_iop_is_idle overrides; host COP0 clock; real game now runs frontend_update_frame, new fault div0 in frontend_build_race_roster (pad_get_type stub); 9/9 ctest.
- 2026-12-05 N2 slice 4 (iter 47): div-by-zero (R5900 semantics) prep fix + pad_get_type override + libgcc helpers unstubbed; real game runs ~3600 frontend frames/20s without fault; 9/9 ctest.
- 2026-12-05 N2 slice 5 (iter 48): gs OT/payload compiled real + gs_ot_kick chain walker + host packet overrides; ~3600 kicks/15 s, 2.5M qwords, no fault, 74 stubs; gs_vram/spr_vif/quad_batch stay stubbed (break boot test / segv); 9/9 ctest.
- 2026-12-05 N2 slice 6 (iter 49): VIF1 parser in gs_ot_kick walker: frontend REF data = UNPACK(2.5M qw)+MSCAL/MSCNT only, DIRECT=0 -> GIF only via VU1 XGKICK; next is VU1 execution; 9/9 ctest.
- 2026-12-05 N2 slice 7 (iter 50): vu1_upload_microcode/vu1_init_all overrides; walker parses inline data of CNT/NEXT/CALL/END tags; VU1 microcode (2880 words, 6 MPG) captured in rr_vu1_micro; next is VU1 interpreter; 9/9 ctest.
- 2026-12-05 N2 slice 8 (iter 51): VIF1 BASE/OFFSET/TOPS/CL/WL + UNPACK into rr_vu1_data, vu1_start hook; 55777 starts, all MSCAL entry 0x1b0, no oob; next is VU1 interpreter; 9/9 ctest.
- 2026-12-06 N2 slice 9 (iter 52): functional VU1 interpreter (vu1_exec.c) executes the game's microcode: 30.9M insns/10 s, XGKICK=29134 tri-strip GIF packets, no unsupported ops/runaway; MSCNT resume PC fix; 9/9 ctest.
- 2026-12-06 N2 slice 10 (iter 53): GS reg decode + vertex list in gs_ot_kick; 983k verts but all zero/ADC=1 (446 tris) -> VU1 output empty, next debug VU1 inputs/interpreter; 9/9 ctest.
- 2026-12-06 N2 slice 11 (iter 54): VU1 SQ base reg bug (IT not IS) fixed, vertex xyz now real; still ADC on 99.9% verts (clip path with vf5-8 junk), traced via RR_VU1_TRACE; 9/9 ctest.
- 2026-12-06 N2 slice 12 (iter 55): VU1 CLIP float compare fixed (no delta, 544 tris); trace shows vf26=0, clipf=0, ADC still stored -> suspect IBEQ at pc 0x1de/delay slot; 9/9 ctest.
- 2026-12-06 N2 slice 13 (iter 56): VU1 branches/ADC proven correct by trace; real cause = zero transform input (vf5-8 from rr_vu1_data); added [xgk] trace; 9/9 ctest.
- 2026-12-06 N2 slice 14 (iter 57): XITOP now reads VIF ITOP; VU1 input data proven non-zero (2D circle fan layout, not 4x4 matrix); still 544 tris/zero xyzf, next trace MUL/MADD/FTOI path; 9/9 ctest.
- 2026-12-06 N2 slice 15 (iter 59): vu1_init_double_buffer stub left VIF BASE/OFFSET=0 so batches clobbered VU1 constants; override sets 0x80/0x1C0: tris 544 -> 899,840; 9/9 ctest.
- 2026-12-06 N2 slice 16 (iter 60): added [gsv] XYZF stats: all 900k non-ADC verts have x=y=0 (tri count meaningless); next trace MUL/MADD/FTOI4 path; 9/9 ctest.
- 2026-12-06 N2 slice 17 (iter 61): VU1 upper reads pre-lower regs (HW order); no delta; matrix q4-q7 never uploaded -> stubbed spr_vif_* scratchpad builder is the real blocker; 9/9 ctest.
- 2026-12-06 N2 slice 18 (iter 62): compiled real render_flush_dirty_state.c -> VU1 constants + GS A+D DIRECT packets flow; [gsv] inscreen=896,273/900,448 (x=[5e73,8238] y=[7d0b,8171]), tex0=208k, 66 stubs; 9/9 ctest.
- 2026-12-06 N3 slice 1 (iter 63): real game draws its own VU1/GS geometry on screen via `Video::draw_triangles_2d` on `gs_swap_buffers` (unstubbed); `XYOFFSET_1` + GS strip/fan/sprite assembly in `gs_ot_kick.c`; headless screenshot verified (frontend circle-fan rings, 608 tris/frame, 16,416 tris / 27 nonempty frames); 9/9 ctest.
- 2026-12-06 N3 slice 2 (iter 64): compiled real `prim_draw`, `gs_quad_batch_*` (5), `gs_vram_*` (14); `rr_game` 60 frames -> 16,484 tris (+68 from `prim_draw`), 59 distinct stubs (was 64); 9/9 ctest.
- 2026-12-06 N3 slice 3 (iter 65): compiled all 40 `engine/graphics/text/*.c` + implemented `sceGsSetDefLoadImage`/`sceGsExecLoadImage` in `src/game/overrides/gs_load_image.c` (4 MB `rr_gs_vram` + per-`dbp` metadata); `rr_game` uploads 14 font palettes/atlases (66,480 bytes), 40 distinct stubs (was 59); 9/9 ctest.
- 2026-12-06 N3 slice 4 (iter 66): implemented `fptoui`/`libm_fabsf`/`strcasecmp`, GIF REGLIST (`flg==1`) + `TEX0`/`UV` + `(dbp,psm)` VRAM decode + textured `Video::draw_triangles_2d`; real main menu text + VU1 rings visibly rendered (`86,840` tris / `70,360` textured in 60 frames), 37 distinct stubs (was 40); 9/9 ctest.
- 2026-12-06 N3 slice 5 (iter 67): implemented host pad boundary (`pad_init`/`pad_poll_all`/`pad_get_buttons`/`pad_get_analog_data` -> `rr::platform::Input`), 60 Hz pacing (`RR_WINDOW=1`/`RR_PACING=1`), 2x field-mode Y scaling, and `RR_INPUT_SCRIPT`; main menu renders full-height and responds to input ("1 Player" -> "Difficulty"), 34 distinct stubs (was 37); 9/9 ctest.
- 2026-12-06 N3 slice 6 (iter 68): compiled real `frontend_screen_car_select.c`, fixed `$28` (`$gp`) global pin init + signed 16-bit `$gp` symbol resolution (`g_scene_mgr_gp`), and overrode `stream_voice_step_slot`; real game navigates Main Menu -> 1 Player -> Single Race -> 3D Car Select Showroom (`frames=406 nonempty=373 tris_drawn=2,070,505`, 7,192 tris/frame, 3D lift + padlock visually verified), 639 stubs, 9/9 ctest.
- 2026-12-06 N3 slice 7 (iter 69): added 24-bit PS2 Z-buffer + GS `TEST_1`/`ZBUF_1`/`ALPHA_1`/`PRIM.ABE` blending, compiled real `RR_HandleCtos.c` (638 stubs), guarded `stream_voice_step_slot.c`; 3D showroom Z-occlusion verified, real game navigates past Car Select + Track Select + `game_wait_load_and_enter_race` (`RR_GsSyncPathZero` 5.7M -> 725, 39 distinct stubs) to `stream_sys_shutdown+0xa3`; 9/9 ctest.

- 2026-12-06 N3 slice 8 (iter 70): overrode `stream_sys_shutdown`/`stream_drain_reads` (pump `rr_cd_poll()` on `D_001EF9D5`) and `hud_player_init` (replace MIPS `LIVE_A0()` with `s0` + match `fix_float_arg_order`); real game enters and renders SE1 3D race (`EXIT=0`, `RR_MAX_FRAMES=520`, `tris_drawn=4,249,097`, ~27.7k tris/frame, 6 cars on grid visually verified in `rr_game_race_se1.png`); 9/9 ctest.

- 2026-12-06 N3 slice 9 (iter 71): compiled real `tex_bank_load.c` (1,033 `txf` mip/CLUT uploads into 32 MB `rr_gs_pool`), added dual GS contexts (`TEX0_1/2` etc.), `PRMODECONT`/`PRMODE`, and VIF1 `STMASK`/`STROW`/`STCOL` in `gs_ot_kick.c`; `tex_tris` jumped `633k` -> `2.68M` / `3.03M` (88.5%, sky clouds textured in `rr_game_race_tex6.png`); 9/9 ctest.

- 2026-12-06 N3 slice 10 (iter 72): fixed `rlBegin(RL_TRIANGLES)`/`rlSetTexture(rl_tex_id)` order in `video_raylib.cpp` (previously bound Raylib's default 1x1 white texture after `rlDrawRenderBatchActive()`) and added `PSMT8` 16-bit CLUT (`cpsm==2`) + `TEXA` + `TCC` decoding in `gs_load_image.c`; SE1 race (`rr_game_race_tex8.png`, `frame=468`, 27.7k tris) now renders crisp textured asphalt, lane lines, grass hills, fences, and cars; 9/9 ctest.

- 2026-12-06 N3 slice 11 (iter 73): tracked GS `FRAME_1`/`FRAME_2` (`0x4C`/`0x4D`) `FBMSK` in `gs_ot_kick.c` (skips RGB-masked `0x00FFFFFF` passes, completely removing the giant white foreground quad on SE1) and added `<start>-<end>:<btn>` hold ranges to `RR_INPUT_SCRIPT` in `tests/rr_game.cpp`; `rr_game_race_drive.png` (`frame=516`, 27,560 tris) visually verified clean; 9/9 ctest.

- 2026-12-06 N3 slice 12 (iter 74): implemented `scePadGetState` (`6` = `scePadStateStable`, fixing frame-1 auto-pause), compiled real `engine/platform/pad/race_poll_player_inputs.c` (636 stubs), added `-O2` on `vu1_exec.c`/`gs_ot_kick.c`/`gs_load_image.c` (~350 -> ~160 ms/f), and added `RR_PROFILE=1` to `tests/rr_game.cpp`; real game completes 3-2-1-GO countdown and drives down SE1 under pad throttle/steer (`car=(112.5,0.1,-151.4)` -> `(108.5,1.0,-177.7)`, 750 frames in 55.35 s, `rr_game_se1_driving.png` visually verified); 9/9 ctest.

- 2026-12-06 N3 slice 13 (iter 75): fixed PS2 24-bit Z mapping in `gs_ot_kick.c` (`[-0.995, -0.005]` for Raylib's `rlOrtho(0, w, h, 0, 0.0f, 1.0f)` instead of `[-0.99, +0.99]` which near-clipped all `z=0xFFFFFF` HUD sprites); real in-race HUD (countdown `2`, live `Lap`/`Total` timers, `8/8`->`7/8` position, `1/3` lap counter, opponent gap) visually verified in `rr_game_hud_488.png` and `rr_game_hud_driving.png`; 9/9 ctest.

- 2026-12-06 N3 slice 14 (iter 76): compiled all 11 `game/hud/minimap/*.c` files (625 stubs, was 636) and added `fwrite` to `LIBC` in `tools/gen_link_support.py`; SE1 track minimap outline visually verified in `rr_game_minimap.png` (`frame=598`, `16,218` tris); diagnosed missing tachometer (`gs_ot_kick.c:340` VIF `DIRECT` 16-byte alignment drops `prim_draw` packets); 9/9 ctest.
