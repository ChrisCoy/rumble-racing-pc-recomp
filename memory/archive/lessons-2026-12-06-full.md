# Lessons & Reusable Knowledge

Append short, concrete facts discovered while porting (struct layouts, format quirks, build gotchas, oracle tricks). Date each entry. Read before starting work; do not duplicate what is already in `docs/`.

## Codebase facts (from initial analysis, 2026-12-03)
- Main loop: `game_main` -> `engine_init` -> `game_main_loop` (frontend/race alternate) -> `engine_shutdown`. Race frame pipeline: `res_dispatch_chunks` -> `race_select_frame_buffers` -> `race_update_timing_and_pause` -> `race_sim_update_frame` -> `race_render_frame` -> `race_present_and_profile_frame` -> `race_check_pause_and_finish`.
- Most `__asm__` in `ps2-decomp/src/game/` are register-pinning hints (`register u32 x __asm__("$16")`) for byte-exact GCC output; drop them in the port. VU0 math helpers are pure C in `ps2-decomp/include/ps2types.h` (`ps2_vmul_mat4x4`, `ps2_vinv_mat4x4`, `ps2_vcross_norm`, `ps2_rsqrt_div_rz`).
- Headers in `ps2-decomp/include/` are types-only with `_Static_assert(sizeof(void*)==4)` and exact offsets; use them as the on-disk/legacy layout reference, not as native structs.
- Never `reinterpret_cast` a file buffer to a struct containing pointers; decode offsets explicitly (or go through the `rr_compat` arena).
- GS colour: 128 == 1.0 (overbright to ~2.0); `SceneMgr` has max 2 views (split-screen AND mirror cam); `GsOtMgr` depth-bin OT is replaced by Z-buffer + sorted transparent queue.
- `.FLM` = EA `2GPM` chunks wrapping MPEG-2 (0x40-byte header, 4032-byte payload) — see `docs/ps2-hardware-notes.md`.

## Process rules
- Keep `raylib.h`/`rlgl.h` out of everything except `src/platform/raylib/`.
- Never commit `ps2gamefiles/`, `local/`, assets, ELF/IRX, build output (BYOD).
- Update `memory/NEXT.md`, `memory/progress.md`, `memory/journal.md` at the end of every session and commit them with the code.

