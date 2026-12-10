# Lessons & Reusable Knowledge

Concrete gotchas only. Full detail (audio op tables, FLM layout, pad bits, parity noise figures): verbatim `memory/archive/lessons-2026-12-09-iter001.md` (older: `-iter015`, `-2026-12-08-iter002`, `-2026-12-06-full`).

## Process
- `raylib.h`/`rlgl.h` only in `src/platform/raylib/`. BYOD: never commit `ps2gamefiles/`, `local/`, assets, ELFs/IRXs, build output, `ps2-decomp/work/`, `mods/debug_sandbox/build/`. Every unattended step must move the REAL game forward.
- Windows: Edit for strings with `\n`/backslashes; `D:/...` paths to Python; src is CRLF (python newline=''). Edited ps2-decomp sources or `tools/legacy_common.py` need `cmake -S . -B build-32` reconfigure.

## Build & Link (`build-32`)
- i686 llvm-mingw, `-static-libgcc -static-libstdc++` (else Git's libstdc++-6.dll -> 0xc0000139); `-fno-strict-aliasing -ffp-contract=off -fwrapv` on `rr_game_legacy`. Arena: `--image-base=0x100000`, 31 MB `.arena` first, sections merged (`MSYS_NO_PATHCONV=1`); MMIO + uncached mirrors (+0x20000000/+0x30000000) via `rr_compat`. ELF `.text` off = `vaddr-0x100000+0x100`.
- Override = `src/game/overrides/<f>.c` + `legacy_exclude.txt` + remove from `legacy_sources32.txt` + rerun `gen_link_support.py`. Its `LIBC` list must name every CRT/compiler helper used (`_alloca`, `__chkstk`, `__divdi3`, `fwrite`, `puts`, math…) or stubs shadow them (`-O2` folds printf->puts/fwrite). Host FS = Win32 API (CRT stat/opendir stubbed).
- Faults: `eip` -> `tools/resolve_addrs.py`. `rr_stub_hit` watchdog = spin on a stub (`*_is_idle/ready` returning 0).

## 32-bit Legacy ABI
- `$gp` register var must init `GAME_GP=0x001F16F0`; `D_0000XXXX` (0x8000..0xFFFF) = negative gp offsets. `div` by 0: `fix_div_by_zero`.
- cdecl traps: `u64` pointer args shift stack; `s32` fn declared `extern s64` reads garbage edx; fn-pointer callbacks must pass all arg regs the original sets, zeros included (`fx_burst_update` cb needs a2=a3=0).
- `overrides/*.c` aren't prepped: mixed f32+int params = floats first (also fn-ptr vars/casts/struct members); `(f32)bits` of `mtc1` patterns is a bug.
- Hidden VU0 hand-off: `track_collide_obb_terrain` 0x163400 -> vf20..27 -> `phys_solve_wall_contacts` 0x14E240 (`sqc2`), emulated via `rr_vu0_vf`. Read VU loads before calling them unmodelled (`render_obj_shadow_init` vf11=1.3f). Physics: `RR_ORACLE_DUMP=FROM:TO` + `tools/oracle_lockstep.py`.
- NULL low reads (EE 0..0x7FFFF readable): `legacy_common.fix_null_low_reads` + `strcpy/strcat --wrap` (`ps2_low_ram_str.c`); expect more on untested paths.
- COP0 `$9` -> `ps2_mfc0_count()` (only `$12`->0), else `perf_frame_end` overflows and camera culls cars; `gs_ot_kick` adds kick ticks to `D_001F4AD0.last_count`. PRNG seeded from it in `game_mode_init` (0 = always Bad Gas, fx spread 0): check RNG first when random things look stuck. State: LCG gp-0x7f88, counters gp-0x1500/-0x155c, tables gp-0x14f0/-0x1550.
- Callbacks: `func_001CB780` plate TEX0; `func_0013F280` attachment mesh; `func_001817D0` Stunt time-bonus (`rr_fn_register_ps2`); `func_0014A580/A590` phys_obj render/transform; `func_001470F0/00147140` thrown power-ups -> `overrides/powerup_proj_callbacks.c`.

## GS / VIF1 / VU1 (`gs_ot_kick.c`, `vu1_exec.c`)
- DMA END tag with qwc>0 carries data; VIF1 DIRECT not 16-B aligned. VU1: E-bit ends after delay slot; SQ base=IT, LQ/ISW/ILW base=IS; `vu1_init_all` must fill DMEM[69],[94] (clipper GIFTAG) and [122]=128.0f; microcode relies on Q delay + 4-cycle MAC latency.
- VU1 AOT `tools/gen_vu1_rec.py` -> `build-32/generated_vu1/` (never committed). `RR_VU1_INTERP=1`; `RR_VU1_VERIFY=1` must be 0 mismatches, verify in-process (runs nondeterministic). Profiling `RR_SAMPLE_PROF`, `RR_PROFILE`, `RR_GS_HASH`; no `getenv()` in hot paths.
- Alpha test per-tri at PS2 scale (0x80=1.0); race = GEQUAL 0x80 + AFAIL FB_ONLY (2 passes). Vertex colour doubled only for TME=1; IIP=0/sprites flat (last vertex).
- ALPHA: 0x48 add, 0x89 Cd*C fade (ping-pong RTs), 0x46 shadow, FIX via c=2, 0x62 `(0-Cs)*FIX+Cd` prop shadows = Subtract blend + per-tri CLAMP_1 (A/B: `RR_GS_NO_SUBTRACT/NO_CLAMP`).
- Raylib: both contexts via `eff_prim.CTXT`; texture key `(dbp,psm)`, PSMT8 often 16-bit CLUT + TEXA; `rlBegin` before `rlSetTexture`; flush before screenshot; set BILINEAR explicitly; offscreen `draw_triangles_2d` must clear depth test/write. Skip RGB-masked passes and un-uploaded FB self-blits (TBP0=0x0700).
- Scale: field Y 2x, frame 1.0; y_scale needs XYOFFSET centre too (not SCISSOR alone); X `640/(fbw*64)` if 0<FBW<10; SCISSOR +1 inclusive.
- Dyn car shadow: mask_draw y_scale 1 AND fixed x_scale 640/512 (LODs 512x256..64x64, FBW=w/64; FBW-derived stretched far-LOD shadows). RT-sampling quads keep Q.
- Present boundary = `gs_swap_buffers()`; pump `rr_cd_poll()` there and in stream drain spins. `mpeg_play_file` must call real `mpeg_play_movie((flags&0xff)|1)` before `mpeg_render_begin()`.

## IPU, Audio, Memcard, Pad
- IPU: `ipum` 1-byte CTRL/DTD at src[0x10]; compile real `ipu_image_free.c` (leaked 1 MB blocks corrupt SE1 txf). `.FLM` = MGAV/LLIF/2GPM chunks -> libmpeg2 + `g_flm_ring` in `mpeg_host.c`; movie quads no depth/scissor; mix FMV audio outside `g_audio_paused`.
- Audio (`audio_iop_host.c`; full kind/op/volume tables in the archive): kinds 3/4/7 must `stream_chunk_release_enqueue`; `audio_poll_iop_reply` must set `GP8(0x1FD9)=1` and call `audio_speech_on_iop_done()`; banks replaced by key, not appended; Cshd variants round-robin; 0x1C emitters key-on next variant per tick, never force-looped; pause ops set `g_world_paused` (UI 0x21 stays); `0x03`/`0x1A` gains are GUESSES (x0.45/x0.20) though IRX uses the 0x9acc distance model (0x1A vol=strength<<10). Engine telemetry `buf+0xA40+r*0x40`, listener `buf+0xC40`; EE cmd buffers 0x002400C0+i*0xCC0 double-buffered: poll both. `RR_AUDIO_DUMP_BANKS=<dir>`.
- Memcard: `sceMc` buffers 64-B aligned (else err 0x15); use `RR_MC_DIR=local/memcard_empty` (stale memcard0 locks Rookie cars).
- Pad: `D_001EF600[port]+0x02` active-high byte-swapped (Cross 0x0040, Start 0x0800, Left 0x8000…); `scePadGetState` must return 6 else auto-pause. Headless boot needs `cross` at memcard screen.

## Mods & Sandbox
- Mods: JAL hooks -> `-Wl,--wrap`, check `rr_mod_flags` else `__real_`; floats-first prototypes; fn addrs in data need `rr_fn`; `rr_mod_register_syms` for control-server `sym`.
- A/B `run_ab.py`: decomp test bodies unchanged; closed-loop AI diverges in seconds (coarse metrics); native reloads finish inside the CROSS tap, PS2 reload = seconds of silence (strip).
- 14-car award overflow: `cfg[8]=0x3FFF` on empty profile overflows 14-slot list `ctx+0xAC4` into trophy award (`+0xAEC/+0xAF4`), fault in `ui_exit_to_main_menu_and_reenter`, timing-dependent.
- Still-obstacle CPU car: unlink from AI list `gp+0x1178`, car+0xEC flags=1, controls 0, re-teleport ~3 s; control byte car+0xEC+0x34 (1 steer,2 rev,4 gas,8 brake); contact within ~0.5 m.

## Parity (`tools/parity/`, `tools/memdiff/`)
- Frame = one `gs_swap_buffers`; PS2 audio is wall-clock (reloads = ~8 s silence: name marks `stall_*`). Win10 <20348: `rr_loopback --system`. Any .scn edit re-records video AND audio (can clobber a good ref). All-zero WAV (rc=5) or `exit loop ... frame 25` = broken env, not the scenario.
- Always add `shot` lines (0 = silent pass). Don't shoot main-menu carousel/intro orbit. ssim noisy (±0.03 race, refs 0.74 vs 0.82): judge via `--native-only` on cached refs. End scenarios ≥1.5 s after last mark. PCSX2 non-GS_SWAP breakpoints report first hit only. `[Pad2] Type`=DualShock2 for 2P.
- DSL: verify poke addrs in ps2-decomp/src first; negative gp `gp+-0x7f88`; STATE poke `gp+0xAF4 5` -> Race Selection; results need real finish. AI roster rolls at race load: PRNG pokes before final track-preview cross. `log u32 [0x1F1CA0]+off` (heaps differ per side). MXCSR does NOT explain race car settle offset.
- Deterministic clock (RR_DETERMINISTIC): every PS2 vsync wait (gs_wait_vsync, gs_swap_buffers) must jump the virtual Count to the boundary, else timer_start phases differ and the race step dt (Count-based, 1/1200 s ticks) diverges. Check per-frame dt with scn `log u32 0x1F22B4` before chasing physics diffs.
- EE float vs SSE: mul.s/add.s round toward zero (div/sqrt nearest). Harmless at 1 ulp, but `(s32)(k*angle)` table indices flip at integer boundaries -> use host-shim `ps2_mul_s`/`ps2_cvt_w_s` (prep `fix_ee_trig_index`); look for the same pattern when a fnoracle `--tol 0` diff is ~1e-4 instead of 1 ulp. fnoracle default `--tol 1e-5` hides these: use `--tol 0`.
- EE FPU mode in the port: game thread MXCSR RZ+FTZ+DAZ (`ee_fpu.c`), legacy_src div/sqrt/double ops switched to nearest per instruction by the compiler launcher `tools/ee_fpu_cc.py` (asm rewrite, `ldmxcsr` brackets; only legacy_src, overrides untouched, other exes keep host mode). PCSX2 FPU add-class ops additionally mask the smaller operand's low `expdiff-1` mantissa bits (iFPU.cpp FPU_ADD_SUB; ps2tr models it for add/sub and the ACC forms, `PS2TR_MASK_ADD=0` / `PS2TR_MASK_ONLY=a-b` / `r5900.MASK_HITS`); native: `tools/ee_fpu_mask.txt` (whole files without COP2 math + hand-picked lines of mixed FPU/VU0 files) -> ee_fpu_cc.py IR rewrite to an inline masked helper. VU0 lanes are NOT masked, and in the C they are plain float loops too, so mixed files need line lists or `stem:~A-B` (all but the VU0 helper bodies: inlined adds keep the helper's !dbg line; inline VU0 loops in the body must be excluded too). Rebuild: delete the .obj (mask list change does not retrigger ninja) (find lines: MASK_HITS pc -> ps2tr.binary.disasm -> C line). To prove "PCSX2 vs interpreter" rounding: patch ALL PS2 calldump words into the capture and re-run the interpreter (`local/memdiff/patch_bisect.py` pattern); unchanged result => op semantics, not inputs.
- PRNG pokes must come before the first draw you compare: the sandbox race loads, spawns and runs the first `car_update_physics_tick` (which draws g_rand_b_table) before STATE==4 -> poke at `until u8 FE == 0`. When fnoracle "agrees" but PS2's result differs, record PS2 RAM at the call entry (`calls ADDR` + `RR_PS2_CALL_DUMP=N` -> ps2/calldumps/) and run `fnoracle.py inputs CAPTURE.lcr DUMP.bin`; bisect by patching PS2 words into the native capture and re-running the interpreter (local/memdiff/inputs_bisect.py pattern).
- PCSX2 write memchecks stop BEFORE the store: watch values are now rebuilt from the source register (ps2_run.py Watcher._stored_bytes); runs recorded before 2026-12-10 log the old value (PS2 sequence one write behind native).
