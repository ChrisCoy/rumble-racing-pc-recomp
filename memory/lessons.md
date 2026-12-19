# Lessons & Reusable Knowledge

Concrete gotchas only. Verbatim pre-compaction: `memory/archive/lessons-2026-12-18-iter112.md` (older `-iter083`, `-iter045`, ...); memdiff log `memory/MEMDIFF.md`.

## Process
- `raylib.h`/`rlgl.h` only in `src/platform/raylib/`. BYOD: never commit `ps2gamefiles/`, `local/`, assets, ELFs/IRXs, build output, `ps2-decomp/work/`, `mods/debug_sandbox/build/`. Steps must move the REAL game forward.
- Windows: Edit for `\n`/backslash strings; `D:/...` paths to Python; src CRLF (newline=''). Shared dirty files: stage own hunks (`git diff -U2` -> filter -> `git apply --cached --recount`).
- ps2-decomp / `tools/legacy_common.py` edits reach build-32 only after re-configure (`cmake -S . -B build-32`).

## Build & Link (`build-32`)
- i686 llvm-mingw, `-static-libgcc -static-libstdc++` (else 0xc0000139); `-fno-strict-aliasing -ffp-contract=off -fwrapv -frounding-math` on `rr_game_legacy`. `--image-base=0x100000`, 31 MB `.arena` first, sections merged (`MSYS_NO_PATHCONV=1`); MMIO + uncached mirrors (+0x20000000/+0x30000000) via `rr_compat`. ELF `.text` off = `vaddr-0x100000+0x100`.
- Override = `overrides/<f>.c` + `legacy_exclude.txt` + drop from `legacy_sources32.txt` + `RR_SYM_PREFIX=_ RR_NM=<CMAKE_NM> python tools/gen_link_support.py ...` (also for new legacy data externs; keep only the absyms hunk if stubs gain unrelated entries). Its `LIBC` list must name every CRT/compiler helper (`_alloca`, `__chkstk`, `__divdi3`, `fwrite`, `puts`, math) or stubs shadow them. Host FS = Win32.
- Faults: `tools/resolve_addrs.py`. `rr_stub_hit` watchdog = spin on a stub (`*_is_idle/ready`=0). `build-32-trace`: only `--target rr_game` (tests fail on `__cyg_profile_*`); rebuild after every port fix before fnoracle/`calls` captures (#82). `RR_MXCSR_CHECK=1`.

## 32-bit Legacy ABI
- `$gp`=`GAME_GP=0x001F16F0`; `D_0000XXXX` (0x8000..0xFFFF) = negative gp offsets. div by 0: `fix_div_by_zero`. NULL low reads (EE 0..0x7FFFF readable): `fix_null_low_reads` + `strcpy/strcat --wrap`.
- cdecl: `u64` ptr args shift stack; `s32` fn declared `extern s64` reads garbage edx; fn-ptr callbacks pass all arg regs the original sets (zeros too). Unprepped `overrides/*.c`: mixed f32+int params = floats first (fn-ptr vars/casts too); `(f32)bits` of `mtc1` = bug.
- Prep silently drops unparseable lqc2/sqc2 asm to `;`. Live VU0 hand-offs: grep legacy_src for `rr_vu0_vf` (`track_collide_obb_terrain` 0x163400 -> vf20..27 -> `phys_solve_wall_contacts`; `render_obj_shadow_init` vf11=1.3f). Physics: `RR_ORACLE_DUMP` + `oracle_lockstep.py`.
- COP0 `$9` -> `ps2_mfc0_count()` (`$12`->0) else camera culls cars; `gs_ot_kick` adds kick ticks to `D_001F4AD0.last_count`. PRNG seeded from Count in `game_mode_init` (0 = always Bad Gas); LCG gp-0x7f88.
- Callbacks via `rr_fn_register_ps2`: `func_001CB780` plate TEX0, `func_0013F280` attachment mesh, `func_001817D0` Stunt bonus, `func_0014A580/A590` phys_obj, `func_001470F0/00147140` thrown power-ups. No-op stand-ins in `ps2_missing_functions.c` can leave blocks zero (0x001C0440 mesh-grid cb, #49).
- HAL overrides keep every GAME-RAM side effect (diff vs decomp for D_/gp stores): heap allocs even if unused, `D_001EF384++` + field latch in `gs_swap_buffers` AND `gs_wait_vsync` (#61), stubbed fns' `gs_wait_vsync` calls. EE->IOP consumers replay EE queue bookkeeping (cursors, job records, SifCmdHeader, IRX ring addrs) and `audio_cmd_alloc` retail packets (func_001AC3F0 = cmd 0x0A).

## EE FPU exactness
- mul/add RZ, div/sqrt RN: MXCSR RZ+FTZ+DAZ (`ee_fpu.c`); `ee_fpu_cc.py` brackets div/sqrt/double to RN. `(s32)(k*angle)` flips -> `ps2_mul_s`/`ps2_cvt_w_s`. div.s x/0 = +-MAX (`ps2_div_s` + `fix_ee_div_zero`; native 0xFFC00000 = this). `-frounding-math` stops clang RN folding.
- PCSX2 add/sub masks smaller operand's low `expdiff-1` bits (unmasked `x -= dt` drifts 1 ulp/frame). `tools/ee_fpu_mask.txt`: whole files w/o COP2; mixed FPU/VU0 = line lists / `stem:~A-B` (COP1 op 0x11 fmt 0x10 funct 0/1/0x18/0x1c vs COP2 op 0x12; `local/fpuops.py`). Delete .obj after edits. ps2tr `PS2TR_MASK_ADD=0`/`MASK_ONLY`/`MASK_HITS`; C++ fast path UNMASKED -> `PS2TR_PY_ONLY=1`.
- Plain `a.x += b.x` can be VU0 `vadd` (#46) and "mixed" census can be wrong: confirm COP2 via `ps2tr.binary.original_insns` per pc before line-masking (#81/#82). Census `ee_fpu_mask_gen.py` maps files w/o `@orig` via function_map `path`; rerun after adding decomp files.
- Native mods are EE code (ee_fpu_cc + `debug_mod` mask; launcher matches ABSOLUTE `/src/mods/<x>/`, `/legacy_src/`).
- Host libm ulps NOT benign: newlib float libm `src/sdk/libm` (`_EE_LIBM`, logf #80); still host: asinf/acosf/fmodf/expf/sqrtf.

## GS / VIF1 / VU1
- DMA END qwc>0 carries data; VIF1 DIRECT not 16-B aligned. VU1: E-bit ends after delay slot; SQ base=IT, LQ/ISW/ILW base=IS; DMEM[69],[94] clipper GIFTAG, [122]=128.0f; Q delay + 4-cycle MAC latency matter.
- VU1 AOT `gen_vu1_rec.py` (uncommitted output); `RR_VU1_INTERP=1`; `RR_VU1_VERIFY=1` must be 0 mismatches. No `getenv()` in hot paths.
- Alpha test per-tri at 0x80=1.0; race = GEQUAL 0x80 + AFAIL FB_ONLY. Vertex colour doubled only TME=1; IIP=0/sprites flat. ALPHA 0x48 add, 0x89 fade (ping-pong RTs), 0x46 shadow, FIX via c=2, 0x62 = Subtract + CLAMP_1.
- Raylib: ctx via `eff_prim.CTXT`; tex key `(dbp,psm)`, PSMT8 often 16-bit CLUT + TEXA; `rlBegin` before `rlSetTexture`; flush before screenshot; offscreen 2D clears depth. Skip RGB-masked passes and FB self-blits (TBP0=0x0700).
- Scale: field Y 2x; y_scale needs XYOFFSET centre; X `640/(fbw*64)` if 0<FBW<10; SCISSOR +1. Dyn car shadow: y_scale 1, x_scale 640/512; RT quads keep Q.
- Present = `gs_swap_buffers()`; pump `rr_cd_poll()` there and in drain spins. `mpeg_play_movie((flags&0xff)|1)` before `mpeg_render_begin()`.

## IPU / FMV
- `ipum` CTRL/DTD at src[0x10]; compile real `ipu_image_free.c`. `.FLM` = MGAV/LLIF/2GPM -> libmpeg2 (`mpeg_host.c`); FMV audio outside `g_audio_paused`.
- Bit-exact (`ipu_decode_image.c`): integer IDCT PERMUTED scan `j=((s&0x36)>>1)|((s&0x09)<<2)`; iq = SETIQ bytes (0x1DBEE0) by scan pos; IDEC qscale = QSC raw; CSC 6-bit fixed, alpha 0x80; no mismatch control. IPU/DMA output never trips PCSX2 memchecks: probe RAM at ELF entry (start_paused); iterate offline in local/memdiff/ipu/.

## Audio (`audio_iop_host.c`)
- Kinds 3/4/7 release chunks; reply status data[4..15] = IOP echo of last parsed cmd buffer's state block (buf+4) except 4=0x3B, 6=b5*3/4, 9=b8, 11=b10 (#64; byte 7 0x4B in fades unmodeled); XFER_IN_FLIGHT 1 until next poll; 0x1C emitters key-on next variant, never loop; pause ops set `g_world_paused`; `0x03`/`0x1A` gains GUESSES (x0.45/x0.20), IRX 0x9acc distance model.
- Engine `buf+0xA40+r*0x40`, listener `+0xC40`; cmd bufs 0x002400C0+i*0xCC0 (poll both). IOP state follows GAME time (`RR_DETERMINISTIC`). Replies follow EE consumer order; completion side effects after last drain.

## Memcard / Pad
- Buffers 64-B aligned; `RR_MC_DIR=local/memcard_empty`. vs PCSX2 (#62): mcman fds 0-based; GetDir in card order with real dates ('.' = own root-entry dates) -> `mcd_extract.py` `.mcdir` manifests; re-extract parity card after pulling; `local/parity/memcard/cardP0/.mcinfo` must exist.
- GetInfo (#63/#65): models PCSX2 from `.mcinfo` (`mcd_extract.py --image1 Mcd002.ps2`): Mcd002 unformatted (-2, free 0), port0 -1 then 0, free = free FAT entries in [0, cpc*1000/1024+1). Latency in presented frames (`rr_clock_det_frame`, not polls); formatted GetInfo 6 after GetDir or Open+Read, 4 after Close. Phase shifts move later memcard words: watch `D_0022B1CC`, `RR_MC_TRACE=1`.
- Deterministic runs never read live host input (`g_input` off under RR_DETERMINISTIC).
- Pad `libpad_host.c` (#60): ID 4 frame 1 -> SetMainMode -> FindPad 18 polls -> ID 7 frame 20 -> ActAlign busy 4 -> first Read frame 25; Read 0x00 0x79 + active-low + sticks + 12 pressure. `D_001EF600[port]+2` active-high byte-swapped (Cross 0x0040, Start 0x0800, Left 0x8000); headless boot needs `cross` at memcard.

## Mods, Sandbox, Parity
- Mods: JAL hooks -> `-Wl,--wrap` + `rr_mod_flags`/`__real_`; data fn addrs need `rr_fn`. `run_ab.py`: AI diverges in seconds; strip PS2 reload silence; cached PS2 refs keyed by scn text -> `--refresh-ps2` after stub changes.
- ai_driver swaps car+0x158 (player_info -> AI struct): callees reading it as player_info (car_powerup_reset_all via respawn) need the human pointer back (#58).
- 14-car award overflow: `cfg[8]=0x3FFF` overflows `ctx+0xAC4` -> fault in `ui_exit_to_main_menu_and_reenter`. Still CPU car: unlink `gp+0x1178`, car+0xEC=1, control byte car+0xEC+0x34.
- Parity: frame = one `gs_swap_buffers`; Win10 <20348 `rr_loopback --system`; all-zero WAV / `frame 25` exit = broken env; ssim ±0.03 -> `--native-only`; `gp+0xAF4 5` -> Race Selection; PRNG pokes before final track-preview cross. MXCSR doesn't explain race settle offset.

## Memdiff (`tools/memdiff/`)
- Read `memdiff.md` "Behaviour" first (timeline step shift, trajcmp.py gap, first moved heap block; word diffs inside moved blocks are consequences). `run.py --compare-only` re-diffs in seconds; native dumps tied to the exe that wrote them (host fn ptrs via its nm) -> re-run `--native-only` after rebuild.
- Native = PS2 minus 0x30000000/0x20000000 (override dropped uncached alias). `D_xxx` = nearest symbol below. Dumps 0x100000-0x1F00000 (file offset = addr-0x100000; camera stack 0x1F22xxx needs explicit `dump`).
- Timing classes (poke, not bug): CDVD load timing (`#! field-phase 1`; PS2 load loops spin gs_wait_vsync ~150x/frame); Count busy-wait dt 20/21 (`D_001F22C0`, first dt gp+0xBCC); clock-seeded state after `math_rand_sys_init`; host audio phase (`#! music-lag N`); car-physics clock `gp-0x700` -> poke 0 before race (#102); car_select physics PRNG follows CD load length (#68).
- PRNG seeds: Count seed consumed within a frame -> `#! rand-seeds`; race seed stored in replay header `[D_001F4D30]+4` (0x24B394) of any PS2 race dump (else invert LCG x16807 mod 2^31-1; never a `calls` run, #74). Header change = re-stamp `runs/<scn>/ps2/ok.json` (#101). Scratch scns get fresh PS2 Count seeds: check `[mod] rand seed` + g_rand_a_table (#92); copying menu_extras' seeds kept the race aligned (#98).
- FMV: pad counters `D_001EF388`/`D_001EF640` = mpeg_player_run_loop spins; movies have no gs_swap_buffers; `calls 0x123090` + watchcmp run-lengths find hidden loops (#66).
- Recorder: dumps lag 2-3 frames, arm at frame 3; PS2 memcheck misses DMA (native watch pc in host memcpy + spr_vif_* = SPR->RAM); PS2 `watch` can drop/blind real stores (#57/#60/#97) -> trust native watch.csv, dump before watching or in a scratch scn; PS2 watch VALUE can be stale-constant (#127: 309 writes all the first value while the object spun) -> watchcmp 'value differs' is unreliable, take the PS2 value from dumps; sqc2 lanes may be wrong; `sq` watch logs one word (compare full 16 B, #95). Native watch = x86 debug regs: max 4 per run (#91). If ps2 rc=1 only from recorder_stop after dumps, write ps2/ok.json by hand. watchcmp 'writer sequence differs' at load frames (util_mem_set as `__cxa_new_handler`) -> compare frames after load (#98).
- Disasm: capstone misdecodes R5900 lq/sq/lqc2/sqc2 -> `ps2tr.binary.disasm(image().read(addr,n),addr)`. Resolve native EIPs: `resolve_addrs.py build-32/rr_game.exe <'anchor game_main=..' + 'at XXXXXXXX' lines>`.
- fnoracle: ALWAYS `--tol 0`; compares RAM words + call trees only, NOT float returns (pure leaf "agrees" with 0 words, #90); can't replay host-stack ptr args (go to caller); never load retail ELF over RAM above `text_end()`. Then calldump + `fnoracle.py inputs NATIVE.lcr PS2_CALLDUMP.bin` (`calls ADDR` + `RR_PS2_CALL_DUMP=N`), patch-bisect PS2 words; 'agree' on a big fn -> compare helpers one level down. `calls` scns run build-32-trace. DIFFER vanishing under PS2TR_MASK_ADD=0 = missing add mask: bisect `PS2TR_MASK_ONLY=lo-hi` to one pc (#84). 1-ulp diff surviving all 'agree': search dumps for the value, diff the struct's (b-a)/t rate fields (#91).
- Stale stack COPIED: seed PS2 values / 0x5EED000n env-gated in `build-32/legacy_src`, `--native-only`; only seeded words move => accepted; seed shared copiers by obj addr. Proof: watchcmp names copier; retail fn has no `sw/sq/swc1 ..(sp)` to range + constant diff count (#50). Caller-stack mesh/matrix rows: check C for never-stored fields (#95).
- Stale stack CONSUMED: word differing only build-32 vs build-32-trace = host stale stack (#56); constant across cached PS2 dumps -> seed via `legacy_common` fix_missing_stores (`padNN[]` can hide stores); PS2 value changing between captures = history garbage: settle (#96). Behaviour-changing reads (phys_collider_base_init `*(void**)desc` from car_create frame; pattern fill faults) -> settle as object-type rules in `stale_rules.txt`. Native-only scratch: `local/memdiff/scn/native_only.py`.
- Stale heap (#54): words before heap header / node data ptr are slack; `calls 0x123ED0`/`0x120330` show data end; find differing free via heap_alloc 0x120E60 / heap_free 0x121230 / res_ready_enqueue 0x123BE0 (AUDIO.IRX frees banks later).
- Sysheap `0x8002xxxx/0xA002xxxx FFFFFFFF` pairs = SDK thread stack (`[D_001EEFA8]`): hal via `tools/memdiff/sdk_words.txt` (#55). IOP words constant across refs = IRX constant.
- Packets: compare settled RS qwords (0x1F08F0..); REF tags differing only in address -> compare targets. gs_ctx GP32(-0x7B50)=0x1F08F0 (= *0x1E9BA0, groups stride 0x50); render_build_draw_constants leaves out_rows row3 + out_consts+0x00..0x0B / [0x88..0x9B] stale (accepted, #97).
- Text logs compared across native (32-bit CRT printf) and PS2 (Python %-format) can round the same float differently (-42.999542 -> '-42.999' vs '-43.000'): before chasing a sub-print-precision diff, compare raw words in a dump (#114).
- fnoracle `--frames A:B` can capture fewer frames than asked (3909:3911 dumped only 3909, twice in race_ai_08): start the range AT the frame of interest (F:F+2), never one before it. Cause (#118): `--max` (default 4) caps TOTAL dumps over the whole range (tests/rr_trace.cpp g_or_max), so per-car fns in a 8-car race need `--max 8` per frame; a no-arg fn (sig 0F 0I) only compares a handful of words -> 'agree' there clears nothing. Same for fns whose args are game-heap actor ptrs (actor_collide_pair #119: 0-3 words) -> use watch+watchcmp on the target word instead.
- race drift chase (#122): bisect with a scratch scn of full DUMPS (scn prefix up to the first race dump + a few `wait N; dump bF`): PS2+native run took ~3 min, far cheaper than calldumps; find the last bit-exact dump, then fnoracle `--tol 0` (default 1e-5 hid a 1-ulp car-tick bug for #115-#121) on the per-car fn at a frame just after it. To check calldump-vs-lcr state, diff the words directly (inputs summary can hide objects).
