# Progress Checklist (source of truth for phase status)

Mark `[x]` when done and validated; add the date/commit in parentheses. Details of each phase: `docs/MIGRATION_PLAN.md` Section 4.

## Revised roadmap (2026-12-05): real game + GS backend — see docs/MIGRATION_PLAN.md Section 4a
- [~] N1 — Real boot: `game_main` runs natively (rr_game, build-32); ranked stub-hit list + first blocker recorded (slice 1 done 2026-12-05: blocker = stubbed CD layer, spins in game_wait_load_and_enter_race)
- [ ] N2 — SDK boundary: CD/file I/O, sceSif/IOP RPC, pad, vsync/timers, threads -> game reaches frontend loop
- [ ] N3 — GS backend v1: DMA-kick hook, GIF + GS regs + GS local memory -> 2D frontend/loading screens drawn by the game
- [ ] N4 — VIF1 + native VU1 interpreter -> 3D menus and SE1 race render through the game's own path
- [ ] N5 — Playable: pad, FMV, audio, oracle bug fixing, GLSL for hot VU1 programs

(M-phases below: history / reusable pieces. M3 scaffold `rr_legacy_exp --race/--view` frozen 2026-12-05.)

## M0 — Platform Foundation
- [x] Raylib integrated via CMake (`RR_VIDEO_BACKEND=RAYLIB`) (2026-12-04)
- [x] `miniaudio.h` vendored in `third_party/miniaudio/`
- [x] `include/rr/platform/\{video,audio,input,fs,media,time}.h` expanded (opaque handles)
- [x] `src/platform/raylib/\{video_raylib,input_raylib}.cpp`
- [x] `src/platform/miniaudio/audio_miniaudio.cpp`
- [x] `src/platform/common/\{fs_native,time_native}.cpp` (PS2 path normalization, case-insensitive)
- [x] Base GLSL shader (2026-12-05) (PS2 color scale, alpha test, fog, blend modes)
- [x] Done criteria (user-confirmed 2026-12-05): window 1280x720@60, cube + quad + RenderTarget, test tone, input, `--disc-dir` check

## M1 — Asset pipeline & 3D viewer
- [x] 4CC chunk container parser (native 64-bit): `rr::engine::parse_chunk_file`, LZ `Rdat`, all 16 .TRK parse clean (2026-12-05). TODO: dispatch-by-tag glue + `script_eval` load conditions
- [x] `txf` decoder: PSMT4/PSMT8/CT32/CT16/CT24 -> RGBA8, CLUT swizzle, TEXA (2026-12-05); all 16 TRK decode (~1.5k textures), `--dump-txf` PNG dump. TODO: `txf2` (RR_HandleTxf2), PSMT4HL/HH if any bank needs them
- [x] `obf` tree parser + VIF strip geometry (`rr::engine::obf_parse`, SE1 obf: 738 nodes / 249,025 verts, validated by top-down plot) (2026-12-05)
- [x] `o3d`/`o3da` container walker (`rr::engine::o3d_parse`), second obf geometry format B (lit objects: normals+pos+ST); all o3d in SE1/FE2/GLBLDATA parse (2026-12-05). TODO: `ExpF` packets (rare), `gmd ` (Trck/Visi/Curv/Grid* = track collision/vis data, M3), items with other VIF layouts (check coverage), wheels/other car trees
- [x] `--viewer <file>` free-fly camera (WASD/QE/Shift, hold RMB to look), `--screenshot <png>` with `--hidden --demo-frames N`; SE1.TRK renders textured (2026-12-05). Known: translucent grey band + haze artifact (sky/horizon?), o3d/cars not yet shown
- [x] Done criteria: car (GLBLDATA o3d 10000 tree 3, black-widow livery) + `SE1.TRK` rendered textured natively (2026-12-05); transparency basic (ABE blend + alpha test)

