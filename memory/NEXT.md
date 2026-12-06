# NEXT (updated 2026-12-05, direction change)

**Phase:** N1 — Real boot (see docs/MIGRATION_PLAN.md Section 4a, docs/ARCHITECTURE.md).
**Mode:** UNATTENDED via tools/agent_loop/run.py (N1 measurement done; supervised start finished 2026-12-05).
Each iteration: one item from "Next", re-run rr_game, record the new stopping point + stub delta here.

## Direction (decided with the user 2026-12-05)
Stop building test scaffolding (rr_legacy_exp --race/--view, CSV replay, auto-steer, viewer feed: frozen as
debugging aids). Run the REAL game: `game_main` -> `engine_init` -> `game_main_loop` natively in build-32, and
render through a high-level GS backend (src/engine/gs/: DMA kick -> GIF/VIF1 + native VU1 interpreter -> GPU).
Progress = how far the real game gets. Old M3 item list: memory/archive/NEXT-2026-12-05-m3-scaffold.md.

## State (carried over)
- build-32 (i686 llvm-mingw, cmake/toolchain-i686-llvm-mingw.cmake): 994 legacy sources compile, incl.
  game/main/game_main.c and game_main_loop.c; 9/9 ctest. Link stubs log `[rr] stub called: <name>`; regenerate
  with tools/gen_link_support.py after every legacy_sources32.txt change (never stub CRT helpers like _alloca).
- `rr_legacy_boot` already runs the real engine_init on the identity arena (tests/test_legacy_boot.cpp shows the
  arena + ELF data load sequence to reuse). --race shows the decomp sim (spawn, physics, camera) works natively.
- Open sim issues from the scaffold era (revisit with the oracle once the race runs in the real loop): chase cam
  only 1-2 units from car, auto-steer z oscillation, diagonal bar at SE1 start gate (native viewer only).

## N1 measurement (2026-12-05, `build-32/rr_game.exe`, slice 1 done)
Run: `RR_DISC_DIR=<abs>/ps2gamefiles/extracted RR_GAME_SECONDS=15 RR_STUB_QUIET=1 build-32/rr_game.exe 2> log`, then
`python tools/resolve_addrs.py build-32/rr_game.exe log` (needs llvm-nm on PATH) -> eip/frames as function names.
- Real path reached: game_main -> engine_init (ok) -> game_main_loop -> game_wait_load_and_enter_race, then
  SPINS there forever (~170k iter/s): no fault. Loop exits when GP8(0xaf4)==4 (set by res_dispatch_chunks once
  streamed data arrives) and audio_iop_is_idle.
- Why: the CD layer is stubbed: cdrom_init / cdrom_open / cdrom_read_async / cdrom_set_callback (callback ptr at
  gp-0x26AC) never deliver data, so the stream never finishes. Also stubbed on the way: iop_reboot_and_load_modules,
  frontend_play_intro_movies, frontend_show_loadscreen, frontend_run_screen, ipu_img_init, memcard_init, pad_init.
- 50 distinct stubs; per-frame ones: RR_GsSyncPathZero, gs_wait_vsync, gs_ot_reset_frame, gs_ot_kick,
  pad_poll_all, frontend_draw_load_progress (gs_ot_kick = the GS backend hook candidate for N3).

## N2 slice 1 result (iter 44): CD boundary done
src/game/overrides/cdrom_host.c = host cdrom_* (reads RR_DISC_DIR files synchronously; completion callback delivered
from gs_wait_vsync -> rr_cd_poll, because stream_start_read finishes bookkeeping after cdrom_read_async returns).
The real game now LEAVES the spin: streamed chunks arrive and res_dispatch_chunks runs. NEW first fault:
RR_HandleTxf2+0x2d writing 0x454 (D_001F28FC == gp+0x120C frontend-state ptr is NULL; only frontend_sys_init sets it,
called from game_mode_init (one branch) / memcard_boot_screen_init). 45 stubs; per-frame: gs_ot_kick, pad_poll_all.

## N2 slice 2 result (iter 45)
Root cause of iter-44 fault: tools never compiled game/frontend, hud, ui, replay (probe list had only engine+game core dirs).
Added 279 files (frontend 69, hud 158, ui 48, replay 5; frontend_screen_car_select.c skipped: `$4` asm) -> frontend_sys_init etc. are real.
Also: util_mem_set override (memset; the sq/u128 version took seconds per heap_reset_ranges on i686), frontend_play_intro_movies
override (no-op until IPU/MPEG boundary), __divdi3 family excluded from link stubs (stub returned 0 -> infinite loop in math_init_trig_tables).
Result: real game now runs engine_init -> frontend screens -> game_mode_init(1) -> frontend_show_loadscreen; 53 distinct stubs.
NEW first fault (rr_game 20 s): heap_free+0x29 called from frontend_show_loadscreen+0xb4 after stub ipu_decode_image (returns 0 -> garbage ptr freed).
Re-probe command: RR_LEGACY_MODE32=1 RR_CC=<llvm-mingw>/bin/i686-w64-mingw32-clang.exe python tools/probe_legacy.py build-32/host_shim/inc build-32/p.txt <dirs>.
Dirs still not compiled: engine/audio, engine/platform, engine/video (probe them next if a stub there blocks).

## N2 slice 3 result (iter 46)
Fixes: cdrom_load_file now allocs from the game heap (callers heap_free it; malloc ptr crashed heap_free); ipu_decode_image override
(builds TextureInfo from header, pixels NULL); audio_iop_is_idle override (returns 1; stub's 0 spun game_wait_load_and_enter_race forever);
host_clock.c: COP0 Count = QPC @294.912MHz (shim ps2_mfc0_count was 0 -> race_wait_frame_budget spun).
Result: real game passes loadscreen + game_wait_load_and_enter_race, runs game_main_loop -> game_run_frontend_mode -> frontend_update_frame.
NEW first fault (20 s): FAULT 0xc0000094 (int divide by zero) at frontend_build_race_roster+0x561, from frontend_dispatch_screen+0x6bb; last_stub=pad_get_type. 41 stubs. 9/9 ctest.
Workflow note: after adding an override run gen_link_support.py (RR_NM=<llvm-mingw>/bin/llvm-nm.exe RR_SYM_PREFIX=_ python tools/gen_link_support.py build-32/librr_game_legacy.a src/game/generated32) then rebuild.

## N2 slice 4 result (iter 47)
pad_get_type override (returns 4). Real fault was NOT pad: frontend_build_race_roster `rand % cnt` with cnt==0 (demo-race roster, param_1=1,
fresh-save unlock flags). R5900 divu-by-0 doesn't trap (HI=dividend); fixed via tools/legacy_common.py fix_div_by_zero (prep-time text patch;
ps2-decomp is a submodule, never edit it). Also __floatdisf & friends no longer stubbed (libgcc helpers).
Result (rr_game 20 s): NO fault, watchdog = still running; ~3600 gs_swap_buffers (~180 fps, unpaced), 83 stubs. Frontend runs and issues
text_draw (490k), prim_draw (620k), render_flush_dirty_state, gs_ot_* every frame -> these are the GS-backend entry points.
Caveat: roster picking may spin (frontend_pick_opponent_car) but the loop is making frames, so it ended.