## Build (2026-12-04)
- Toolchain: MinGW g++ 16 + Ninja + CMake 4.3; use `build-ninja` (`build/` was VS-generator). Raylib FetchContent configure takes ~95s first time.
- On Windows `fs::exists` is case-insensitive but preserves caller casing; resolve paths by scanning directory entries.
- `rr::platform::Audio::Impl` is public only so the miniaudio callback can name it.
- (2026-12-05) Windows: Git's `mingw64/bin/libstdc++-6.dll` can shadow the toolchain's -> 0xc0000139 'Entry Point Not Found'. Fixed with `-static-libgcc -static-libstdc++` in CMake.
- Raylib custom shader: attributes `vertexPosition/vertexTexCoord/vertexColor`, uniforms `mvp/colDiffuse/texture0` are auto-bound; fog uses `gl_Position.w` as view depth.
- (2026-12-05) Resource files: tags stored as LE u32 == RES_FOURCC value (bytes read reversed, e.g. 'LRTC'=CTRL). Container = 0x6000 blocks of [tag,size] chunks; resource = SHOC/SHDR (+0x14 heap mode, +0x18 tag, +0x1C param, +0x20 size, +0x24 reloc[3], +0x30 sub_offset, +0x38 condition script) then SHOC/SDAT (payload at +0x14) or SHOC/Rdat (+0x14 dst_len, LZ at +0x18). Node data is 64-aligned on PS2, so LZ copy strategy depends on index parity.
- Tooling gotcha: this harness unescapes `\` in heredocs and files can have mixed LF/CRLF; build backslashes with chr(92) when patching C strings via python, or use Edit.
- (2026-12-05) txf bank: header@0x10 (s16 vram,n_tex; s8 n_clut,n_groups,n_words), groups of 0x48 texture records, CLUT section, pixel blob, CLUT blob. Pixel data is linear raster in GS format (no page swizzle); only 8-bit CLUT index needs bit3<->bit4 swap. TEXA from render_init: TA0=0x80 TA1=0x40 AEM=1. Prototype formats in a scratchpad python script + PIL contact sheets before writing C++ (fast visual check).
- (2026-12-05) obf geometry: item block = 0x40-byte materials + raw VIF stream; batches (STMASK,UNPACK V3-32 | STMASK,UNPACK V2-32 | UNPACK V4-8) are triangle STRIPS (sizes 3..N, mostly 4 = quads). obf node stream: [tag,size 0x60][hdr] [tag,size][item offsets] [tag,size][block header.item_block_words*4]; ELTL size is body size. `obf ` resource param 1/2 = world obf tables; o3d 'Obf ' sub-chunk body (chunk+0x10) has the same layout with 'OBF ' magic. ExpF = other layout (3 per track).
- (2026-12-05) Headless visual check: `--viewer ... --hidden --demo-frames N --screenshot x.png` then Read the PNG. Hidden/hi-dpi windows give a larger framebuffer than the logical window: save_screenshot crops. Frame the camera by 2%-98% vertex percentiles (sky domes wreck min/max bounds). raylib meshes need <=65535 verts (create_mesh splits).
- (2026-12-05) `obf ` param 1 = world (738 nodes SE1), param 2 = sky/backdrop (huge, untextured vertex-colour domes + cloud layers, prmode 0x08/0x48/0x58); draw sky first, camera-relative, no depth.
- (2026-12-05) GLBLDATA.PS2 (28 MB EA container): 141 o3d (props 5001+, 6001+, cars 10000+), 112 txf banks, audio banks. o3d = Gmd/Obf(id@+8, body@+0x10)/Part/ExpF stream; o3da = header {data_start@4,count@8,(size,res)@0x10} + count streams. Obf geometry format B (lit objects): [V4-32 x1][STMASK V3 normals][STMASK V3 pos][STMASK V2 ST] per strip batch; V4 leads each batch.
- (2026-12-05) Windows x64 lets us VirtualAlloc exactly at 0x00100000: PS2 addresses can be identity-mapped. No -m32 toolchain here. Decomp raw-offset C (u8*+off) compiles as-is on host; what breaks is struct headers with pointer/function-pointer fields (layout) and `register ... asm("$fNN")` pins.
- (2026-12-05) Probe legacy files with real codegen (`gcc -S`), not `-fsyntax-only` (asm register names are only checked at codegen). `-ffp-contract=off -fno-strict-aliasing` for decomp code.
- (2026-12-05) Pointer-typed struct members in ps2-decomp headers -> declare as u32 (identity arena makes them valid pointers); this alone fixed ~25 files. Probe must assemble (-c): inline VU0 asm (lqc2) passes -S but fails the assembler.
- (2026-12-05) COFF weak stubs do not resolve archive refs reliably: use strong stubs regenerated from `nm` undefined set. Absolute symbols (`.set D_00xxxxxx, 0x...`) + image base 0x10000000 (non-ASLR, HEVA on) make `extern D_...` globals resolve to arena addresses with zero source changes.
- (2026-12-05) Host hazards of decomp code: 4-byte pointer slots (struct members -> headers patched; `extern T *D_X` -> u32 slots; `*(T**)` raw loads), readable data names (g_*) must be absolute symbols from symbols/data_map.csv (as code stubs they segfault on write), `D_0000XXXX` are gp-relative (gp+XXXX). `gdb` run breaks the fixed-address arena reservation.
- (2026-12-05) MMIO: back 0x10000000/0x11000000/0x12000000/0x70000000 windows with zeroed RAM (rr_compat) instead of excluding hardware-touching code. Crash tracing: -finstrument-functions + ring buffer + anchor address (print &engine_init) + nm resolve. `D_FFFFxxxx` = gp-(0x10000-xxxx).
- (2026-12-05) PS2 RAM mirrors: game uses `ptr | 0x30000000` (uncached-accelerated); map the arena section at +0x20000000/+0x30000000 too. Decomp C indexes `u32` arrays/ResNode structs via `u8 **` (4-byte stride on PS2) -> function-scoped `T **` -> `u32 *` codemod. Local structs with pointer members inside .c files need the same u32 rewrite. `&rs->field` is not `&rs`. Each crash = one hazard class: use the vectored fault handler (rip+address) instead of slow -finstrument builds.
- (2026-12-05) Host stack addresses are fatal for decomp code that does `(u32)&local`: run all legacy calls via rr::compat::run_on_arena_stack (RSP swapped into the arena, TEB stack bounds updated on Windows). Function pointers compiled on the host fit in u32 because the legacy exe image base is 0x40000000. `heap_alloc` arena modes only work after heap_reset_ranges (game_mode_init calls it); otherwise it falls back to heap_sys_alloc.
- (2026-12-05) python heredoc: `\b` becomes a literal 0x08 byte inside regex strings (silent no-op); always sanity-check a new transform on a known file (prep a sample and print the changed lines).
- (2026-12-05) Windows: the arena at 0x00100000 needs the exe to keep DYNAMICBASE+HEVA (ASLR on), so never assume the image is below 4 GB: store function pointers in legacy memory as PS2 addresses / synthetic ids (rr_fn_encode) and resolve on call (rr_fn_resolve).
- 32-bit Windows: heap manager reserves regions at 0x100000.. before main; fixed VirtualAlloc there fails. Fix: link exe at image-base 0x100000 with a 31 MB `.arena` section first and merge .text/.rdata/.data into it (`-Wl,/merge:.text=.arena`, needs MSYS_NO_PATHCONV=1); section flags via asm `.section .arena,"bxrw"` (lld rejects /section: here).
- Python on Windows needs `D:/...` paths for subprocess, not MSYS `/d/...`. Edit-tool for regex-y python edits; verify patches applied (silent no-op replace bit me twice).
- (2026-12-05) Actor world position is at actor+0x40 (vec4), previous position at +0x50 (not a matrix row at +0x30). Spawned car stays static under plain actor_dispatch_all: race logic gate needed.
- (2026-12-05) fix_float_arg_order must also match `PC(fn)(args)` indirect calls; swapped args show up as null `this` faults (reading small offsets like 0x9f4). Resolve fault rip with `llvm-nm -n` + bisect (anchor engine_init). race_on_car_finish fires at once if race cfg (gp+0xAD0)+0xC laps==0.

- Python heredoc: writing `
` inside a C string via replace() easily yields real newlines; use sed/Edit or chr(92). Pad mask tables (gp+0x1110..) are zero until pad init runs; seed them in tests. Run --race with RR_DISC_DIR=<...>/ps2gamefiles/extracted.

- race_update_cars only calls race_update_player_car for gp+0xAE0 humans listed at gp+0xBB0[]; spawn_starting_grid leaves them 0 (set in tests). Python heredoc "\n" in tool edits can become a literal newline; use Edit for C string escapes.

- race_update_cars AI loop (list gp+0x1178) overwrites subEC+0x34 for listed cars; a human car must not be in it. Uninitialised pad struct at car+0x158 (port byte) indexes mask tables OOB.
- Editing C source from python heredocs via Bash mangles backslash-n in strings; use chr(92)+'n' or the Edit tool.

- Actor matrix at t=0 after spawn is not orthonormal (unsynced); snapshot orientation after the first stepped frame. Don't write C string escapes via Python in CRLF files; use Edit.

- probe_legacy.py: pass a repo-relative output path; python on Windows resolves /tmp differently from msys. VU0 lqc2/sqc2 inline asm is dropped in mode32 (no VU state on host).

- After changing legacy_sources32.txt, re-run tools/gen_link_support.py (RR_NM=llvm-nm path, RR_SYM_PREFIX=_, lib build-32/librr_game_legacy.a, out src/game/generated32); otherwise stale stubs shadow the newly compiled real functions.
- Camera in --race: hover rig slots (0-2) crash (null o+136) without AI setup; select chase slot 3 and call cam_bind_target_car(0,car) or the camera never moves. When patching tests/exp_legacy_race.cpp (CRLF) from python, a '\n' in a heredoc string literal becomes a real newline: use the Edit tool for C++ edits containing 
.
- (2026-12-05) track_ai_get_node_dir(point,out) gives forward dir of AI waypoint graph (nodes 32B at D_001F2740, pos +4); steering sign: cross(heading,dir)>0 => press Right. Whole-run heading-vs-travel asserts are invalid under steering.

- Editing tests/*.cpp with python heredocs containing "
" inside C strings is error-prone (real newline gets written, and rewrites may not stick); use the Edit tool and verify with grep.
- --view (viewer feed + legacy sim in one process) faults in legacy code on first step; debug before relying on it.
- Heredoc/sed/python with "\n" inside C string literals via bash tool produces real newlines; use the Edit tool for C source edits containing \n.
- Running big native code (rr_engine viewer) inside run_on_arena_stack (1MB fake stack) corrupts its frame; keep native libs on the native stack, switch only for legacy calls.
- (2026-12-05) In-process viewer inside rr_legacy_exp corrupts run_viewer's lambda closures with ASCII regardless of thread/std::function; avoid in-process viewer link, use RR_REALTIME + CSV tail instead.
- llvm-nm on build-32/*.a takes ~60s per lib; never `find /` for tools (timeout) - path is in CMakeCache CMAKE_NM. Legacy lib has no symbol clash with platform/engine/compat.
- 32-bit: run_on_arena_stack is a no-op; native stack lives at ~0x254xxxx (above arena 0x100000-0x2000000). Don't blame an 'arena stack' for --view clobber; use RR_STACKPROBE=1 to print addresses.
- Editing C strings with 
 via python heredocs corrupts them; use the Edit tool.
- (2026-12-05) Resolve a 32-bit exp fault rip: `$(grep CMAKE_NM build-32/CMakeCache.txt)` llvm-nm -n build-32/rr_legacy_exp.exe (~20s) then awk on address; --view fault is in libc++ std::string::substr, so suspect native heap vs arena malloc redirect. Python/sed edits of strings with 
 escapes via heredoc mangled the source on this box; use the Edit tool.

- Generated link stubs must never shadow compiler/CRT helpers (_alloca, __chkstk): a no-op stub silently corrupts stack frames (symptom: ASCII data in pointers). Watch for "[rr] stub called:" lines at startup.

- (2026-12-05, direction) The unattended loop drifted into polishing test scaffolding (CSV replay, auto-steer, live viewer feed, marker boxes) for ~40 iterations while the real game never ran. Give the loop goals phrased as 'the real game reaches X' with a measurable delta (later fault, fewer stub hits, new frame drawn by the game itself); scaffolding is a debugging aid, not a deliverable.
- (2026-12-05) Python heredoc replacements containing Windows paths mangle escapes (a backslash-t in a Windows path becomes a TAB). Build backslashes with chr(92) or use the Edit tool.
- (2026-12-05) Overriding a stubbed legacy function: add the file to src/game/overrides, its legacy path to legacy_exclude.txt, then re-run gen_link_support.py. Overrides using libc stdio need those names in LIBC (and `_imp_*` skipped) in gen_link_support.py or the stub duplicates the CRT symbol.
- (2026-12-05) A stub for a function whose real source exists means the dir was never probed: check src/game/legacy_sources32.txt dirs before writing overrides. Also never stub __divdi3/__udivdi3 family (returns 0 -> hangs). util_mem_set (u128 sq stores) is very slow on i686: memset override.
- (2026-12-05) Host shim ps2_mfc0_count was 0 (timer never advances -> frame-budget spin); now rr_cop0_count() (QPC). Stub returning 0 for *_is_idle/ready predicates makes wait loops spin forever: check stub-returning predicates first when the game spins. Watchdog inside rr_stub_hit hash map = stuck in a loop calling a stub.
- R5900 div/divu by 0 does not trap (HI=dividend); x86 #DE. Fix via tools/legacy_common.py fix_div_by_zero (text patch at prep; ps2-decomp is a submodule). Prepped sources are generated at CONFIGURE time: rerun `cmake build-32` after editing legacy_common.py.

- Making a gs/ file real: uncached alias (|0x30000000), scratchpad 0x70000000, MIPS register vars ($v0/$s0) and DMA regs don't work on host -> override. Silent rc=139 (no FAULT line) = smashed stack/EIP; bisect via legacy_exclude.txt + gen_link_support. Python heredoc in the Bash tool turns '\n' into a real newline: use the Edit tool for C string escapes.

- DMA chain tags carry inline data after the tag (and TTE VIF codes in tag words 2-3); an END tag with qwc>0 still transfers its data. Walkers must parse it (microcode upload is a single END tag).

- Editing C with Python heredocs: a "
" inside a non-raw triple-quoted string becomes a real newline in the C string literal; use the Edit tool for C string literals.

- VU1 E-bit: program ends after the delay slot; MSCNT must resume at the NEXT pc (branch target if the E instruction branched), not the last executed pc.
- Editing C via python heredocs here turns '\n' in string literals into real newlines: use the Edit tool for C patches containing 
.

- python heredocs via the Bash tool turn 
 inside string literals into real newlines when patching C source: use the Edit tool for edits containing 
.

- VU SQ is `sq vfs, imm(vit)` (base=IT) but LQ/ISW/ILW base=IS; interpreter bugs show as zero output. RR_VU1_TRACE=<run#> prints per-insn trace; avoid getenv in per-instruction paths.

- When replacing a sub-init with an override (vu1_init_all), check which side effects (scratchpad VIF packets: BASE/OFFSET) the original did; skipping them silently zeroes VU1 state. Also add any CRT fn the build newly uses (atoi) to gen_link_support.py exclusions.
- Count of tris is not evidence of correct VU1 output: check vertex coordinate stats ([gsv] line) too.
- (2026-12-06) `render_flush_dirty_state` is pure C (no HW/asm) and emits both VU1 constant UNPACKs (matrices/params) and GS A+D DIRECT packets; keeping it excluded leaves VU1 transform matrices zeroed and hides all GS register state.
- (2026-12-06) `gs_swap_buffers` (not `gs_wait_vsync`) is the per-frame present boundary in the frontend loop. When drawing via `rlBegin(RL_TRIANGLES)` in `video_raylib.cpp`, call `rlDrawRenderBatchActive()` before `save_screenshot()` so the batch flushes to the framebuffer before readback.
- (2026-12-06) `prim_draw.c`, `gs_quad_batch_*.c`, and `gs_vram_*.c` are pure C and compile/run cleanly in `build-32` (including `rr_legacy_boot`).
- (2026-12-06) All 40 `engine/graphics/text/*.c` files are pure C and compile cleanly in `build-32`. `text_palettes_init` and `text_font_create` upload font palettes (`8x2`/`16x16` PSMCT32) and glyph atlases (`PSMT4`/`4HL`/`4HH`) via `sceGsSetDefLoadImage`/`sceGsExecLoadImage`.
- (2026-12-06) `text_batch_begin`/`text_render_string` emit GIF REGLIST (`flg == 1`, 64-bit per register) with `RGBAQ, UV, XYZF2`; `PSMT4HL` (0x24) and `PSMT4HH` (0x2C) font atlases share the same `dbp`, so host GS VRAM tracking must key by `(dbp, psm)`.
- (2026-12-06) PS2 `PadReadBuf.buttons` (`D_001EF600[port]+0x02`) is active-high byte-swapped (`0x1000` Up, `0x2000` Right, `0x4000` Down, `0x8000` Left, `0x0040` Cross, `0x0010` Triangle, `0x0020` Circle, `0x0080` Square, `0x0800` Start, `0x0100` Select, `0x0004` L1, `0x0008` R1). PS2 NTSC field mode renders at 640x224, so GS Y coordinates need 2x scaling in a 640x448 window.
- (2026-12-06) Two `$gp` hazards fixed in `tools/legacy_common.py` + `tools/gen_link_support.py`: (1) file-scope `register ... __asm__("$28")` pins must initialize to `0x001F16F0` (`$gp`), not `0`; (2) `D_0000XXXX` symbols with `0x8000 <= XXXX < 0x10000` (e.g. `g_scene_mgr_gp` = `D_000099B8`) are negative signed 16-bit `$gp` offsets (`GAME_GP + (a - 0x10000)`).
- (2026-12-06) `engine/audio/RR_HandleCtos.c` is pure C and populates `StreamSlot.ctos_data` (`D_001EF9E0[dc]+0x2C`), which `stream_voice_step_slot` needs to stream car/track sub-resources; keeping it stubbed leaves `game_wait_load_and_enter_race` spinning forever. In Raylib 2D ortho (`rlOrtho(0,w,h,0,-1,1)`), `z_ndc = -z_eye`, so larger `z_eye` is closer — matching PS2 24-bit reverse-Z directly via `((z & 0xFFFFFF) / 16777215.0f) * 1.98f - 0.99f`.

- (2026-12-06) Host overrides in `src/game/overrides/*.c` are NOT processed by `tools/legacy_common.py`: (1) always remove the original path from `src/game/legacy_sources32.txt` (not just `legacy_exclude.txt`) so the archive doesn't shadow the override; (2) when calling a prepped legacy function that mixes `f32` and integer args (like `hud_anim_mgr_set_origin`), match the reordered `fix_float_arg_order` signature (floats first). Also, tight `while (D_001EF9D5 != 0)` loops in `stream_sys_shutdown`/`stream_drain_reads` must pump `rr_cd_poll()` on the single-threaded host.

- (2026-12-06) The real game uses BOTH PS2 GS contexts (`TEX0_1/2`, `ALPHA_1/2`, `TEST_1/2`, `ZBUF_1/2`, `XYOFFSET_1/2` selected by `eff_prim.CTXT` bit 9), `PRMODE` (`0x1B`) / `PRMODECONT` (`0x1A`), and VIF1 `STMASK`/`STROW`/`STCOL` (`0x20`/`0x30`/`0x31` + `UNPACK` `M`-bit) for 3D `obf` geometry. `tex_bank_load.c` is pure C and uploads all `txf` mips + CLUTs via `sceGsSetDefLoadImage`/`sceGsExecLoadImage` once `gs_vram_init` has initialized `GS_VRAM_SMALL_ALLOC` (`0x001F0260`).

- (2026-12-06) In Raylib `rlgl`, `rlDrawRenderBatchActive()` resets `draws[0].mode` to `RL_QUADS`; calling `rlSetTexture(id)` *before* `rlBegin(RL_TRIANGLES)` applies `id` to the `RL_QUADS` draw call and `rlBegin(RL_TRIANGLES)` opens a new draw call with `defaultTextureId` (1x1 white). Always call `rlBegin(RL_TRIANGLES)` *before* `rlSetTexture(id)`. Also, most `PSMT8` (`0x13`) `txf` textures in SE1 use 16-bit `PSMCT16` CLUTs (`cpsm == 2`) with `TEXA` (`TA0=0x80` opaque, `TA1=0x40` half, `AEM=1` black=0).

- (2026-12-06) PS2 GS `FRAME_1`/`FRAME_2` (`0x4C`/`0x4D`) upper 32 bits are `FBMSK` (1 = write masked); Rumble Racing emits untextured white geometry with `FBMSK & 0x00FFFFFF == 0x00FFFFFF` (RGB writes masked, Z/alpha-only pass) at the end of race frames — skipping those in `gs_emit_tri` prevents giant solid-white foreground artifacts.
- (2026-12-06) `race_check_pause_and_finish` checks `scePadGetState(i, 0) == 0` (`scePadStateDiscon`) and auto-pauses the race (`D_001F2145 = 0`) if stubbed; returning `6` (`scePadStateStable`) unpauses the race. `engine/platform/pad/race_poll_player_inputs.c` is pure C and must be compiled so `pad_poll_all`/`pad_get_buttons` feed into `car+0x158`. Setting `-O2` on `vu1_exec.c`/`gs_ot_kick.c`/`gs_load_image.c` cuts race frame time from ~350 ms/f to ~160 ms/f even when `CMAKE_BUILD_TYPE` is empty.
- (2026-12-06) Raylib 2D `BeginDrawing()` sets `rlOrtho(0, w, h, 0, 0.0f, 1.0f)` (`near=0, far=1`, so `z_ndc = -2*z_eye - 1`). Valid `z_eye` is `[-1.0, 0.0]`; any `z_eye > 0` (such as `z=0xFFFFFF` mapped to `+0.99`) is hardware-clipped by the near plane even with `depth_test = false`. Map PS2 24-bit reverse-Z to `[-0.995, -0.005]` via `((z & 0xFFFFFFu) / 16777215.0f) * 0.99f - 0.995f`.
- (2026-12-06) `-O2` on overrides can fold `fprintf(stderr, "const")` into `fwrite`; keep `fwrite` in `LIBC` in `tools/gen_link_support.py` so `legacy_stubs.c` never shadows CRT `fwrite`. All 11 `game/hud/minimap/*.c` files are pure C and compile cleanly. On PS2, VIF1 `DIRECT` (`0x50`) is NOT 16-byte aligned in the VIF stream (`prim_draw` writes `FLUSH` + `DIRECT` + GIFtag starting at word 2).
- (2026-12-06) Rumble Racing's race framebuffer is 512px wide (`FBW=8`), and `prim_draw` emits both a 30% motion-blur feedback pass (`TBP0=0x0700`, un-uploaded `PSMCT32` framebuffer -> skip `t0 != 0 && th.id == 0` so it doesn't bind Raylib's 1x1 white texture) and `ALPHA_1`/`ALPHA_2` `C == 2` (`FIX` alpha in bits 32..39) screen-tint passes (must use `FIX` instead of `vertex.a` when `c_sel == 2`).
- (2026-12-06) Reading `FBW = (gsx.frame[ctxt] >> 16) & 0x3Fu` in `gs_emit_tri` and scaling X by `640.0f / (fbw * 64u)` when `0 < fbw < 10` stretches the 512px (`FBW=8`, `1.25x`) race framebuffer to fill the 640x448 window while leaving 640px (`FBW=10` or `0`) frontend screens at `1.0x`.
- (2026-12-06) PS2 IPU `IDEC` (`ipum` images: `.LSC`, `bimg`, `cari`, `cimg`, `gimg`, `timg`) has a 1-byte `IPU_CTRL`/DTD header at `src[0x10]` followed by MPEG-2 intra macroblocks where `mb == 0` starts directly with `macroblock_type` (NO `MBAI`) and `mb > 0` starts with `MBAI` before `macroblock_type`. `ps2-decomp/ps2tr/ipu_tables.h` is pure C and can be included directly.
- (2026-12-06) On i686 cdecl, a decomp prototype with `u64` for a pointer parameter (e.g. `extern void strcpy(u64 dst, u32 src);` in `hud_pause_get_menu_layout.c`) pushes 8 bytes for `dst`, shifting `src` to the 3rd stack slot and passing `0` as `src` -> `0xc0000005` NULL read in CRT. Fix via `tools/legacy_common.py` (`u64` -> `u32`).
- (2026-12-06) `engine/video/ipu_image_free.c` is pure C and must be compiled whenever `ipu_decode_image` allocates GS VRAM (`D_001F0260`), otherwise unfreed 1 MB `512x448` IPU blocks exhaust GS VRAM and corrupt subsequent SE1 `txf` uploads. Also keep double-precision math (`floor`, `ceil`, `cos`, `sin`) in `LIBC` in `tools/gen_link_support.py` so `legacy_stubs.c` never shadows CRT `floor()` (which zeroed `ipu_idct_8x8` output to solid green `0x009a0080`).

- (2026-12-06) All 101 `engine/audio/*.c` files compile cleanly in 32-bit mode; the 78 EE-side files cross into IOP exclusively via `audio_iop_init`, `audio_poll_iop_reply`, and `audio_iop_submit(kind, node_addr, size, a3)` (`kind=0` `Cvkh`, `1` `Cvkb`, `2` `Cshd`, `5` `0xCC0` cmd buffer). `Cshd` has 12-byte header (`+4 u16 bank_id`, `+6 u16 num_entries`, `+8 u32 entries_off`) + 36-byte entries (`+2 u16 sample_idx`, `+8 u32 sfx_id`). `Cvkh` has `+0x10` `u32 desc_off[sample_idx]` pointing to 24-byte descriptors where `+20` (`d20`) is the exact VAG byte offset in `Cvkb`.

- (2026-12-06) In the `0xCC0` IOP audio command buffer, in-race 3D one-shot SFX is opcode `0x03` (`audio_cmd_play_3d_sfx`), persistent 3D looping channels are `0x1C` (`subop 0/1/2`), 3D listener position is `0x1B`, and per-frame 8-car engine telemetry lives at `buf+0xA40 + racerIdx*0x40` (flagged by `buf[0x14] != 0`, 20.12 pos at `+0x04..+0x0C`, RPM at `+0x14` = `rpm/60*256`, engine VAG banks `param1=0x2..0x7` with VAG loop-start flag `0x04`).

- (2026-12-06) `gs_swap_buffers()` (not `gs_wait_vsync()`) is the per-frame boundary in frontend and race loops, so `rr_cd_poll()` must also run inside `gs_swap_buffers()` or background CD streaming (`VAGM`/`VAGB` music & commentary) stalls at `D_001EF9D5 = 1`. Each `VAGM` chunk (`0x5fc0` bytes, `0x40` header + `0x5f80` payload) is two consecutive `0x2fc0`-byte (764-block) VAG channels (Left then Right, 44.1 kHz, persistent ADPCM `s1/s2` across chunks), and `audio_iop_submit` must call `stream_chunk_release_enqueue(chunk)` for kinds `3`/`4`/`7` so stream buffers return to the free list.

- .FLM: 2GPM chunk = tag,size(0x1000),idx,...,payload_len u32@+0x14, payload@+0x40; ends at 'LLIF' tag; ES starts 00 00 01 B3 (512x448).

- pl_mpeg (phoboslab) is MPEG-1 only; EA .FLM video is MPEG-2 with B-frames, so it needs a real MPEG-2 decoder. Edit tool beats python replace for string literals containing 
 in this sandbox.

- ui_draw_wave_background draws D_001F2B1C (bimg), not the .LSC texture at GP32(0x142c); legacy override needs both legacy_exclude.txt AND removal from legacy_sources32.txt.
- gen_link_support stubs any undefined symbol in the legacy lib, incl. CRT (fflush, opendir...): a stubbed fflush crashes every test. Add CRT calls used by overrides to its exclusion list (line ~22) before regenerating.
- Link layer stubs CRT stat/opendir/readdir (return 0/NULL): host overrides must use Win32 API (GetFileAttributesA, FindFirstFileA) for filesystem queries.
- memcard layer: status byte 4=done, 3=error(code in D_00245435), memcard_write/read buffer must be 64B-aligned (err 0x15).

- memcard_ui_poll_state resets D_0022B1D9/D_0022B1CC to 0 every frame when no card UI is active; host-driven save state machines must run after/instead of it.
- sceMc writes via mc_host need 64-aligned buffers (use _aligned_malloc); memcard icon buffers come from 'ico ' chunks in DATA/FEND/FE2.TRK (RR_HandleIco -> D_001F28FC+0x97C[idx]).

- Headless real-game runs stall on the memcard boot screen until Cross is pressed: use RR_INPUT_SCRIPT="300-304:cross,400-404:cross,..." (frames:button) to reach FE2.TRK/FE.LSC loading.
- (2026-12-06) `SLUS_201.74` ELF `.text` program header has `p_vaddr=0x100000`, `p_off=0x100` (so file offset = `vaddr - 0x100000 + 0x100`, not `+0x1000`). `func_001CB780` (`0x001CB780..0x001CB85F`) is the O3D license plate texture hook installed at `*D_001E9AB8` by `gfx_set_o3d_hook`, matching `a1==0 && a2==0x1420` and building `TEX0` from `*(u8**)0x001EDAA0 + slot*0x30`.
- (2026-12-06) A stale/zeroed save in `local/memcard0` (such as from `RR_FORCE_SAVE`) locks all Rookie cars on Car Select; pass `RR_MC_DIR=local/memcard_empty` for a fresh unlock state, and `RR_INPUT_SCRIPT="120:cross,260:cross,320:cross,380:cross,520:left,550:left,580:left,620:cross,680:cross,740:cross"` to reach SE1 race cleanly from boot.
- (2026-12-06) `func_0013F280` (`0x0013F280..0x0013F4A8`, `dst->func_ptr1` in `car_attach_mesh_init`) is the rotating car attachment mesh updater (0.125s 4-state 90-deg rotation of parent `phys+0xA0..0xCF` rows 1..2 + VU0 `mat4x4 * vec4(a1+0x20)` -> `a1+0x60`); callers in `legacy_src` (`car_create.c`, `car_mesh_update_base.c`) are prepped by `fix_float_arg_order`, so its host override signature must be `(f32 dt, void *a0, void *a1)`.
- (2026-12-06) PS2 GS `SCISSOR_1`/`SCISSOR_2` (`0x40`/`0x41`) packs inclusive 11-bit `SCAX0/SCAX1/SCAY0/SCAY1` at bits 0/16/32/48; scale X by `x_scale` (`640 / (fbw * 64)`) and Y by `2` (field mode) with `+1` on `SCAX1`/`SCAY1` before `BeginScissorMode`.
- (2026-12-06) Never call `getenv()` inside per-vertex, per-triangle, or per-VU1-run paths (`gs_ot_kick.c`, `vu1_exec.c`): on Windows `getenv()` linearly scans the environment block, and uncached `dbg < N && getenv(...)` stays true forever when unset — caching those flags + a VU1 `NOP` (`(ins & 0x7FF) == 0x2FF`) fast-path cut 2P race frame time 6.3x (`306 -> 48.7 ms/f`). For 2P Split-Screen from boot (`RR_MC_DIR=local/memcard_empty`), use `120:cross,260:cross` (dismiss memcard boot), `360:down,400:cross,460:cross` (2P Single Race), then simultaneous P1/P2 `left` + `cross` at `540..660`.

- (2026-12-06) Profiling `gs_ot_kick` shows legacy C game logic (physics/8 AI/audio/HUD/OT) takes only `~0.5 ms/f` even at `-O0`; 97% of frame time was VU1/GS. `SLUS_201.74` VU1 microcode (`1440` pairs) has `reads_stat=0, reads_mac=3`, so lazy `macf`/`stat` + pre-decoded `Vu1Op[2048]` + SSE2 4-wide vector math with `-O3 -msse2 -mfpmath=sse` (avoiding i686 x87 stack round-trips) + cached GS draw state cut 1P SE1 race to `13.4-14.8 ms/f` (60+ FPS) and 2P SE1 to `28.7-30.1 ms/f`.