## M3 — Physics, track, drivable car (fast path, before M2)
- [x] `rr_compat` identity-mapped arena at PS2 addresses + ELF data loader + snapshot/restore + `rr_fn` table + tests (2026-12-05); TODO: `D_XXXXXXXX`/`func_` symbol strategy, native heap_alloc, GP region helpers
- [~] legacy build: `rr_game_legacy` = 466 decomp files compile natively; prep pipeline fixes host pointer-size hazards (typed `*(T**)(x)` loads/stores -> u32, `extern T *D_X` globals -> u32 slots with cast reads/assign rewrites, libc malloc/free -> arena heap, reg pins/asm); link support from `tools/gen_link_support.py` (262 absolute data symbols incl. readable names from `symbols/data_map.csv` and `D_0000XXXX` = gp+XXXX; 179 logging stubs). REAL `engine_init` runs end-to-end natively + the game's own heap_alloc/heap_free (test `rr_legacy_boot`) (2026-12-05). TODO: skipped files, more subsystems (stubs hit list), host-stack-address hazard (u32 casts of locals), track data, oracle compare
- [ ] `--quick-race` flag
- [~] Real SE1 track + actors run natively (121 actors spawned by the real Cact handlers; GLBLDATA prop o3d models loaded):  `rr_legacy_track` ctest (boot + minimal race init + real res_dispatch_chunks on all SE1 chunks + 177 `track_query_ground` queries plausible) (2026-12-05); 32-bit `--race`: grid car spawned + 120 sim frames finite, real car physics + race_update_cars step on grid, car settles on ground, no throttle yet (2026-12-05); TODO: oracle compare (`difftest.py`/PCSX2), physics step, car, camera
- [ ] Done criteria: drive a car on `SE1.TRK`

## M2 — Boot, media (FFmpeg), text, frontend
- [ ] `media_ffmpeg.cpp` (`.FLM` 2GPM strip + `.LSC`)
- [ ] `engine/graphics/text`, `game/frontend`, `game/ui`
- [ ] Local saves replacing memcard

## M4 — Race loop, AI, actors, HUD, split-screen
- [ ] `game/race`, `ai`, `actor`, `script`, `replay`, `hud`, `minimap`
- [ ] Mirror cam + 2P split-screen via RenderTargets

## M5 — FX, particles, shadows, VU1 shaders
- [ ] `engine/graphics/fx`, `decal`, `shadow`, `prim`
- [ ] `gVu1_code` analysed (ghydra) and ported to GLSL
- [ ] Widescreen / HD

## M6 — Native audio
- [ ] SPU2 ADPCM (VAG) decoder, `Cvkh/Cvkb/Cshd/Ceng` loaders
- [ ] 64-channel 3D mixer, RPM pitch, `.AV/.AV2` streaming