## N2 slice 5 result (iter 48): real ordering table + kick-chain walker
Compiled engine/graphics/gs (OT, payload; legacy_exclude.txt now lists the exceptions). Host overrides: gs_ot_kick.c (finalize + WALK the
VIF1 chain in host memory, counts tags/refs/qwords; RR_GS_TRACE=1 prints every 600 kicks), gs_ot_packets.c (gs_ot_add_ref/add_copy/
gs_payload_copy/gs_payload_cursor: no MIPS reg-vars, no 0x30000000 uncached alias, no DMA ch8).
Result (rr_game 15 s): NO fault; ~3600 kicks, ~28 REF packets + ~700 qwords per frame (101k refs / 2.5M qwords), 74 stubs (was 83). 9/9 ctest.
Still excluded/stubbed (each breaks if made real unmodified): gs_vram_* (breaks rr_legacy_boot ctest: heap_free crash), spr_vif_* and
gs_quad_batch_* (scratchpad 0x70000000 + uncached alias -> silent SEGFAULT, vectored handler prints nothing), gs_display_*, gs_swap_buffers.
Debug tip: a silent rc=139 with no [game] FAULT line = stack/EIP garbage (here jump to 0x36); bisect by excluding gs files, lldb can't read it.

## N2 slice 6 result (iter 49): VIF1 decode of REF data
gs_ot_kick.c now parses VIF codes in each REF payload (+GIF parser for DIRECT, unused so far). RR_GS_TRACE=1 prints [vif] counters.
Result (rr_game 8 s, ~3600 kicks): MSCAL=9843 MSCNT=45934 UNPACK=2.5M qw, DIRECT=0, MPG=0, bad=0. So the real game's frontend feeds VU1 only
(UNPACK vertex data + microprogram calls); GIF packets come from VU1 XGKICK, hence NO GIF visible without running VU1. 9/9 ctest.

## N2 slice 7 result (iter 50): VU1 microcode captured
New override vu1_upload_microcode.c (+ vu1_init_all -> upload only): walks the TTE chain at D_001D8730 with the VIF decoder; MPG blocks load into
host rr_vu1_micro[4096 words]. Key fix: DMA chain tags (CNT/NEXT/CALL/END) carry inline data + TTE VIF codes in tag words 2-3; the walker now
parses them (END tag 0x700002d3 = the whole microcode). CALL return addr = after its data.
Result (rr_game 8 s): 6 MPG blocks / 2880 words (=1440 VU instr) uploaded (called twice: game_mode_init + frontend_gfx_init), no fault, 9/9 ctest.
Next-up note: MSCAL/MSCNT counts unchanged (9843/45934 per 3600 kicks); microprogram entry addresses = imm of MSCAL.

## N2 slice 8 result (iter 51): VIF1 state + UNPACK into VU1 data memory
gs_ot_kick.c: VIF1 CL/WL, BASE/OFFSET/TOPS(double buffer)/ITOP/MODE, UNPACK (all formats, FLG+TOPS, cl>wl skip, V4-5) into host rr_vu1_data[1024 qw];
vu1_start(MSCAL/MSCNT) latches rr_vu1_top and flips DBF (no execution yet). RR_GS_TRACE prints [vu1] line.
Result (rr_game 8 s, 3600 kicks): 55777 starts, unpack_oob=0, MODE always 0 (no row-add), ALL MSCAL entries = 0x1b0 (9843x; MSCNT 45934x continue it). 9/9 ctest.

## N2 slice 9 result (iter 52): VU1 interpreter runs the real game's microcode
src/game/overrides/vu1_exec.c = functional VU1 (no pipeline timing; float ops flush denormals/clamp; MAC/status/clip, Q/I/R, VI ops, branches
w/ delay slot, XTOP/XITOP, XGKICK -> rr_gif_xgkick in gs_ot_kick.c which scans to EOP and calls gif_parse). Key bug found: after an E-bit the
saved PC for MSCNT must be the NEXT pc (branch target if the E instr branched), not the last executed one (gave 28k-iteration runaway).
Result (rr_game 10 s, ~3000 kicks): 30.9M VU1 insns, XGKICK=29134 (all PACKED GIF, prim type 4 = tri strip), runaway=0, unsupported ops=0, 9/9 ctest.
Not modelled: P/EFU ops (op2>=0x70 are no-ops), exact FP rounding (host float, round-nearest), pipeline stalls.

