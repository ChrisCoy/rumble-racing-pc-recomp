# Lessons & Reusable Knowledge

Concrete gotchas only. Full detail (audio op tables, FLM layout, pad bits, parity noise, memdiff cases): verbatim `memory/archive/lessons-2026-12-12-iter022.md` (older: `-2026-12-09-iter001`, `-iter015`, `-2026-12-08-iter002`, `-2026-12-06-full`); memdiff log `memory/MEMDIFF.md`.

## Process
- `raylib.h`/`rlgl.h` only in `src/platform/raylib/`. BYOD: never commit `ps2gamefiles/`, `local/`, assets, ELFs/IRXs, build output, `ps2-decomp/work/`, `mods/debug_sandbox/build/`. Unattended steps must move the REAL game forward.
- Windows: Edit for strings with `\n`/backslashes; `D:/...` paths to Python; src is CRLF (newline=''). Edited ps2-decomp sources or `tools/legacy_common.py` need `cmake -S . -B build-32` reconfigure.

## Build & Link (`build-32`)
- i686 llvm-mingw, `-static-libgcc -static-libstdc++` (else Git's libstdc++-6.dll -> 0xc0000139); `-fno-strict-aliasing -ffp-contract=off -fwrapv -frounding-math` on `rr_game_legacy`. Arena: `--image-base=0x100000`, 31 MB `.arena` first, sections merged (`MSYS_NO_PATHCONV=1`); MMIO + uncached mirrors (+0x20000000/+0x30000000) via `rr_compat`. ELF `.text` off = `vaddr-0x100000+0x100`.
- Override = `overrides/<f>.c` + `legacy_exclude.txt` + drop from `legacy_sources32.txt` + rerun `gen_link_support.py` (needs `RR_SYM_PREFIX=_`, else 0 data syms). Its `LIBC` list must name every CRT/compiler helper (`_alloca`, `__chkstk`, `__divdi3`, `fwrite`, `puts`, math…) or stubs shadow them (`-O2` folds printf->puts/fwrite). Host FS = Win32 API.
- Faults: `eip` -> `tools/resolve_addrs.py`. `rr_stub_hit` watchdog = spin on a stub (`*_is_idle/ready` = 0). `build-32-trace`: only `--target rr_game` links; `RR_MXCSR_CHECK=1` flags legacy entries/exits with MXCSR != `rr_mxcsr_game`.

## 32-bit Legacy ABI
- `$gp` var must init `GAME_GP=0x001F16F0`; `D_0000XXXX` (0x8000..0xFFFF) = negative gp offsets. `div` by 0: `fix_div_by_zero`.
- cdecl: `u64` pointer args shift stack; `s32` fn declared `extern s64` reads garbage edx; fn-ptr callbacks must pass all arg regs the original sets, zeros too (`fx_burst_update` cb a2=a3=0). `overrides/*.c` aren't prepped: mixed f32+int params = floats first (fn-ptr vars/casts/members too); `(f32)bits` of `mtc1` patterns is a bug.
- Prep drops any lqc2/sqc2 asm its regex can't parse to `;` silently (#32: hex `0x00(%0)` offsets -> uninitialized host stack stored into RAM). Grep build-32/legacy_src for `rr_vu0_vf` to see which hand-offs are live. fnoracle can't replay functions whose pointer args point at the host stack (0x07F5xxxx, "unmapped"); go up to the caller that owns those locals.
- VU0 hand-off: `track_collide_obb_terrain` 0x163400 -> vf20..27 -> `phys_solve_wall_contacts` 0x14E240 via `rr_vu0_vf`; check VU loads before calling unmodelled code (`render_obj_shadow_init` vf11=1.3f). Physics: `RR_ORACLE_DUMP=FROM:TO` + `tools/oracle_lockstep.py`.
- NULL low reads (EE 0..0x7FFFF readable): `fix_null_low_reads` + `strcpy/strcat --wrap` (`ps2_low_ram_str.c`); expect more.
- COP0 `$9` -> `ps2_mfc0_count()` (`$12`->0), else `perf_frame_end` overflows and camera culls cars; `gs_ot_kick` adds kick ticks to `D_001F4AD0.last_count`. PRNG seeded from it in `game_mode_init` (0 = always Bad Gas): check RNG first when random things look stuck. LCG gp-0x7f88, counters gp-0x1500/-0x155c, tables gp-0x14f0/-0x1550.
- Callbacks: `func_001CB780` plate TEX0; `func_0013F280` attachment mesh; `func_001817D0` Stunt bonus (`rr_fn_register_ps2`); `func_0014A580/A590` phys_obj render/xform; `func_001470F0/00147140` thrown power-ups (`powerup_proj_callbacks.c`).
- HAL overrides must keep every GAME-RAM side effect: heap allocs even if unused (`cdrom_init`/`audio_iop_init`, else heap drifts), `D_001EF384++` + field latch in `gs_swap_buffers`. Audit = diff vs decomp body for D_/gp stores. Logging stubs drop the stubbed fn's `gs_wait_vsync` calls (compare `calls 0x00122810` callers). Audio host overrides must still `audio_cmd_alloc` the packets the retail fn sends (func_001AC3F0 = cmd 0x0A ch/vol, memdiff #31): stale cmd-buffer slots in RAM reveal a missing one. A PS2 `watch` with 0 writes = written before frame 1 (boot) or by DMA; disassemble the ELF with capstone (MIPS64 LE, skipdata) when Ghidra is down.

## EE FPU exactness
- mul.s/add.s round toward zero (div/sqrt nearest): game MXCSR RZ+FTZ+DAZ (`ee_fpu.c`); `tools/ee_fpu_cc.py` brackets legacy div/sqrt/double ops to nearest (`ldmxcsr`). `(s32)(k*angle)` indices flip -> `ps2_mul_s`/`ps2_cvt_w_s` (prep `fix_ee_trig_index`).
- PCSX2 add/sub mask smaller operand's low `expdiff-1` bits (ps2tr: `PS2TR_MASK_ADD=0`, `PS2TR_MASK_ONLY=a-b`, `r5900.MASK_HITS`). Native `tools/ee_fpu_mask.txt`: whole files w/o COP2; mixed FPU/VU0 files need line lists / `stem:~A-B` (VU0 lanes/loops unmasked). Delete the .obj after list edits. MASK_HITS pc -> ps2tr.binary.disasm -> C line. +1 ulp gone under `MASK_ADD=0` = missing entry.
- Mixed FPU/VU0 mask lines: scan the ELF function for COP1 add/sub/adda/madd vs COP2 macro ops (local/fpuops.py pattern: op 0x11 fmt 0x10 funct 0/1/0x18/0x1c; op 0x12 bit25) and map to C lines; `x -= dt` countdowns drift 1 ulp/frame unmasked -> objects die a frame early (fewer draws). PS2 memcheck misses some stores (only spawn write seen) - trust the native writer + a bit-exact Python RZ/mask sim.
- `-frounding-math` stops clang RN-folding constant float ops (symptom: 1-2 ulp above RN; `movss <rdata>` in .obj).
- Host libm ulps are NOT benign (trig LUTs -> car drift): legacy uses newlib float libm `ps2-decomp/src/sdk/libm` (`_EE_LIBM`, whole-file masked). Still host: asinf/acosf/logf/fmodf/expf/sqrtf; `libm_fabsf` in `sdk_math_host.c`.

## GS / VIF1 / VU1
- DMA END tag with qwc>0 carries data; VIF1 DIRECT not 16-B aligned. VU1: E-bit ends after delay slot; SQ base=IT, LQ/ISW/ILW base=IS; `vu1_init_all` fills DMEM[69],[94] (clipper GIFTAG), [122]=128.0f; Q delay + 4-cycle MAC latency matter.
- VU1 AOT `gen_vu1_rec.py` -> `build-32/generated_vu1/` (uncommitted). `RR_VU1_INTERP=1`; `RR_VU1_VERIFY=1` = 0 mismatches (in-process; runs nondeterministic). Prof: `RR_SAMPLE_PROF`, `RR_PROFILE`, `RR_GS_HASH`; no `getenv()` in hot paths.
- Alpha test per-tri at PS2 scale (0x80=1.0); race = GEQUAL 0x80 + AFAIL FB_ONLY (2 passes). Vertex colour doubled only TME=1; IIP=0/sprites flat (last vertex).
- ALPHA: 0x48 add, 0x89 Cd*C fade (ping-pong RTs), 0x46 shadow, FIX via c=2, 0x62 prop shadows = Subtract + per-tri CLAMP_1 (`RR_GS_NO_SUBTRACT/NO_CLAMP`).
- Raylib: contexts via `eff_prim.CTXT`; tex key `(dbp,psm)`, PSMT8 often 16-bit CLUT + TEXA; `rlBegin` before `rlSetTexture`; flush before screenshot; BILINEAR explicit; offscreen `draw_triangles_2d` clears depth test/write. Skip RGB-masked passes and un-uploaded FB self-blits (TBP0=0x0700).
- Scale: field Y 2x, frame 1.0; y_scale needs XYOFFSET centre; X `640/(fbw*64)` if 0<FBW<10; SCISSOR +1 inclusive. Dyn car shadow: mask_draw y_scale 1 + fixed x_scale 640/512 (LODs 512x256..64x64); RT-sampling quads keep Q.
- Present = `gs_swap_buffers()`; pump `rr_cd_poll()` there and in drain spins. `mpeg_play_file` calls real `mpeg_play_movie((flags&0xff)|1)` before `mpeg_render_begin()`.

## IPU, Audio, Memcard, Pad
- IPU: `ipum` 1-byte CTRL/DTD at src[0x10]; compile real `ipu_image_free.c` (leaks corrupt SE1 txf). `.FLM` = MGAV/LLIF/2GPM -> libmpeg2 + `g_flm_ring` (`mpeg_host.c`); movie quads no depth/scissor; FMV audio mixed outside `g_audio_paused`.
- Audio (`audio_iop_host.c`): kinds 3/4/7 `stream_chunk_release_enqueue`; `audio_poll_iop_reply` stores the AUDIO.IRX reply status constants gp+0x1FD4/D6/D9/DB = 0x3B/0x2A/0x4B/0x40 (PS2 in every dump; D6/D9 = music/speech enabled tests) + `audio_speech_on_iop_done()`; XFER_IN_FLIGHT stays 1 after submit until the next poll; banks replaced by key; Cshd round-robin; 0x1C emitters key-on next variant per tick, never force-looped; pause ops set `g_world_paused` (UI 0x21 stays); `0x03`/`0x1A` gains GUESSES (x0.45/x0.20), IRX uses 0x9acc distance model (0x1A vol=strength<<10). Engine `buf+0xA40+r*0x40`, listener `buf+0xC40`; cmd bufs 0x002400C0+i*0xCC0 double-buffered (poll both). `RR_AUDIO_DUMP_BANKS=<dir>`. IOP-consumption state follows GAME time (`RR_DETERMINISTIC`: no device, `host_clock.c` mixes 48 kHz per virtual vsync).
- Memcard: `sceMc` buffers 64-B aligned (else 0x15); `RR_MC_DIR=local/memcard_empty` (stale memcard0 locks Rookie cars).
- Pad: decomp pad layer native over `libpad_host.c` (GetState 6 else auto-pause, ReqState 0, InfoMode ID 7, 2 actuators, PressMode 1, Read = 0x00 0x79 + active-low buttons + sticks + 12 pressure). `D_001EF600[port]+0x02` active-high byte-swapped (Cross 0x0040, Start 0x0800, Left 0x8000). Headless boot needs `cross` at memcard.

## Mods & Sandbox
- Mods: JAL hooks -> `-Wl,--wrap`, check `rr_mod_flags` else `__real_`; floats-first; data fn addrs need `rr_fn`; `rr_mod_register_syms` for ctl `sym`.
- `run_ab.py`: decomp test bodies unchanged; closed-loop AI diverges in seconds; PS2 reloads = seconds of silence (strip).
- 14-car award overflow: `cfg[8]=0x3FFF` on empty profile overflows `ctx+0xAC4` into `+0xAEC/+0xAF4`, fault in `ui_exit_to_main_menu_and_reenter` (timing).
- Still CPU car: unlink AI list `gp+0x1178`, car+0xEC=1, controls 0, re-teleport ~3 s; control byte car+0xEC+0x34 (1 steer,2 rev,4 gas,8 brake).

## Parity (`tools/parity/`)
- Frame = one `gs_swap_buffers`; PS2 audio wall-clock (reloads ~8 s: marks `stall_*`). Win10 <20348: `rr_loopback --system`. .scn edit re-records video+audio. All-zero WAV (rc=5) / `exit loop ... frame 25` = broken env.
- Always `shot` lines; skip carousel/intro orbit; ssim ±0.03 -> judge `--native-only` on cached refs; end ≥1.5 s after last mark; non-GS_SWAP bps report first hit only; `[Pad2] Type`=DualShock2.
- DSL: verify pokes in ps2-decomp/src; `gp+-0x7f88`; `gp+0xAF4 5` -> Race Selection; results need real finish. PRNG pokes before final track-preview cross (sandbox: `until u8 FE == 0`). `log u32 [0x1F1CA0]+off`. MXCSR doesn't explain race settle offset.

## Memdiff (`tools/memdiff/`)
- Native word = PS2 value minus 0x30000000/0x20000000: a host override dropped the EE uncached alias (32-bit image arena has no mirrors); keep the alias in RAM, mask 0xCFFFFFFF at deref sites (legacy_common.py fix_uncached_payload). Host fn-pointer words (0x02xxxxxx) must be mapped with the nm of the exe that ran (native/exe.txt; trace build for `calls`).
- Load/CD timing (vsync counters, field latch, load-loop length) is PCSX2 CDVD seek/readahead timing: align with scenario pokes of the PS2 values at an existing dump stop + `#! field-phase 1` (memdiff run.py header -> RR_DET_FIELD_PHASE); scn/cdread.scn pairs reads/completions per vsync.
- Count busy-waits (`race_wait_frame_budget`, 20.02 units = 1 field) end at the VSync irq: PCSX2 dt = 20 or 21 by cycle phase (adding an EE stop flips it) -> timing, align `D_001F22C0` by poke.
- `RR_DETERMINISTIC`: vsync waits jump virtual Count to the boundary (else Count-based dt diverges; check `log u32 0x1F22B4`). Raw Count words -> `clock_words.txt`; SDK words in game bss -> `sdk_words.txt` (hal).
- Trust full dumps + `RR_PS2_CALL_DUMP` calldumps. Recorder region dumps after `until; wait 1` lag 2-3 frames; sqc2 non-lane-0 / memcpy `watch` rows unreliable; runs before 2026-12-10 one write behind.
- fnoracle `--tol 0`; ~1e-4 = index flip. Never load retail ELF (0x100000-0x1EEF80) over RAM above `text_end()`. Stack 10th float arg: test caller. Agrees but PS2 differs: calldump + `fnoracle.py inputs`, patch-bisect PS2 words (`local/memdiff/inputs_bisect.py`, `patch_bisect.py`). First diverging frame: multi `calls/wait/uncalls` + `capture --frames`, k x frame matrix (`local/tmp/cross11c.py`, `pb11.py`).
- Stale stack (native 0 vs PS2 garbage, zeroed `rr_frame_`): seed PS2 values env-gated in `build-32/legacy_src/<file>.c`, `--native-only`; only seeded words move => accepted; seed each call site of shared out-param helpers; ignore host-pointer words.
- Dumps 0x100000-0x1F00000 only (camera 0x01F22FC0 invisible). gp users: scan base=28+imm / lui 0x1F (`gpscan.py`, `luiscan.py`), map via `symbols/function_map.csv`. Boot allocs: `start_paused` + bp `_malloc_r` 0x118CB8 / `malloc` 0x118A28 (`boot_malloc.py`).
- memdiff: state built in game_mode_init right after `math_rand_sys_init(Count)` (e.g. load-screen path D_001F2980, res_build_loadscreen_path) is clock-seeded with no poke point in between -> align by poking the PS2 result at d000, not a bug.
- IOP-produced EE words: collect the PS2 value across ALL cached refs (`local/memdiff/runs/*/ps2/dumps/*.json`: base/size + .bin) before modelling them; constant everywhere (boot..race) = IRX constant, not a ramp/timing (memdiff #29).
- IOP-side counters (reply slot ids etc.): log the PS2 consumer (`calls` on the ack/poll fn) from boot and align the native sequence frame by frame; the recorder arms at frame 3, so boot-time offsets show only as a constant shift. Shared dirty files: stage only your hunks (`git diff -U2` -> filter hunks -> `git apply --cached --recount`) (memdiff #30).
- #33: `fnoracle run` still defaults to `--tol 1e-5`, so a 1-ulp translation bug prints "agree" (#32 chased inputs for nothing) -> always pass `--tol 0`. Quick test of a suspect function: interp its lcr with/without `PS2TR_MASK_ADD=0` (`local/memdiff/hover_mask.py`), `PS2TR_MASK_ONLY=lo-hi` splits caller vs callees. Stop-based `RR_PS2_CALL_DUMP` calldump k need not be native call k (check a slow-moving word). Camera structs live on the PS2 stack (0x1F22xxx, uncompared): `dump NAME 0x1F22A00 0x1000` + own word diff.
- Stale-stack A/B shortcut: when several callers feed one copier (phys_collider_base_init memcpy), seed in the copier gated on getenv + the identity-arena obj address (= PS2 addr); patched build-32/legacy_src survives `cmake --build`, restore by copying the backup back (#34).