## M7 — Web/WASM, multiplayer, alt backends
- [ ] Emscripten build
- [ ] Netcode (lockstep/rollback)
- [ ] Optional SDL3 backend
- 2026-12-05: 994 legacy sources in 32-bit build (VU0 lqc2/sqc2 asm stripped).
- 2026-12-05: chase camera runs in --race and follows the car (asserted).
- 2026-12-05 (iter 23): --race RR_AUTO_STEER=1 follows AI waypoint graph (road) automatically.
- 2026-12-05 (iter 44): N2 slice 1: host CD layer; real game streams data past the load spin, faults in RR_HandleTxf2 (frontend state NULL).
- 2026-12-05 (iter 45): N2 slice 2: frontend/hud/ui/replay compiled; real game runs frontend, faults in frontend_show_loadscreen (ipu_decode_image stub).
- 2026-12-05 (iter 46): N2 slice 3: real game passes loadscreen/wait-load, runs frontend_update_frame; faults div0 in frontend_build_race_roster (pad stub).
- 2026-12-05 (iter 47): N2 slice 4: R5900 div-by-0 prep fix; real game runs ~3600 frontend frames/20 s with no fault (text_draw/prim_draw stubs = GS hook candidates).
- 2026-12-05 (iter 48): N2 slice 5: real GS ordering table + kick-chain walker (gs_ot_kick override); ~3600 kicks/15 s, 2.5M qwords walked, no fault, 74 stubs.
- 2026-12-05 (iter 50): N2 slice 7: VU1 microcode (2880 words) captured via vu1_upload_microcode override + chain inline-data parsing; next: VU1 interpreter.
- 2026-12-05 (iter 51): N2 slice 8: VIF1 state + UNPACK into VU1 data mem; 55777 MSCAL/MSCNT starts, all entry 0x1b0; next: VU1 interpreter.
- 2026-12-06 (iter 52): N2 slice 9: functional VU1 interpreter runs the game's microcode; 29134 XGKICK tri-strip GIF packets/10 s, 0 unsupported ops; next: decode GIF PACKED to draws.
- N2 slice 15 (2026-12-06): VIF1 BASE/OFFSET set via vu1_init_double_buffer override; real game VU1 now emits ~900k strip tris (was 544).
- N2 slice 18 (2026-12-06): real `render_flush_dirty_state` compiled -> VU1 constants + GS A+D state flow; 896k/900k non-ADC verts now in-screen (`x=[5e73,8238] y=[7d0b,8171]`), 66 stubs.
- N3 slice 1 (2026-12-06): real game draws its own VU1/GS geometry on screen via `rr::platform::Video::draw_triangles_2d` on `gs_swap_buffers` (unstubbed); headless screenshot verified (frontend circle-fan rings, 608 tris/frame, 16,416 tris over 27 nonempty frames), 9/9 ctest.
- N3 slice 2 (2026-12-06): compiled real `prim_draw`, `gs_quad_batch_*` (5), `gs_vram_*` (14); 60 frames -> 16,484 tris (+68 from `prim_draw`), 59 distinct stubs (was 64), 9/9 ctest.
- N3 slice 3 (2026-12-06): compiled all 40 `engine/graphics/text/*.c` + implemented `sceGsSetDefLoadImage`/`sceGsExecLoadImage` (`gs_load_image.c`, 4 MB `rr_gs_vram`); 14 real font palette/atlas uploads (66,480 bytes), 40 distinct stubs (was 59), 9/9 ctest.
- N3 slice 4 (2026-12-06): implemented `fptoui`/`libm_fabsf`/`strcasecmp`, GIF REGLIST (`flg==1`) + `TEX0`/`UV` + `rr_gs_decode_tex0` + textured `Video::draw_triangles_2d`; real main menu text + VU1 selector rings visibly rendered (`86,840` tris, `70,360` textured in 60 frames), 37 distinct stubs (was 40), 9/9 ctest.
- N3 slice 5 (2026-12-06): implemented host pad boundary (`pad_init`/`pad_poll_all`/`pad_get_buttons`/`pad_get_analog_data` -> `rr::platform::Input`), 60 Hz pacing (`RR_WINDOW=1`/`RR_PACING=1`), and 2x Y field-mode scaling; headless `RR_INPUT_SCRIPT` visually verified moving main-menu cursor ("1 Player" -> "Difficulty"), 34 distinct stubs (was 37), 9/9 ctest.
- N3 slice 6 (2026-12-06): compiled real `frontend_screen_car_select.c`, fixed `$28` (`$gp`) global pin init + signed 16-bit `$gp` symbol resolution (`g_scene_mgr_gp`), and overrode `stream_voice_step_slot`; real game navigates Main Menu -> 1 Player -> Single Race -> **3D Car Select Showroom** (`frames=406 nonempty=373 tris_drawn=2,070,505`, 7,192 tris/frame, 3D lift + padlock visually verified), 639 stubs, 9/9 ctest.
- N3 slice 7 (2026-12-06): added 24-bit PS2 Z-buffer + GS `TEST_1`/`ZBUF_1`/`ALPHA_1`/`PRIM.ABE` blending (`gs_ot_kick.c`, `video_raylib.cpp`, `rr_game.cpp`), compiled real `RR_HandleCtos.c` (638 stubs), and guarded `stream_voice_step_slot.c`; 3D showroom depth occlusion visually verified (`rr_game_zbuf.png`), real game navigates past Car Select + Track Select + `game_wait_load_and_enter_race` (`RR_GsSyncPathZero` 5.7M -> 725, 39 distinct stubs) to `stream_sys_shutdown+0xa3`, 9/9 ctest.
- N3 slice 8 (2026-12-06): added host overrides for `stream_sys_shutdown`/`stream_drain_reads` (pump `rr_cd_poll()` while `D_001EF9D5 != 0`) and `hud_player_init` (explicit `s0` instead of MIPS `LIVE_A0()` + `fix_float_arg_order` for `hud_anim_mgr_set_origin`); real game enters and renders the **SE1 3D race** (`EXIT=0`, `RR_MAX_FRAMES=520`, `tris_drawn=4,249,097`, ~27.7k tris/frame; headless screenshot `rr_game_race_se1.png` visually verified with 6 cars on starting grid + track + shadows), 9/9 ctest.
- N3 slice 9 (2026-12-06): compiled real `tex_bank_load.c` (removed scaffold override; 1,033 real `txf` mip/CLUT uploads into 32 MB `rr_gs_pool`), added dual GS contexts (`TEX0_1/2`, `ALPHA_1/2`, `TEST_1/2`, `ZBUF_1/2`, `XYOFFSET_1/2`), `PRMODECONT`/`PRMODE`, and VIF1 `STMASK`/`STROW`/`STCOL` in `gs_ot_kick.c`; `tex_tris` jumped `633k` -> `2.68M` / `3.03M` (88.5%, ~100% of race tris, sky clouds textured in `rr_game_race_tex6.png`), 9/9 ctest.
- N3 slice 10 (2026-12-06): fixed `rlBegin(RL_TRIANGLES)`/`rlSetTexture(rl_tex_id)` order in `video_raylib.cpp` and added `PSMT8` 16-bit CLUT (`cpsm==2`) + `TEXA` (`TA0=0x80, TA1=0x40, AEM=1`) + `TCC` decoding in `gs_load_image.c`; headless SE1 race screenshot `rr_game_race_tex8.png` (`frame=468`, 27,734 tris) visually verified with crisp textured asphalt road, lane lines, grass hills, fences, and colored cars, 9/9 ctest.
- N3 slice 11 (2026-12-06): tracked GS `FRAME_1`/`FRAME_2` (`0x4C`/`0x4D`) `FBMSK` in `gs_ot_kick.c` (skips RGB-masked `0x00FFFFFF` Z/alpha-only passes, removing the giant white foreground quad on SE1) and added `<start>-<end>:<btn>` hold ranges to `RR_INPUT_SCRIPT` in `tests/rr_game.cpp`; headless screenshot `rr_game_race_drive.png` (`frame=516`, 27,560 tris) visually verified clean, 9/9 ctest.