## N2 slice 10 result (iter 53): GS register decode of VU1 output
gs_ot_kick.c: PACKED GIF -> GS state (PRIM, RGBAQ, ST, XYZF2/XYZ2, A+D PRIM/TEX0/RGBAQ) -> per-frame vertex list rr_gs_verts + tri counter (RR_GS_TRACE prints [gs] tris/frame, packed regs, [xyzf] first 12 raw verts).
Result (rr_game 8 s): ~983k vertices (regs RGBAQ+XYZF2 only, no ST/TEX0/A+D), but 982938 have ADC=1 and ONLY 446 tris total; the first raw XYZF2 words are ALL ZERO
(x=y=z=0, w=0x8000). So VU1 output is garbage/empty: the transform inputs (UNPACK'd vertices/matrix in rr_vu1_data) are zero or the interpreter mis-executes (check XGKICK base, ITOP/TOPS addressing, MSCNT-resumed passes, FTOI4 ops).
9/9 ctest.

## N2 slice 11 result (iter 54): VU1 SQ base-register bug fixed
Bug: SQ used vi[is] as base; VU SQ is `sq.dest vfs, imm(vit)` (base = IT field, data = VFs). Every vertex store went to the wrong address.
Result: XYZF2 words are now real (e.g. x=0x46,y=0x74 in 12.4 from vf25*16), but still 982840 of 983384 verts have ADC=1 (544 tris).
Cause chain (traced with RR_VU1_TRACE=<run#> prints per-insn `T` lines + `C` clip lines): pc 1d3-1d6 builds vf26 = vf5..vf8 (rows loaded by LQ q4..q7 at pc 274-280) x vf23,
CLIP at 1d7 -> FCAND at 1da -> vi1=1 => ISW.w 0x8000 (ADC) in delay slot 1df. For this 2D "circle fan" batch (UNPACK q0-3 params, q4-5 colour V4-8, q6.. GIF tag then unit-circle points)
vf5..vf8 hold colour/tag/circle-point junk so vf26.w = 0 (denormal 3 flushed) and CLIP flags every vertex. Real HW would flag the same unless the data differs -> verify
whether this batch really expects clip (check which game code emits UNPACK 0x6C04C000/0x6E04C004/0x6C04C006 with 4+2+N qw; the particle UNPACK at particle_sys_render.c:270 is a different batch)
or whether CLIP/FCAND/IBEQ/IBGTZ semantic (clipf shift, FCAND mask 0x3ffff, delay slot) is wrong in vu1_exec.c.

## N2 slice 12 result (iter 55): CLIP made float-correct, no delta
CLIP.xyz now compares as floats (+-|w|, denormals flushed); old int compare was wrong for negatives. Result unchanged: 544 tris of 983k verts.
New trace fact (RR_VU1_TRACE=5): at 1d7 vf26 == 0 (all lanes), clipf=0, vi1=0 at 1da, yet the 1df-delay-slot store still writes ADC 0x8000 (vi10=8000 is the ADC
constant): so the real question is the branch at 1de (IBEQ/IBNE vi1,vi0 `5a0067e9`): check branch polarity/target; an ISW.w of vi10 in the delay slot 1df
(`0a2a27ff`) executes always, the branch should skip the NEXT stores, i.e. verify branch target = pc+1+imm11 (signed) and delay-slot semantics. Also vf26=0 means the matrix rows vf5-8 are not loaded for this batch.

## N2 slice 13 result (iter 56): branch/ADC logic cleared; zero positions are INPUT data
Verified by trace (RR_VU1_TRACE=5 now also prints `D` microcode dump 1c8-1df, vi4/vi2): IBGTZ at 1de is a loop (vi12 counter), 1d9 IBGTZ vi2 skips the clip test only for the
first 2 strip vertices (ADC=0x8000 start-up is CORRECT), later vertices go 1db IBEQ vi1,vi0 -> 1e2 non-clip path. So branches/delay slots/ISW are right; stop suspecting them.
New fact (RR_GS_TRACE=1 prints `[xgk]` per XGKICK + first 20 XYZF words of the 3rd): packets are real fans/strips (nloop 18/56/66, nreg 2 = RGBAQ+XYZF, colour 0x59,0x59,0x66 sane)
but XYZF x/y/z words are 0 for almost all vertices => the transform input is zero: vf5-vf8 (matrix rows, LQ at pc 274-280) / vf23 and circle points read zero from rr_vu1_data.
9/9 ctest.

## N2 slice 14 result (iter 57): XITOP fix, input data proven present
RR_VU1_DUMP at starts 5000-5002 (MSCNT cont=1, tops=base=off=0): rr_vu1_data is NOT zero: q0-q3 = params/2x2 rotation, q4-5 colour (0x59,0x59,0x66,0x38),
q6 GIF tag, q7+ = unit-circle points. So this batch is a 2D circle fan (pos = circle*scale/rot + centre from q0-q3), NOT a vf5-8 4x4 matrix (earlier hypothesis wrong).
Fixed XITOP to read VIF ITOP (rr_vu1_itop) instead of TOP; no delta (still 544 tris, xyzf zero). 9/9 ctest.

## N2 slice 15 result (iter 59): VIF1 BASE/OFFSET were never set -> VU1 batches clobbered the constant area
Root cause of "zero transform input": vu1_init_double_buffer (sends BASE=0x80/OFFSET=0x1C0 via scratchpad VIF packet) was a stub and our vu1_init_all override
skipped it, so base=off=0 and every TOPS-relative UNPACK overwrote absolute q0-q11 (matrix rows vf5-8 that microcode 0x274 LQs). Fix: override
vu1_init_double_buffer.c -> rr_vif_set_double_buffer(0x80,0x1C0) in gs_ot_kick.c, called from vu1_init_all. Also gen_link_support.py now excludes `atoi`.
Result (rr_game 8 s, 1800 kicks): strip tris 544 -> 899,840; ADC verts 982,840 -> 82,936 (of 983k). 733 stubs/74 hit. 9/9 ctest.
Remaining: the logged [xyzf] first words still print 0 (that sample may be the ADC start-up verts / pre-fix print); verify XYZF values are sane screen coords.

## N2 slice 17 result (iter 61): matrix rows vf5-8 are zero because no one uploads them
vu1_exec.c: upper op now reads registers BEFORE the same-pair lower op writes (HW semantics); no delta (900,448 non-ADC verts, x=y=0, 8 s).
Traced run 1: the 1b2 setup jumps to 0x274 and LQs absolute q0..q11 -> vf1..vf12 ONCE; q4-q7 (vf5-8 = transform matrix) are 0 in rr_vu1_data at that point, so vf26=vf5..8*vf23=0
for every later vertex. Nobody uploads the matrix/constants: the producer is the still-STUBBED scratchpad VIF builder (spr_vif_init/_flush/_pack_color_strip/_reset_cursor_c, gs_quad_batch_*, scratchpad 0x70000000).
So the circle-fan chains we see are only part of the picture; the camera/projection upload (UNPACK to q0-q11 before MSCAL) never reaches rr_vu1_data.

## N2 slice 18 result (iter 62): render_flush_dirty_state real -> real in-screen VU1 vertices + GS A+D state
Un-excluded `engine/graphics/renderer/render_flush_dirty_state.c` (added to `src/game/legacy_sources32.txt`, regenerated `src/game/generated32/legacy_stubs.c`). Together with the `spr_vif_*` scratchpad overrides, VU1 constant UNPACKs (matrices/params) and GS A+D DIRECT packets now flow into `gs_ot_kick`.
Result (rr_game 6 s, 1801 kicks): NO fault, 9/9 ctest; `[gsv] nonadc=900448 inscreen=896273 x=[5e73,8238] y=[7d0b,8171]` (was inscreen=0 x=[0,0] y=[0,0]); `DIRECT=272451`, `tex0=208195`, 66 distinct stubs (was 74).

## N3 slice 1 result (iter 63): real game draws its own VU1/GS geometry on screen
- `rr::platform::Video::draw_triangles_2d` added (`include/rr/platform/video.h`, `src/platform/raylib/video_raylib.cpp` with `rlDrawRenderBatchActive()`, `src/platform/null/video_null.cpp`).
- `src/game/overrides/gs_ot_kick.c`: tracks `XYOFFSET_1` (`0x18`), assembles GS primitives (tri/strip/fan/sprite, preserving `adc=1` strip-start vertices) into `rr_gs_tri_verts`, and overrides `gs_swap_buffers` (the frontend frame present boundary; removed from `src/game/generated32/legacy_stubs.c`) to invoke `rr_gs_present()`.
- `tests/rr_game.cpp`: initializes `rr::platform::Video` (640x448, hidden by default unless `RR_WINDOW=1`; supports `RR_SCREENSHOT`, `RR_SCREENSHOT_FRAME`, `RR_MAX_FRAMES`, `RR_NO_VIDEO`) and presents each frame's VU1/GS triangles.
- Result (`RR_MAX_FRAMES=60 RR_SCREENSHOT=build-32/rr_game_frame.png`): NO fault, 9/9 ctest; `frame=38 nonempty=5 tris=608`, total 60 frames / 27 nonempty / 16,416 tris drawn; headless PNG visually verified (two glowing frontend VU1 circle-fan rings rendered on screen); 64 distinct stubs (was 65; `gs_swap_buffers` now real).

## N3 slice 2 result (iter 64): real `prim_draw`, `gs_quad_batch_*`, and `gs_vram_*`
- Un-excluded and compiled 20 pure-C files in `src/game/legacy_sources32.txt` / `src/game/legacy_exclude.txt`: `engine/graphics/prim/prim_draw.c`, `engine/graphics/gs/gs_quad_batch_*.c` (5 files), and `engine/graphics/gs/gs_vram_*.c` (14 files); regenerated `src/game/generated32/legacy_stubs.c` (689 stubs).
- Result: `cmake --build build-32` + `ctest --test-dir build-32`: 9/9 passed (including `rr_legacy_boot`).
- `rr_game.exe`: NO fault; `RR_MAX_FRAMES=60` -> `nonempty=27 tris_drawn=16484` (was `16416`, +68 tris from `prim_draw`); 5 s run -> `frames=818 nonempty=785 tris_drawn=481338`, **59 distinct stubs** (was 64; `prim_draw`, `gs_vram_init/alloc/alloc_texture/shutdown_noop` are now real).

## N3 slice 3 result (iter 65): real `engine/graphics/text/*` + GS VRAM upload (`sceGsSetDefLoadImage`/`sceGsExecLoadImage`)
- Probed and compiled all 40 `engine/graphics/text/*.c` files (0 skipped) into `src/game/legacy_sources32.txt` (1352 total).
- Implemented `src/game/overrides/gs_load_image.c` (`sceGsSetDefLoadImage` / `sceGsExecLoadImage` -> 4 MB host `rr_gs_vram` + per-`dbp` metadata table `rr_gs_vram_images[]`); regenerated `src/game/generated32/legacy_stubs.c` (647 stubs, was 689).
- Result: `cmake --build build-32` + `ctest --test-dir build-32`: 9/9 passed.
- `rr_game.exe`: NO fault; `RR_MAX_FRAMES=60` -> `nonempty=27 tris_drawn=16484`; `RR_GS_TRACE=1` shows 14 real GS uploads (66,480 bytes: font palettes `8x2`/`16x16` PSMCT32 at `0x1500..0x1503` + 6 font glyph atlases PSMT4/4HL/4HH at `0x0e00..0x1074`/`0x00db`); 5 s run -> **40 distinct stubs** (was 59). Top remaining stubs: `fptoui` (208k), `libm_fabsf` (13.7k), `strcasecmp` (1.9k), `pad_get_buttons` (1.9k).

## N3 slice 4 result (iter 66): real game renders 2D UI text & textured quads (main menu visible)
- Implemented `fptoui` and `libm_fabsf` in `src/game/overrides/sdk_math_host.c` and added `strcasecmp` to `LIBC` in `tools/gen_link_support.py`; regenerated `src/game/generated32/legacy_stubs.c` (644 stubs, was 647).
- `src/game/overrides/gs_load_image.c`: keyed `rr_gs_vram_images[]` by `(dbp, psm)` with a linear host pool (prevents `PSMT4HL`/`PSMT4HH` uploads at the same `dbp` from overwriting each other), added `rr_gs_vram_gen` and `rr_gs_decode_tex0()` (4-bit/8-bit/16-bit/32-bit -> RGBA8).
- `src/game/overrides/gs_ot_kick.c`: added GIF **REGLIST** (`flg == 1`) decoding (used by `text_batch_begin`/`text_render_string`), full 64-bit `TEX0_1`, `UV` (`reg 3`), `PRMODE` (`0x1B`), normalized UV/ST in `RrGsTriVert`, and per-triangle `rr_gs_tri_tex0[]`.
- `include/rr/platform/video.h`, `src/platform/raylib/video_raylib.cpp`, `src/platform/null/video_null.cpp`, `tests/rr_game.cpp`: added `u, v` to `Vertex2D`, `TextureHandle tex` to `draw_triangles_2d`, and `tex0` texture caching/batching in `gs_present_frame`.
- Result: `cmake --build build-32` + `ctest --test-dir build-32`: 9/9 passed.
- `rr_game.exe`: NO fault; `RR_MAX_FRAMES=60` -> `nonempty=27 tris_drawn=86840 tex_tris=70360` (was `16484`, 0 textured); headless screenshot `build-32/rr_game_text.png` visually verified: real main menu renders ("1 Player", "2 Player", "Difficulty", "Power-Ups", "Load & Save", "Game Options", "Trophies" + glowing VU1 selector rings); 5 s run -> **37 distinct stubs** (was 40). Note: text is half-height (PS2 640x224 field-mode coordinates in 640x448 window).

## N3 slice 5 result (iter 67): 60 Hz pacing, real pad input, and 2x field-mode Y scaling
- `src/game/overrides/pad_get_type.c`: implemented host pad boundary (`pad_init`, `pad_poll_all`, `pad_get_buttons`, `pad_get_type`, `pad_get_analog_data`, `rr_pad_set_poll_cb`), updating `D_001EF388`/`D_001EF640`/`D_001EF390`/`D_001EF600`; regenerated `src/game/generated32/legacy_stubs.c` (640 stubs, was 644).
- `src/platform/raylib/input_raylib.cpp`: decoupled `kPadCross` from `KEY_UP`/`KEY_W` (Cross = Z/Enter/Space, Triangle = X/Esc/Backspace, Square = C/LShift, Circle = V/LCtrl, D-pad = Arrows/WASD + gamepad D-pad/left stick).
- `src/game/overrides/gs_ot_kick.c`: 2x Y scaling `(vs[i]->y - oy) * 2.0f` for PS2 640x224 NTSC field-mode coordinates in the 640x448 window.
- `tests/rr_game.cpp`: wired `rr::platform::Input` into `rr_pad_set_poll_cb`, added `RR_PACING=1` / `RR_WINDOW=1` 60 Hz vsync pacing + clean window close, and `RR_INPUT_SCRIPT` (`<frame>:<btn>`) for headless navigation tests.
- Result: `cmake --build build-32` + `ctest --test-dir build-32`: 9/9 passed.
- `rr_game.exe`: NO fault; `RR_PACING=1 RR_MAX_FRAMES=60` runs at 60 Hz (~1.54 s incl. startup); `RR_INPUT_SCRIPT="100:down,130:down"` headless screenshot `build-32/rr_game_menu2.png` visually verified: full-height main menu renders and cursor moves from "1 Player" to "Difficulty" with updated bottom prompt bar; 4 s run -> **34 distinct stubs** (was 37; `pad_init`/`pad_poll_all`/`pad_get_buttons` now real).

## N3 slice 6 result (iter 68): real 3D car-select showroom renders through VU1/GS
- `tools/legacy_common.py`: stripped `ARGS_HI0()` MIPS `pcpyld` macro so `game/frontend/frontend_screen_car_select.c` compiles cleanly (added to `src/game/legacy_sources32.txt`; regenerated `src/game/generated32/legacy_stubs.c` -> 639 stubs, was 640); initialized file-scope `register ... __asm__("$28")` globals to `0x001F16F0` (`$gp`) instead of `0` (fixes 4 files: `frontend_cam_update.c`, `frontend_render_3d_scene.c`, `actor_snap_to_track.c`, `race_clear_globals.c`).
- `tools/gen_link_support.py`: sign-extended 16-bit `$gp` offsets (`0x8000..0xFFFF`) in `resolve_addr()` so `g_scene_mgr_gp` (`D_000099B8`) resolves to `0x001EB0A8` (matching `g_scene_mgr`) instead of `0x001FB0A8`.
- `src/game/overrides/stream_voice_step_slot.c`: safe no-op override returning `0` while IOP/SPU2 voice stream banks are unloaded (`engine/stream/stream_voice_step_slot.c` excluded).
- Result: `cmake --build build-32` + `ctest --test-dir build-32`: 9/9 passed.
- `rr_game.exe` (`RR_INPUT_SCRIPT="100:cross,160:cross,220:cross,280:cross,340:cross,400:cross"`): NO fault; navigates Main Menu -> 1 Player -> Single Race -> **3D Car Select Showroom** (`frames=406 nonempty=373 tris_drawn=2,070,505`, 7,192 tris/frame); headless screenshot `build-32/rr_game_car.png` visually verified (3D hanging car-lift platform, padlock, glowing ring, prompt bar rendered by the game's own VU1/GS path); 36 distinct stubs hit.

## N3 slice 7 result (iter 69): Z-buffer + GS blend state + real `RR_HandleCtos` (past Car Select & Track Select)
- Added 24-bit PS2 Z (`float z` in `Vertex2D` / `RrGsTriVert`, mapped to `[-0.99, +0.99]` for Raylib 2D ortho) and tracked GS `TEST_1` (`0x47`), `ZBUF_1` (`0x4E`), `ALPHA_1` (`0x42`), and `PRIM.ABE` in `src/game/overrides/gs_ot_kick.c`, `include/rr/platform/video.h`, `src/platform/raylib/video_raylib.cpp`, and `tests/rr_game.cpp`. Headless screenshot `build-32/rr_game_zbuf.png` visually verified: 3D car-select showroom lift, curtain, and glowing ring now render solidly with proper depth occlusion and alpha/additive blending.
- Compiled real `engine/audio/RR_HandleCtos.c` (added to `src/game/legacy_sources32.txt`; regenerated `src/game/generated32/legacy_stubs.c` -> 638 stubs, was 639) and updated `src/game/overrides/stream_voice_step_slot.c` to run real stream-slot stepping when `entry->unk_2c != NULL` (guarded for NULL in frontend).
- Result: `cmake --build build-32` + `ctest --test-dir build-32`: 9/9 passed.
- `rr_game.exe` (`RR_INPUT_SCRIPT="100:cross,160:cross,220:cross,280:left,300:left,320:left,360:cross,420:cross,480:cross"`): NO fault; navigates Main Menu -> 1 Player -> Single Race -> Car Select (3x `left` picks unlocked Rookie car) -> Track Select -> leaves `game_wait_load_and_enter_race` (`RR_GsSyncPathZero` dropped from 5,699,046 to 725; 39 distinct stubs, was 42). New stopping point: spins in `game_mode_shutdown` -> `stream_sys_shutdown+0xa3` (`frames=432 nonempty=397 tris_drawn=1,895,185`).

## N3 slice 8 result (iter 70): real game enters and renders the SE1 3D race through VU1/GS
- `src/game/overrides/stream_sys_shutdown.c` (excluded `engine/stream/stream_sys_shutdown.c` and `engine/stream/stream_drain_reads.c` from `src/game/legacy_sources32.txt` + `src/game/legacy_exclude.txt`): pumps `rr_cd_poll()` inside `while (D_001EF9D5 != 0)` so single-threaded host CD completion clears the in-flight flag instead of spinning forever on mode transition.
- `src/game/overrides/hud_player_init.c` (excluded `game/hud/hud_player_init.c`): replaces MIPS `LIVE_A0()` register-pass macro with explicit `s0` argument and matches `fix_float_arg_order` (`hud_anim_mgr_set_origin(x, y, z, mgr)`).
- Result: `cmake --build build-32` + `ctest --test-dir build-32`: 9/9 passed.
- `rr_game.exe` (`RR_INPUT_SCRIPT="100:cross,160:cross,220:cross,280:left,300:left,320:left,360:cross,420:cross,480:cross"`): NO fault, `EXIT=0`; navigates Main Menu -> 1 Player -> Single Race -> Car Select -> Track Select -> `game_mode_shutdown` -> **`game_run_race_mode` (SE1 3D Race)** (`RR_MAX_FRAMES=520 nonempty=482 tris_drawn=4,249,097 tex_tris=643,140`; ~27,734 tris/frame in race). Headless screenshot `build-32/rr_game_race_se1.png` (`frame=468 nonempty=430 tris=27734`) visually verified: 6 cars on the SE1 starting grid, track, grandstands, hills, sky, and car shadows rendered natively by the game's own VU1/GS path.

## N3 slice 9 result (iter 71): real `tex_bank_load` + dual GS contexts + `PRMODE`/`PRMODECONT` + VIF1 `STMASK`
- Replaced the old scaffold `src/game/overrides/tex_bank_load.c` with the real `ps2-decomp/src/engine/graphics/texture/tex_bank_load.c` (un-excluded in `src/game/legacy_exclude.txt`, added to `src/game/legacy_sources32.txt`; added `gs_vram_init` to `tests/exp_legacy_race.cpp` so `rr_legacy_autosteer` passes). Bumped `src/game/overrides/gs_load_image.c` pool to 32 MB / 4096 upload slots (1,033 real `txf` mip/CLUT uploads now populate `rr_gs_vram`).
- `src/game/overrides/gs_ot_kick.c`: added dual GS contexts (`TEX0_1/2`, `XYOFFSET_1/2`, `ALPHA_1/2`, `TEST_1/2`, `ZBUF_1/2` indexed by `CTXT`), `PRMODECONT` (`0x1A`) + `PRMODE` (`0x1B`), and VIF1 `STMASK`/`STROW`/`STCOL` (`0x20`/`0x30`/`0x31` + `UNPACK` `M`-bit).
- Result: `cmake --build build-32` + `ctest --test-dir build-32`: 9/9 passed.
- `rr_game.exe` (`RR_MAX_FRAMES=475 RR_SCREENSHOT=build-32/rr_game_race_tex6.png`): NO fault; `tex_tris` jumped from `633,922` to **`2,679,868` / `3,027,723` (88.5% overall, ~100% of race triangles)**; sky/cloud textures visibly render in `rr_game_race_tex6.png`, while track/car triangles still appear bright/solid (investigate `q` in `ST` + `rr_gs_decode_tex0` `PSMT4`/`PSMT8` CLUT/pixel decode).

## N3 slice 10 result (iter 72): crisp textured SE1 track, fences, hills, and cars via `rlBegin`/`rlSetTexture` + `PSMT8` 16-bit CLUT fix
- `src/platform/raylib/video_raylib.cpp`: fixed `rlSetTexture(rl_tex_id)` being called before `rlBegin(RL_TRIANGLES)` right after `rlDrawRenderBatchActive()` (which resets batch mode to `RL_QUADS`, so `rlBegin(RL_TRIANGLES)` started a new draw call bound to Raylib's default 1x1 white texture). Swapping to `rlBegin(RL_TRIANGLES); rlSetTexture(rl_tex_id);` binds the decoded GS texture to every 3D triangle batch.
- `src/game/overrides/gs_load_image.c`: added `cpsm == 2` (16-bit `PSMCT16` CLUT) decoding for `PSMT8` (`0x13`/`0x1B`), `TEXA` alpha (`TA0=0x80` opaque, `TA1=0x40` half, `AEM=1` black=0), and `TEX0.TCC == 0` opaque alpha override.
- Result: `cmake --build build-32` + `ctest --test-dir build-32`: 9/9 passed.
- `rr_game.exe` (`RR_GAME_SECONDS=35 RR_MAX_FRAMES=475 RR_SCREENSHOT=build-32/rr_game_race_tex8.png`): NO fault; `frame=468 nonempty=430 tris=27734 tex_tris=2,451,886` (`2,640,011` / `2,989,729` total); headless screenshot `build-32/rr_game_race_tex8.png` visually verified: crisp textured asphalt road with lane markings, grass hills, wooden fences, utility poles, and colored cars on the SE1 starting grid.

## N3 slice 11 result (iter 73): GS `FRAME_1`/`FRAME_2` `FBMSK` masking removes white foreground artifact + ranged `RR_INPUT_SCRIPT`
- `src/game/overrides/gs_ot_kick.c`: tracked GS `FRAME_1` (`0x4C`) and `FRAME_2` (`0x4D`) per context and skipped emitting triangles when `((gsx.frame[ctxt] >> 32) & 0x00FFFFFFu) == 0x00FFFFFFu` (PS2 RGB-write-masked Z/alpha pass that drew the giant white foreground column on the left of `rr_game_race_tex8.png`).
- `tests/rr_game.cpp`: extended `RR_INPUT_SCRIPT` to accept `<start>-<end>:<btn>` hold ranges (e.g. `460-520:cross,490-515:right`) in addition to 3-frame `<frame>:<btn>` taps.
- Result: `cmake --build build-32` + `ctest --test-dir build-32`: 9/9 passed.
- `rr_game.exe` (`RR_MAX_FRAMES=520 RR_SCREENSHOT=build-32/rr_game_race_drive.png RR_SCREENSHOT_FRAME=478 RR_INPUT_SCRIPT="100:cross,160:cross,220:cross,280:left,300:left,320:left,360:cross,420:cross,460-520:cross,490-515:right"`): NO fault; `frame=516 nonempty=478 tris=27560 tex_tris=3,779,187` (`4,257,261` total tris, `3,886,687` textured); headless screenshot `build-32/rr_game_race_drive.png` visually verified: giant white foreground quad is completely gone, all 6 cars on the SE1 starting grid + track + median + hills + fences render cleanly. Note: frame 516 is still inside the pre-race 3-2-1-GO countdown (~50 frames into race); race rendering runs ~0.5 s/frame in headless unpaced mode (profile/optimize `gs_present_frame` / `vu1_exec` if needed to reach post-countdown driving quickly).

## N3 slice 12 result (iter 74): real game completes 3-2-1-GO countdown and drives down SE1 under pad throttle/steer
- Root causes fixed: (1) `scePadGetState` stub returned `0` (`scePadStateDiscon`), causing `race_check_pause_and_finish` to auto-pause the race on frame 1 (`D_001F2145 = 0`); implemented `scePadGetState` returning `6` (`scePadStateStable`) in `src/game/overrides/pad_get_type.c`. (2) `race_poll_player_inputs` was stubbed; compiled real `engine/platform/pad/race_poll_player_inputs.c` (added to `src/game/legacy_sources32.txt`, removed `scePadGetState` and `race_poll_player_inputs` from `src/game/generated32/legacy_stubs.c` -> 636 stubs, was 638).
- Performance & profiling: enabled `-O2` on `vu1_exec.c`, `gs_ot_kick.c`, and `gs_load_image.c` in `CMakeLists.txt` (race frame time dropped ~350 ms/f -> ~150-165 ms/f; `present` is only 2-4 ms/f) and added `RR_PROFILE=1` to `tests/rr_game.cpp`.
- Result: `cmake --build build-32` + `ctest --test-dir build-32`: 9/9 passed.
- `rr_game.exe` (`RR_MAX_FRAMES=750 RR_SCREENSHOT=build-32/rr_game_se1_driving.png RR_SCREENSHOT_FRAME=700 RR_INPUT_SCRIPT="100:cross,160:cross,220:cross,280:left,300:left,320:left,360:cross,420:cross,460-750:cross,620-680:right"`): NO fault, `EXIT=0`, `ELAPSED_SEC=55.35`; `a55=-1` (unpaused), player car accelerates past countdown and steers down SE1 (`car=(112.5,0.1,-151.4)` at f=450 -> `(111.5,0.1,-153.8)` at f=570 -> `(108.5,1.0,-177.7)` at f=720 -> `(102.3,0.5,-173.2)` at f=750; `tris_drawn=5,432,863`, `tex_tris=4,827,238`). Headless screenshot `build-32/rr_game_se1_driving.png` visually verified: player's textured car airborne off the SE1 road over the grassy hills and fences.

## N3 slice 13 result (iter 75): in-race HUD renders (timers, lap counter, position, countdown, opponent gap)
- Root cause fixed: Raylib's 2D `BeginDrawing()` projection uses `rlOrtho(0, w, h, 0, 0.0f, 1.0f)` (`near=0, far=1`, where `z_ndc = -2*z_eye - 1`), so `z_eye` must lie in `[-1.0, 0.0]`. The previous Z mapping `((z & 0xFFFFFF) / 16777215.0f) * 1.98f - 0.99f` mapped the entire near half of PS2 24-bit Z (`z > 0x800000`, including all 2D HUD sprites at `z = 0xFFFFFF` -> `z_eye = +0.99f` -> `z_ndc = -2.98`) outside the OpenGL near clip plane, hardware-clipping the entire HUD even with depth test disabled.
- `src/game/overrides/gs_ot_kick.c`: remapped 24-bit PS2 Z to `[-0.995, -0.005]` (`((z & 0xFFFFFFu) / 16777215.0f) * 0.99f - 0.995f`).
- `tests/rr_game.cpp`: added `bc8`, `D_001F21BC`, and `hud=(mgr,c46,c47,vis)` to `RR_PROFILE=1` output.
- Result: `cmake --build build-32` + `ctest --test-dir build-32`: 9/9 passed.
- `rr_game.exe`: NO fault; headless screenshots `build-32/rr_game_hud_488.png` (`frame=488`, `tris=10,996`: `Lap: 00:00.00`, `Total: 00:00.00`, `8/8`, `1/3`, `-00.7 Van Itty`, red `2` countdown) and `build-32/rr_game_hud_driving.png` (`frame=603`, `tris=14,833`: live `Lap: 00:02.25`, `Total: 00:02.25`, `7/8`, `1/3`, `-00.1 Buck Shot`) visually verified.

## N3 slice 14 result (iter 76): real `game/hud/minimap/*` compiled & minimap track outline renders
- Probed and compiled all 11 `game/hud/minimap/*.c` files (0 skipped) into `src/game/legacy_sources32.txt` (1363 total); added `"fwrite"` to `LIBC` in `tools/gen_link_support.py` (prevents `-O2` `fprintf`->`fwrite` from being shadowed by a recursive stub) and regenerated `src/game/generated32/legacy_stubs.c` (**625 stubs**, was 636).
- Result: `cmake --build build-32` + `ctest --test-dir build-32`: 9/9 passed.
- `rr_game.exe` (`RR_MAX_FRAMES=605 RR_SCREENSHOT=build-32/rr_game_minimap.png RR_SCREENSHOT_FRAME=560`): NO fault; `frame=598 nonempty=560 tris=16218 tex_tris=3673007` (`4,534,884` total tris); headless screenshot `build-32/rr_game_minimap.png` visually verified: SE1 track minimap outline renders in the bottom-left above `1/3`.
- Root cause found for missing tachometer (`hud_draw_element` / `hud_tach_draw_*` -> `prim_draw`): `src/game/overrides/gs_ot_kick.c:340` aligns `p` to 16 bytes on VIF `DIRECT` (`0x50`/`0x51`), which skips 8 bytes past `prim_draw`'s unaligned `FLUSH`+`DIRECT` GIFtag and drops every `prim_draw` packet. Removing that alignment enables `prim_draw` (+137k tris), but also reveals a fullscreen 512x448 white `SPRITE` quad at `x=[0,512]` (likely a post-process / VRAM self-blit or `TBP0` framebuffer copy with `z != 0`); inspect/filter that quad next.

## N3 slice 15 result (iter 77): real game renders full tachometer/speedometer + minimap car markers cleanly
- `src/game/overrides/gs_ot_kick.c`: removed the bogus 16-byte alignment on VIF `DIRECT` (`0x50`/`0x51`) so `prim_draw`'s unaligned `FLUSH`+`DIRECT` GIF packets execute; implemented GS `ALPHA_1`/`ALPHA_2` `C == 2` (`FIX` alpha from bits 32..39) so screen-tint/vignette passes use `FIX` instead of opaque `vertex.a` (eliminating the opaque olive-green `x=[0,512]` wall).
- `tests/rr_game.cpp`: skipped `t0 != 0 && th.id == 0` (un-uploaded framebuffer/feedback self-blits like the `TBP0=0x0700` motion-blur quad that fell back to Raylib's 1x1 white texture).
- Result: `cmake --build build-32` + `ctest --test-dir build-32`: 9/9 passed.
- `rr_game.exe` (`RR_MAX_FRAMES=605 RR_SCREENSHOT=build-32/rr_game_tach3.png RR_SCREENSHOT_FRAME=560`): NO fault; `frame=562 nonempty=560 tris=16440 tex_tris=3312189` (`4,704,992` total tris, `3,879,618` textured); headless screenshot `build-32/rr_game_tach3.png` visually verified: crisp textured SE1 road/hills/sky/fences + full tachometer/speedometer (`030 MPH`, RPM arc, red needle, gear shifter, metallic bezel) + full minimap with red/blue car markers + HUD timers/lap/position/gap.

## N3 slice 16 result (iter 78): full 640x448 aspect via GS `FRAME_1`/`FRAME_2` `FBW` X-scaling
- `src/game/overrides/gs_ot_kick.c`: read `FBW = (gsx.frame[ctxt] >> 16) & 0x3Fu` in `gs_emit_tri` and scale X by `640.0f / (float)(fbw * 64u)` when `0 < fbw < 10` (`FBW=8` -> `1.25x` for 512px race framebuffer; `1.0x` for 640px frontend).
- Result: `cmake --build build-32` + `ctest --test-dir build-32`: 9/9 passed.
- `rr_game.exe`: NO fault; frontend (`RR_MAX_FRAMES=60`, `build-32/rr_game_aspect_fe.png`, `frame=41`, `4,008` tris) and SE1 race (`RR_MAX_FRAMES=605`, `build-32/rr_game_aspect_race.png`, `frame=562`, `16,444` tris, `4,688,223` total tris, `3,858,455` textured) both visually verified: SE1 race now fills the entire 640x448 viewport edge-to-edge with no right-edge strip, and all HUD elements (timers, position, minimap, gap, tachometer) align properly.

## N3 slice 17 result (iter 79): real PS2 IPU IDEC decoder renders frontend `bimg` & `.LSC` artwork
- `src/game/overrides/ipu_decode_image.c` (added to `-O2` overrides in `CMakeLists.txt`): implemented a standalone C99 PS2 IPU `IDEC` intra-frame decoder reusing `ps2-decomp/ps2tr/ipu_tables.h` (`ipum` header + 1-byte `IPU_CTRL`/DTD + MPEG-2 intra macroblocks with `mb > 0` MBAI -> 8x8 IDCT -> YCbCr 4:2:0 to RGBA32), allocating GS VRAM via `gs_vram_alloc(D_001F0260, alloc_size)` and uploading into host `rr_gs_vram` via `sceGsSetDefLoadImage` / `sceGsExecLoadImage`.
- Result: `cmake --build build-32` + `ctest --test-dir build-32`: 9/9 passed.
- `rr_game.exe` (`RR_MAX_FRAMES=60 RR_SCREENSHOT=build-32/rr_game_ipu_fe.png RR_SCREENSHOT_FRAME=40`): NO fault; both `FE.LSC` (`512x448`, `dbp=0x1549`) and frontend `bimg` (`512x448`, `dbp=0x2818`) decode `896/896` macroblocks with `err=0`; headless screenshot `build-32/rr_game_ipu_fe.png` (`frame=41`, `4,008` tris, `26,796` tex_tris) visually verified: full Rumble Racing main menu background artwork ("RUMBLE RACING", "EA GAMES" logo, "MAIN MENU" banner, sunset sky/hills, concentric rings) renders crisply behind the menu.

## N3 slice 18 result (iter 80): Pause Menu + Quit Race -> `game_mode_shutdown(0)` -> Return to Main Menu
- Root cause fixed: `ps2-decomp/src/game/hud/hud_pause_get_menu_layout.c` declared `extern void strcpy(u64 dst, u32 src);` — on i686 cdecl, `u64` takes two 32-bit stack slots, shifting `src` to slot 3 and passing `0x00000000` as `src` (`FAULT 0xc0000005` reading `0x00000000` inside CRT `strcpy` when opening the Quit Race confirmation dialog). Fixed in `tools/legacy_common.py` (`prep(..., mode32=True)` rewrites it to `extern void strcpy(u32 dst, u32 src);`).
- Result: `cmake --build build-32` + `ctest --test-dir build-32`: 9/9 passed.
- `rr_game.exe` (`RR_MAX_FRAMES=750 RR_SCREENSHOT=build-32/rr_game_after_quit.png RR_SCREENSHOT_FRAME=730 RR_INPUT_SCRIPT="100:cross,160:cross,220:cross,280:left,300:left,320:left,360:cross,420:cross,550:start,570:down,580:down,590:down,600:down,620:cross,640:left,660:cross"`): NO fault; full lifecycle verified — Boot -> Main Menu -> 1P Single Race -> Car Select -> Track Select -> SE1 3D Race -> **Pause Menu** (`rr_game_pause.png`) -> **Quit Race (Yes)** -> `game_mode_shutdown(0)` -> **Return to Main Menu** (`rr_game_after_quit.png`, `frame=733 nonempty=730 tris=4,128`, total `6,600,138` tris, `3,363,537` textured).
- Regression noticed in `rr_game_pause.png`: SE1 track/hill textures appear speckled/corrupted since iter 79 (`ipu_decode_image.c` allocates `gs_vram_alloc` for `SE1.LSC` while `ipu_image_free` is still a stub, likely colliding in `rr_gs_vram_images[]` or overflowing the 32 MB `rr_gs_pool`).

## N3 slice 19 result (iter 81): SE1 texture corruption fixed via real `ipu_image_free` + `floor`/`ceil`/`cos`/`sin` in `LIBC`
- Compiled real `ps2-decomp/src/engine/video/ipu_image_free.c` (added to `src/game/legacy_sources32.txt`; 1,364 legacy sources) so 1 MB `512x448` IPU GS VRAM blocks (`FE.LSC`, `bimg`, `SE1.LSC`) are properly freed via `gs_vram_free(D_001F0260, ...)` instead of exhausting GS VRAM before SE1 `txf` uploads.
- Added `"floor"`, `"ceil"`, `"cos"`, `"sin"` to `LIBC` in `tools/gen_link_support.py` (preventing `legacy_stubs.c` from shadowing CRT `floor()` used by `ipu_idct_8x8` in `ipu_decode_image.c`, which turned IPU images solid green `0x009a0080`) and regenerated `src/game/generated32/legacy_stubs.c` (**624 stubs**, was 625).
- Result: `cmake --build build-32` + `ctest --test-dir build-32`: 9/9 passed.
- `rr_game.exe`: NO fault; both frontend Main Menu (`build-32/rr_game_fe_ok.png`, `frame=41`, `4,008` tris, `26,796` tex_tris: full Rumble Racing sunset artwork + logos) and SE1 3D race (`build-32/rr_game_se1_ok.png`, `frame=562`, `16,432` tris, `3,341,457` tex_tris, `035 MPH`: crisp textured asphalt road, hills, fences, trees, sunset clouds, tachometer, minimap, HUD) visually verified clean with zero texture corruption.

## N3 slice 20 result (iter 82): real `engine/audio/*` + PS2 SPU2 ADPCM (VAG) SFX playback via miniaudio
- Probed and compiled all 77 EE-side `engine/audio/*.c` files (101 ok / 0 skipped; 23 `audio_iop_*`/`audio_poll_iop_reply` replaced at the IOP SDK boundary; 1,441 legacy sources total) and regenerated `src/game/generated32/legacy_stubs.c` (**535 stubs**, was 624 — 89 stubs eliminated).
- Implemented `src/game/overrides/audio_iop_host.c`: host IOP audio boundary (`audio_iop_init`, `audio_iop_shutdown`, `audio_poll_iop_reply`, `audio_iop_submit`), `Cvkh`/`Cvkb`/`Cshd` bank capture, `0xCC0` command buffer parsing (`0x21` UI SFX, `0x13` 2D SFX, `0x14` 3D SFX), Sony PS2 SPU2 ADPCM (VAG) decoder, and a lock-protected 32-voice stereo float mixer (`rr_audio_mix`).
- Added `Audio::set_mix_callback` (`include/rr/platform/audio.h`, `src/platform/miniaudio/audio_miniaudio.cpp`) and wired `rr::platform::Audio` into `tests/rr_game.cpp` (48 kHz stereo; `RR_NO_AUDIO=1` disables, `RR_AUDIO_TRACE=1` logs banks/SFX).
- Result: `cmake --build build-32` + `ctest --test-dir build-32`: 9/9 passed.
- `rr_game.exe` (`RR_MAX_FRAMES=160 RR_AUDIO_TRACE=1 RR_INPUT_SCRIPT="100:down,120:down,140:cross"`): NO fault; `[audio] miniaudio ready (48000 Hz stereo)`, `[audio-play] sfx=70 bank=0x32 idx=1 vag_off=0x5b0 samples=2408 rate=22050` (x2), `[audio] banks=(cvkh=8,cvkb=8,cshd=2) cmd_bufs=130 cmds=4 sfx2d=2 sfx3d=0 voices=2 pcm_frames=72480`.

## N3 slice 21 result (iter 83): in-race 3D SFX, persistent 3D channels, and 8-car engine RPM loops
- `src/game/overrides/audio_iop_host.c`:
  - Added VAG loop-start/loop-end detection (`flags & 0x04`, `flags & 0x02`) in `rr_decode_vag` and seamless loop wrapping in `rr_audio_mix`.
  - Added 3D listener tracking (`op == 0x1B`), distance attenuation + stereo panning (`rr_audio_calc_3d_gain`), one-shot 3D SFX (`op == 0x03`, `audio_cmd_play_3d_sfx`), persistent 3D looping channels (`op == 0x1C` start/update/stop), and pause/reset opcodes (`0x04`/`0x05`/`0x0F`/`0x11`).
  - Added per-frame 8-car engine RPM loop playback from `buf[0x14] != 0` + `buf + 0xA40 + r * 0x40` (`Cvkh`/`Cvkb` engine banks `0x2..0x7`, RPM-driven pitch modulation + 3D stereo gain).
- Result: `cmake --build build-32` + `ctest --test-dir build-32`: 9/9 passed.
- `rr_game.exe` (`RR_MAX_FRAMES=580 RR_AUDIO_TRACE=1` into SE1 race): NO fault; 8 persistent 3D SE1 track SFX channels (`bank=0x33`, `sfx=229/231/233/240`, `tag=1..8`, `loop=1`) and all 8 car engine RPM loops (`racer=0..7`, `bank=0x2..0x7`, `32k-98k` samples, `loop_start=28/56/84`) decode and mix cleanly; `[audio] banks=(cvkh=16,cvkb=16,cshd=4) cmd_bufs=558 cmds=310 sfx2d=10 sfx3d=8 voices=26 pcm_frames=1290240` (was `sfx3d=1 voices=10`).

## N3 slice 22 result (iter 84): real `.TRK`/`.AV` stereo `VAGM` background music & `VAGB`/`VAGM-A` commentary streaming
- Root cause fixed: `rr_cd_poll()` was only called from `gs_wait_vsync()` (used during loading), not from `gs_swap_buffers()` (the per-frame boundary in frontend and race loops), leaving `D_001EF9D5` (`inflight=1`) stuck forever on the very first `0x1f8c000` music read. Calling `rr_cd_poll()` inside `gs_swap_buffers()` in `src/game/overrides/gs_ot_kick.c` unblocks continuous CD streaming.
- `src/game/overrides/audio_iop_host.c`: implemented persistent-state streaming VAG ADPCM decoding (`rr_decode_vag_stream_ch`) and lock-protected stereo PCM ring buffers (`g_music_ring` @ 44.1 kHz, `g_speech_ring` @ 22.05 kHz / header rate) for `audio_iop_submit` kinds `3` (stereo `VAGM` music), `4` (`VAGB` commentary), and `7` (`VAGM-A` speech), calling `stream_chunk_release_enqueue()` on each submitted chunk, plus real `audio_iop_music_ring_count`/`free_slots`/`reset`, `audio_iop_speech_ring_free_slots`/`reset`, `0x01`/`0x02`/`0x18` command opcodes, and `rr_audio_get_stream_stats()` (printed in `tests/rr_game.cpp`).
- Result: `cmake --build build-32` + `ctest --test-dir build-32`: 9/9 passed.
- `rr_game.exe` (`RR_MAX_FRAMES=560 RR_AUDIO_TRACE=1` into SE1 race): NO fault; **86 stereo `VAGM` music chunks (`1,839,712` stereo frames = ~41.7 s)** stream, decode (`21,392` frames/chunk), and mix into miniaudio across frontend (`FE2.TRK`) and SE1 race (`SE.AV`); `[audio] banks=(cvkh=16,cvkb=16,cshd=4) cmd_bufs=538 cmds=275 sfx2d=10 sfx3d=8 voices=28 streams=(music=86/1839712f,vagb=0,speech=0/0f) pcm_frames=1604160`.

## Iter 87 finding (no code change)
- MPEG-2 WIP files (mpeg2_decode.hpp, test_mpeg2.cpp) do NOT exist on disk; item 1 is a from-scratch decoder (big, cosmetic).
- Item 2 diagnosis: FE.LSC decodes fine (`RR_GS_TRACE=1`: `[ipu] 512x448 mbs=896/896 err=0`, uploaded dbp=0x1549), but frame 10 of
  rr_game still shows tris=2 tex_tris=0. frontend_show_loadscreen's loop never reads GP32(0x142c) for drawing. Tried adding
  `ui_draw_wave_background(0x800)` (as frontend_play_intro_movies does): NO effect, that function draws D_001F2B1C (bimg), not 0x142c. Reverted.
  The decomp loop likely dropped the textured-quad draw (prim_draw(6,...) uses p20 w/ TME?). Next: find who consumes GP32(0x142c)
  (grep gp-relative lw with offset 0x142c in the disasm / ps2-decomp asm) or the original func_00183440 asm in ps2tr to see the missing draw.

## Next
0. (iter 106 measurement: real game with the 6-cross script, 15 s: NO fault, 511 gs-present frames (509 nonempty, 2.98M tris, car-select showroom), 21 one-shot stubs only (no per-frame stub hits left besides none >1). Next: the real game reaches the race: drive past car select with more cross presses, find the first fault/stub in race load.) (iter 105 DONE: func_00168170 decoded from asm = render-obj shadow init (allocs shadow_obj_alloc into obj+0x7C when sub && flags&0x11==0x11, copies sub+0x40 qword, scale*1.3; VU0 vmulx result at shadow+0x25C0 zeroed, vf11 not modelled): src/game/overrides/render_obj_shadow_init.c; stub x271 gone; 15 s run with cross script = 2901 gs-present frames, no fault, 10 stub-called lines. Next: the real game reaches the car-select/race: check 'ico ' chunks fill ctx+0x97C, then re-measure top stubs FlushCache/RR_GsSyncPathZero.) (iter 104 DONE: func_001AC3F0 = audio_set_channel_volume(ch,vol) now a no-op override (src/game/overrides/audio_set_channel_volume.c); 15 s = 657 frames, no fault; top stubs FlushCache 857, RR_GsSyncPathZero 650, func_00168170 271 (tail callee of func_00168230 render-obj init, body unknown: no asm in ps2-decomp, use ghydra/pcsx2 to identify). Next: identify func_00168170, then check 'ico ' chunks fill ctx+0x97C.) (iter 103 DONE: real fmod via CRT, dropped from link stubs: 380k stub hits gone; 15 s = 664 frames, 21 stubs, no fault; top stubs now FlushCache 913, func_00168170 285, func_001AC3F0 125.) Next: make the real game reach the FE main menu: stub func_00168170/func_001AC3F0 (identify), then check 'ico ' chunks fill ctx+0x97C. Older note (iter 102) The boot screen (memcard_boot_screen_update, on_frame of frontend_run_screen) WAITS FOR A CROSS PRESS; headless runs sat there with only MC_STATE.LSC opened. With `RR_INPUT_SCRIPT="300-304:cross,400-404:cross,500-504:cross,600-604:cross"` (existing rr_game input script) the real game now opens DATA/FEND/FE2.TRK and FE.LSC (RR_CD_TRACE) and runs frontend_update_frame; 15 s = 660 frames (slower: 3.2M tris), 22 stubs. No fault. Top stub now `fmod` x380k/15 s (libm stub returns 0: add real fmod to sdk_math_host.c / drop from link stubs, then re-run gen_link_support.py), then func_00168170 (277), func_001AC3F0 (125), FlushCache. Next: make the real game reach the FE main menu: replace fmod stub, then check whether 'ico ' chunks from FE2.TRK now fill ctx+0x97C (drop rr_force_save fill_icons) and RR_FORCE_SAVE writes real icons.
1. (cosmetic, large) MPEG-2 decoder for `.FLM` intro movies, see iter 86 demux notes.