- N3 slice 12 (2026-12-06): implemented `scePadGetState` (`6` = `scePadStateStable`, fixing frame-1 auto-pause), compiled real `engine/platform/pad/race_poll_player_inputs.c` (636 stubs), added `-O2` on VU1/GS overrides in `CMakeLists.txt` (~350 -> ~160 ms/f), and added `RR_PROFILE=1` to `tests/rr_game.cpp`; real game completes 3-2-1-GO countdown and drives down SE1 under pad throttle/steer (`car=(112.5,0.1,-151.4)` -> `(108.5,1.0,-177.7)` over 750 frames in 55.35 s, visually verified in `rr_game_se1_driving.png`), 9/9 ctest.
- N3 slice 13 (2026-12-06): fixed PS2 24-bit Z mapping in `src/game/overrides/gs_ot_kick.c` from `[-0.99, +0.99]` to `[-0.995, -0.005]` to match Raylib's `rlOrtho(0, w, h, 0, 0.0f, 1.0f)` (`near=0, far=1`, which hardware-clipped `z_eye > 0` including all `z=0xFFFFFF` HUD sprites); real in-race HUD (countdown `2`, live `Lap`/`Total` timers, `8/8` -> `7/8` position, `1/3` lap counter, opponent gap) visually verified in `rr_game_hud_488.png` and `rr_game_hud_driving.png`, 9/9 ctest.
- N3 slice 14 (2026-12-06): compiled all 11 `game/hud/minimap/*.c` files (625 stubs, was 636) and added `fwrite` to `LIBC` in `tools/gen_link_support.py`; SE1 track minimap outline visually verified in `rr_game_minimap.png` (`frame=598`, `16,218` tris); identified `gs_ot_kick.c:340` VIF `DIRECT` 16-byte alignment bug dropping `prim_draw` (tachometer), 9/9 ctest.
- N3 slice 15 (2026-12-06): removed bogus 16-byte alignment on VIF `DIRECT` (`0x50`/`0x51`) and implemented GS `ALPHA_1`/`ALPHA_2` `C==2` (`FIX` alpha) in `gs_ot_kick.c`, and skipped un-uploaded framebuffer self-blits (`t0 != 0 && th.id == 0`, e.g. motion-blur `TBP0=0x0700`) in `tests/rr_game.cpp`; full SE1 race HUD with tachometer/speedometer (`030 MPH`, RPM arc, needle, gear shifter) and minimap car markers visually verified in `rr_game_tach3.png` (`frame=562`, `16,440` tris), 9/9 ctest.
- N3 slice 16 (2026-12-06): scaled GS X coordinates dynamically by `640 / (fbw * 64)` when `0 < FBW < 10` in `src/game/overrides/gs_ot_kick.c` (`FBW=8` -> `1.25x` for 512px race framebuffer, `1.0x` for 640px frontend); SE1 race (`rr_game_aspect_race.png`, `frame=562`, `16,444` tris) and frontend (`rr_game_aspect_fe.png`, `frame=41`, `4,008` tris) visually verified filling the full 640x448 viewport edge-to-edge with no right-edge strip, 9/9 ctest.
- N3 slice 17 (2026-12-06): implemented real PS2 IPU IDEC intra-frame decoder in `src/game/overrides/ipu_decode_image.c` (reusing `ps2-decomp/ps2tr/ipu_tables.h`, `-O2` in `CMakeLists.txt`, `gs_vram_alloc` + `sceGsExecLoadImage`); `FE.LSC` and frontend `bimg` (`512x448`) both decode `896/896` macroblocks with `err=0`; full Rumble Racing main menu background artwork ("RUMBLE RACING", "EA GAMES", "MAIN MENU", sunset hills) visually verified in `rr_game_ipu_fe.png` (`frame=41`, `4,008` tris), 9/9 ctest.
- N3 slice 18 (2026-12-06): fixed 32-bit cdecl ABI bug in `tools/legacy_common.py` (`hud_pause_get_menu_layout.c` `extern void strcpy(u64 dst, u32 src)` -> `u32 dst`, which passed `NULL` as `src` on Quit Race confirmation); full lifecycle verified with zero faults — Boot -> Main Menu -> Car Select -> Track Select -> SE1 Race -> Pause Menu (`rr_game_pause.png`) -> Quit Race (Yes) -> `game_mode_shutdown(0)` -> Return to Main Menu (`rr_game_after_quit.png`, `frame=733`, `4,128` tris), 9/9 ctest.
- N3 slice 19 (2026-12-06): compiled real `engine/video/ipu_image_free.c` (1,364 legacy sources) and added `floor`/`ceil`/`cos`/`sin` to `LIBC` in `tools/gen_link_support.py` (624 stubs, was 625); fixed SE1 texture corruption regression from iter 79 (unfreed 1 MB IPU VRAM blocks) and CRT `floor()` shadowing; both Main Menu IPU artwork (`rr_game_fe_ok.png`, `frame=41`, `4,008` tris) and SE1 3D race (`rr_game_se1_ok.png`, `frame=562`, `16,432` tris, `035 MPH`) visually verified crisp, 9/9 ctest.

- N3 slice 20 (2026-12-06): compiled all 77 EE-side `engine/audio/*.c` files (1,441 legacy sources, **535 stubs**, was 624), implemented host IOP audio boundary (`src/game/overrides/audio_iop_host.c`: `Cvkh`/`Cvkb`/`Cshd` bank capture, `0xCC0` command buffer parsing, PS2 SPU2 ADPCM VAG decoder, 32-voice stereo float mixer), and wired `rr::platform::Audio::set_mix_callback` (miniaudio 48 kHz stereo) into `tests/rr_game.cpp`; verified real frontend UI SFX decoding & playback (`sfx=70 bank=0x32 vag_off=0x5b0 samples=2408`, `banks=(cvkh=8,cvkb=8,cshd=2) voices=2 pcm_frames=72480`, 0 faults), 9/9 ctest.
- N3 slice 21 (2026-12-06): extended `src/game/overrides/audio_iop_host.c` with VAG loop-start/end wrapping, 3D listener (`0x1B`) + attenuation/panning, one-shot 3D SFX (`0x03`), persistent 3D channels (`0x1C`), pause/reset (`0x04`/`0x05`/`0x0F`/`0x11`), and per-frame 8-car engine RPM loops (`buf+0xA40`, engine banks `0x2..0x7`); verified in SE1 race (`sfx3d=8 voices=26 pcm_frames=1290240`, 8 3D track channels + 8 engine loops, 0 faults), 9/9 ctest.

- N3 slice 22 (2026-12-06): pumped `rr_cd_poll()` in `gs_swap_buffers()` (`gs_ot_kick.c`) and implemented stereo `VAGM` music (`kind=3`) + `VAGB`/`VAGM-A` speech (`kinds=4/7`) streaming VAG decoders & PCM ring buffers in `audio_iop_host.c` (with `stream_chunk_release_enqueue` + `0x01`/`0x02`/`0x18` opcodes); verified 86 stereo music chunks (`1,839,712` frames) streaming across frontend and SE1 race (0 faults), 9/9 ctest.

- N2 iter 95 (2026-12-06): memcard layer real (engine/platform/memcard, 37 files) + mc_host.c sceMc* directory backend (local/memcard0); rr_game 20 s no fault, 11 distinct stubs (was 74).
- iter 97: real memcard layer round-trip verified by ctest rr_memcard_layer (12/12).
- iter 102: boot screen needs Cross press (RR_INPUT_SCRIPT); then real game loads FE2.TRK + FE.LSC and runs frontend_update_frame, no fault, 22 stubs (fmod x380k top).
- iter 107 (2026-12-06): added `acosf`/`asinf`/`strrchr`/`strchr` to `LIBC` in `tools/gen_link_support.py` (476 stubs; eliminates 253 `acosf` + 2 `strrchr` stub hits in race); `rr_game.exe` reaches 650 frames (5.16M tris, 0 faults); 12/12 ctest.

- iter 108 (2026-12-06): decoded and overrode `func_001CB780` (`src/game/overrides/gfx_plate_o3d_hook.c`, O3D license plate `TEX0` substitution hook for tag `0x1420` via `D_001EDAA0`); 475 stubs (was 476), `rr_game.exe` reaches 860 frames (6.99M tris, 0 faults); 12/12 ctest.
- iter 109 (2026-12-06): verified real game reaches SE1 3D race cleanly (`RR_MC_DIR=local/memcard_empty`, `build-32/rr_iter27_6.png`, `frame=803`, `GO!!!` + full HUD/minimap/tach, `6.30M` tris, `30` VAGM music chunks, `0` faults) with zero non-HW-sync/rumble/GS-store-image stub hits in race; identified stale `local/memcard0` save from iter 100 as cause of locked Car Select; 12/12 ctest.
- iter 110 (2026-12-06): decoded and overrode `func_0013F280` (`src/game/overrides/car_attach_mesh_update.c`, rotating car attachment mesh update with 0.125s 90-deg step + VU0 mat4x4*vec4); 474 stubs (was 475), `rr_game.exe` reaches SE1 race cleanly (820 frames, 6.32M tris, 92 VAGM music chunks, 0 faults); 12/12 ctest.
- iter 111 (2026-12-06): implemented GS `SCISSOR_1`/`SCISSOR_2` (`0x40`/`0x41`) viewport clipping (`gs_ot_kick.c`, `video.h`, `video_raylib.cpp`, `rr_game.cpp`) + `p2:` input script support; verified real game enters and renders a second track (urban canal, 850 frames, 5.49M tris, 0 faults) and reaches 2P Car Select (1050 frames, 0 faults); 12/12 ctest.
- iter 112 (2026-12-06): verified real game enters and drives **2-Player Split-Screen** SE1 race cleanly (both P1 and P2 driving/steering independently, dual HUDs/minimaps/tachometers, clean horizontal scissor split, 960 frames, 10.73M tris, 0 faults) and cached hot-path `getenv()` + added VU1 `NOP` fast-path in `gs_ot_kick.c`/`vu1_exec.c` (**6.3x speedup**: 2P race `306.1 -> 48.7 ms/f`, 960-frame run `91s -> 20s`); 12/12 ctest.
- iter 113 (2026-12-06): rewrote `vu1_exec.c` as a pre-decoded SSE2 VU1 interpreter (`Vu1Op[2048]`, branchless `dest_mask[16]`, hardware FTZ+DAZ, lazy `macf`/`stat`) + cached GS draw state & `V*-32` `vu1_unpack` fast-path in `gs_ot_kick.c` + `-O3 -msse2 -mfpmath=sse` in `CMakeLists.txt`; **1P SE1 race reached 60+ FPS** (`27.6 -> 13.4-14.8 ms/f`, Car Select `32.0 -> 12.1-14.0 ms/f`, 2P SE1 `48.7 -> 28.7-30.1 ms/f`, legacy C = `0.5 ms/f`), visually verified crisp in 1P & 2P screenshots, 0 faults, 12/12 ctest.
