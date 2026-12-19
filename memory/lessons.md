# Lessons & Reusable Knowledge

Concrete gotchas only. Verbatim pre-compaction: `memory/archive/lessons-2026-12-20-iter173.md` (older `-iter156`, `-iter136`...); memdiff log `memory/MEMDIFF.md`.

## Process / Build (`build-32`)
- `raylib.h`/`rlgl.h` only in `src/platform/raylib/`. BYOD: never commit `ps2gamefiles/`, `local/`, assets, ELFs/IRXs, build output, `ps2-decomp/work/`, `mods/debug_sandbox/build/`. Windows: Edit for `
`/backslash strings; `D:/...` paths to Python; src CRLF (newline=''). Shared dirty files: stage own hunks (`git diff -U2` -> `git apply --cached --recount`).
- ps2-decomp / `legacy_common.py` edits: RE-CONFIGURE `build-32` AND `build-32-trace` (prep copies at configure). `build-32-trace`: only `--target rr_game`, rebuild before fnoracle/`calls`.
- i686 llvm-mingw, `-static-libgcc -static-libstdc++` (else 0xc0000139); `-fno-strict-aliasing -ffp-contract=off -fwrapv -frounding-math`; `--image-base=0x100000`, 31 MB `.arena` first, merged sections (`MSYS_NO_PATHCONV=1`); MMIO + uncached mirrors (+0x20000000/+0x30000000) via `rr_compat`. ELF `.text` off = `vaddr-0x100000+0x100`.
- Override = `overrides/<f>.c` + `legacy_exclude.txt` + drop from `legacy_sources32.txt` + `gen_link_support.py` (new data externs too; keep only absyms hunk if stubs gain unrelated entries); its `LIBC` list must name every CRT/compiler helper (`_alloca`, `__chkstk`, `__divdi3`, `fwrite`, `puts`, math). `rr_stub_hit` watchdog = spin on a stub. `RR_MXCSR_CHECK=1`.

## 32-bit Legacy ABI
- `$gp`=0x001F16F0; `D_0000XXXX` (0x8000..0xFFFF) = negative gp offsets. `fix_div_by_zero`; NULL low reads (EE 0..0x7FFFF readable): `fix_null_low_reads` + `strcpy/strcat --wrap`.
- cdecl: `u64` ptr args shift stack; `s32` fn declared `extern s64` reads garbage edx; fn-ptr callbacks pass all arg regs the original sets. Unprepped overrides: mixed f32+int params = floats first (fn-ptr casts too); `(f32)bits` of `mtc1` = bug.
- MIPS delay slot: `sb/sw $v0` right after `jal` stores the PREVIOUS call's result (frontend_init_screens 0x185088/0x1852AC misread -> sliders shifted, engine vol 1/127 saved; difftest cases work/difftest/00184A60 v000/v001). Audio channel "gone" -> check save +0x1900..0x1905 (SFX, Engine, Music, Speech, item4, output).
- Prep silently drops unparseable lqc2/sqc2 to `;`. VU0 hand-offs: grep `rr_vu0_vf` (0x163400 `track_collide_obb_terrain` vf20..27 -> `phys_solve_wall_contacts`; `render_obj_shadow_init` vf11=1.3f). Physics: `RR_ORACLE_DUMP` + `oracle_lockstep.py`.
- COP0 `$9` -> `ps2_mfc0_count()` (`$12`->0) else camera culls cars; `gs_ot_kick` adds ticks to `D_001F4AD0.last_count`. PRNG seeded from Count in `game_mode_init` (0 = always Bad Gas); LCG gp-0x7f88.
- Data-table callbacks need `rr_fn_register_ps2` (else broken TEX0, meshes, Stunt bonus, phys_obj, power-ups). No-op stand-ins (`ps2_missing_functions.c`) can leave blocks zero (0x001C0440).
- HAL overrides keep every GAME-RAM side effect (diff vs decomp D_/gp stores): unused heap allocs, `D_001EF384++` + field latch in `gs_swap_buffers` AND `gs_wait_vsync`, stubbed fns' vsync calls; EE->IOP consumers replay queue bookkeeping + `audio_cmd_alloc` packets.

## EE FPU / VU0 exactness
- mul/add RZ, div/sqrt RN: MXCSR RZ+FTZ+DAZ (`ee_fpu.c`); `ee_fpu_cc.py` brackets div/sqrt/double to RN. `(s32)(k*angle)` -> `ps2_mul_s`/`ps2_cvt_w_s`. div.s x/0 = +-MAX (`ps2_div_s` + `fix_ee_div_zero`; 0xFFC00000). `-frounding-math` stops RN folding.
- VU0 CHOPS: `vrsqrt`/`vdiv` (`ps2_rsqrtf_rz`), `vmul`/`vmulbc` (C RN 1 ulp high in ~half the lanes -> `vu0_mul_rz`), vadd/vsub (`vu0_add_rz`). ps2tr models chop. Test: `local/memdiff/scratch/chop.py`.
- PCSX2 add/sub masks smaller operand's low `expdiff-1` bits (`x -= dt` drifts 1 ulp/frame). `tools/ee_fpu_mask.txt`: whole files w/o COP2; mixed (VU0) files UNMASKED except listed lines / `stem:~A-B` = usual 1-ulp cause: simulate writer with mask model first. Also mask mula/madd/adda chains written as C sums (ACC add masked) and particle idiom `(base + spread*2*rnd) - spread` (fnoracle emitter before caller). 1-ulp DIFFER -> first check its adds/madds are masked.
- COP2 = word `w>>26==0x12` (`local/fpuops.py`); `a.x += b.x` may be VU0 `vadd`, census can be wrong: confirm via `ps2tr.binary.original_insns`. Adding helpers to a decomp file SHIFTS generated lines: reconfigure, re-read mask line numbers in build-32/legacy_src. Rerun `ee_fpu_mask_gen.py` after new decomp files; mask edit rebuilds ~1500 objs (~3 min/dir).
- Native mods are EE code (ee_fpu_cc + `debug_mod` mask; launcher matches ABSOLUTE `/src/mods/<x>/`, `/legacy_src/`).
- Host libm ulps NOT benign: newlib float `src/sdk/libm` (`_EE_LIBM`); still host: asinf/acosf/fmodf/expf/sqrtf.

## GS / VIF1 / VU1 / IPU
- DMA END qwc>0 carries data; VIF1 DIRECT not 16-B aligned. VU1: E-bit ends after delay slot; SQ base=IT, LQ/ISW/ILW base=IS; DMEM[69],[94] clipper GIFTAG, [122]=128.0f; Q delay + 4-cycle MAC latency matter. AOT `gen_vu1_rec.py` (output uncommitted); `RR_VU1_INTERP=1`; `RR_VU1_VERIFY=1` must be 0 mismatches. No `getenv()` in hot paths.
- Alpha test per-tri 0x80=1.0; race = GEQUAL 0x80 + AFAIL FB_ONLY. AFAIL must keep primitive order (pass/fail split = black streaks on menu text): Z of passing pixels, then one colour pass (`RR_ATEST_SPLIT_FB_ONLY=1` A/B). ui_text alpha 0xFF ~1x on PCSX2: no 2x As.
- Vertex colour doubled only TME=1; IIP=0/sprites flat. MODULATE Cs=Ct*Cf>>7 up to 2x (HUD font): every plain MODULATE tri gets tri_flags bit 256 (uint16, state-only) -> color_scale 255/128. Never derive tri flags from vertex data (batch explosion; `batches=` in RR_PROFILE).
- ALPHA 0x48 add, 0x89 fade (ping-pong RTs), 0x46 shadow, FIX via c=2, 0x62 Subtract + CLAMP_1 + mip 0 only. FB feedback (CT32, TBW 8, TBP0 0/0x700 = OTHER field buffer) = previous-frame RT (motion/turbo blur, `RR_NO_FB_FEEDBACK`). Double-buffer FBP 0/0x38 toggles (D_001EF384&1): never match TEX0 vs current FRAME (dyn car shadows sample PSMT8H TBP0 0). `RR_FB_TRACE`.
- Raylib: ctx via `eff_prim.CTXT`; tex key `(dbp,psm)`, PSMT8 often 16-bit CLUT + TEXA; `rlBegin` before `rlSetTexture`; flush before screenshot; skip RGB-masked passes. Scale: field Y 2x; y_scale needs XYOFFSET centre; X `640/(fbw*64)` if 0<FBW<10; SCISSOR +1.
- Present = `gs_swap_buffers()`; pump `rr_cd_poll()` there + drain spins. `mpeg_play_movie((flags&0xff)|1)` before `mpeg_render_begin()`. `.FLM` = MGAV/LLIF/2GPM -> libmpeg2 (`mpeg_host.c`), FMV audio outside `g_audio_paused`. `ipum` CTRL/DTD at src[0x10]; `ipu_decode_image.c` bit-exact (integer IDCT, PERMUTED scan, SETIQ 0x1DBEE0, QSC raw, 6-bit CSC); IPU/DMA never trips PCSX2 memchecks (probe RAM at ELF entry, iterate in local/memdiff/ipu/).
## Audio / Memcard / Pad
- `audio_iop_host.c`: kinds 3/4/7 release chunks; reply status = echo of last cmd buffer state block (byte 7 0x4B in fades unmodeled); XFER_IN_FLIGHT 1 until next poll; 0x1C emitters key ONE variant per handle, never loop (IRX never reads ENDX); pause ops set `g_world_paused`; `0x03`/`0x1A` gains GUESSES (x0.45/x0.20), IRX 0x9acc distance. Engine `buf+0xA40+r*0x40`, listener `+0xC40`; cmd bufs 0x002400C0+i*0xCC0 (poll both). IOP follows GAME time; replies in EE consumer order; completion side effects after last drain.
- AUDIO.IRX per-car tick 0xa41c fully host-modelled (`rr_audio_update_*`; addr/sfx map in code + archive): engine 0xa9d0, surface roll 0xb114 (table 0x10260), skid 0xb54c, turbo 0xb730, powerup loops 0xbbfc, scrape 0xc07c (table 0x10300); sound table 0x12c40; cmd jump table 0xefe0 (ops 1..0x21; 0x0A/0x1D/0x1E never sent; 0x14-0x16 speech emitter dead = 2D). Voice pool 48. `[audio-carflag]`; disasm local/irx/dis.py.
- Engine/skid gain = IRX 0xc788 (1 to 1 u, 0.25 at 15 u, 0 at 50 u; AI x0.75) + 0x5ed4 pan, constant on/off throttle; AI throttle every 16 ticks. Human NOT slot 0 (op 0x10 byte 1 = -1 for AI; SE1 human = slot 7). Mix check: per-bus RMS in `rr_audio_mix`. `pause_open:LEVEL` fails (SPU2 reverb tail).
- Memcard: buffers 64-B aligned; `mc_host.c` PCSX2 model: fds 0-based, GetDir order + dates from `mcd_extract.py` `.mcdir`/`.mcinfo` (`cardP0/.mcinfo` must exist), GetInfo latency in presented frames; `D_0022B1CC`, `RR_MC_TRACE=1`.
- Pad: deterministic runs never read host input; timeline `libpad_host.c` (first Read f25); `D_001EF600[port]+2` active-high byte-swapped (Cross 0x0040, Start 0x0800, Left 0x8000); headless boot needs `cross` at memcard.
## Mods, Sandbox, Parity
- JAL hooks -> `-Wl,--wrap` + `rr_mod_flags`/`__real_`; data fn addrs need `rr_fn`. `run_ab.py`: AI diverges in seconds; strip PS2 reload silence; PS2 refs cached by scn text -> `--refresh-ps2` after stub changes.
- ai_driver swaps car+0x158 (player_info -> AI struct): player_info readers (car_powerup_reset_all via respawn) need the human pointer back.
- 14-car award: `cfg[8]=0x3FFF` overflows `ctx+0xAC4` -> fault in `ui_exit_to_main_menu_and_reenter`. Still CPU car: unlink `gp+0x1178`, car+0xEC=1, control byte car+0xEC+0x34.
- Parity: frame = one `gs_swap_buffers`; Win10 <20348 `rr_loopback --system`; all-zero WAV / `frame 25` exit = broken env; ssim ±0.03 -> `--native-only`; `gp+0xAF4 5` -> Race Selection; PRNG pokes before final track-preview cross.

## Memdiff (`tools/memdiff/`)
- Read `memdiff.md` "Behaviour" first (first moved heap block = cause); first-divergence dump of an object = its blk@ADDR row in "objects in first-divergence order". `--compare-only` seconds; after rebuild `--native-only`. Native = PS2 minus 0x30000000/0x20000000.
- Full dumps 0x100000-0x1F00000 (0x1F22xxx camera stack needs explicit `dump`); region dumps ~4x cheaper, heap words land in `free`. "Exact at F" = raw ps2/ vs native/ .bin with 1-16-ulp filter.
- Timing pokes (not bugs): `#! field-phase 1`, Count busy-wait dt 20/21 (`D_001F22C0`), clock-seeded state after `math_rand_sys_init`, `#! music-lag N`, `gp-0x700`=0, car_select PRNG follows CD load. Open: 14-vsync shorter native load.
- Seeds: `#! rand-seeds`; race seed at replay header 0x24B394 of a PS2 race dump (not `calls` run); header change -> re-stamp `ps2/ok.json`. Native-only scratch: `run.native()` or `ps2/ok.json`=`{"scn": sha1(scn)[:12]}`. FMV spins `D_001EF388`/`D_001EF640`; `calls 0x123090` + watchcmp find hidden loops.
- PS2 recorder: dumps lag 2-3 f (arm f3); memcheck misses DMA/IPU; `watch` drops stores and a watched qword FREEZES in the PS2 capture -> trust native watch.csv (max 4/run), PS2 values from `calls` dumps without watches. rc=1 from recorder_stop -> write ok.json by hand.
- Native watch of sq/memset word: arm after an earlier `dump`, native-only, fnoracle writer; addr -> C store via objdump of legacy .obj; compare FULL 32-bit results. Writer histogram of watch.csv: only "PS2 has more writes" is proof.
- capstone misdecodes lq/sq/lqc2/sqc2 + COP1 adda/mula/madd -> `ps2tr.binary.original_insns`/`disasm`. printf vs Python % round differently: compare raw words.
- Drift chase: full-dump scn (`wait N; dump bF`) -> last exact dump -> fnoracle per-car fn. First check the object MOVES across PS2 dumps. AI splits can be rubber-banding (race_dist_to_nearest_player) from another car's divergence.
- Call dumps: `calls ADDR [1 0]` + `RR_PS2_CALL_DUMP=N` (per-car: N=16 = 2 f); first k showing a word = writer tick. Unchanged `calls` scn text reuses cache and DROPS calldumps: add a comment. Pair: PS2 calls.csv F+1 = native `<fn>_<F>_<idx>.lcr`, but labels can be off by 2 -> cross-match one car's 0x2A000 object vs all k; check D_00245C98 / 0x24A11C / D_001F22B8.
## fnoracle
- ALWAYS `--tol 0`. Compares pointer-arg RAM + call trees, NOT float returns; void(void) (phys_pairs_solve_all) = no evidence -> watch globals. Runs on NATIVE inputs: 'agree' doesn't clear a dump diff; big fn agrees -> check helpers.
- `--max` (default 4) caps TOTAL dumps from start of `--frames`: per-car fns need `--max 16`. "0 call dumps" -> scn ended (`[scenario] finished at frame=` in stderr.log), add `wait N`.
- `inputs` valid only if native run = memdiff run; skips 1-ulp floats -> `fnoracle.read_lcr` + PS2 calldump .bin (base 0x100000). `run` OVERWRITES oracle/<scn>/. `inputs NATIVE.lcr PS2.bin` patch-bisects. Surviving 1-ulp: diff (b-a)/t rate fields.
- Artifacts: host-stack ptr args (0x0245xxxx / 07F7Fxxx -> test the CALLER); LCR3 = 4 int args; DIFFER only in call dot depth = inlining. Never load retail ELF above `text_end()`.
- Masks: DIFFER gone under `PS2TR_MASK_ADD=0` -> bisect `PS2TR_MASK_ONLY=lo-hi` / complement; C++ fast path UNMASKED -> `PS2TR_PY_ONLY=1`; `PS2TR_MASK_HITS`. `#! mod ai_driver`: judge CPU cars only.
## Stale stack / heap
- COPIED: seed PS2 values / 0x5EED000n in `build-32/legacy_src` + `--native-only`; only seeded words move => accept. CONSUMED: build-32 vs -trace differ = host stale stack; constant on PS2 -> `fix_missing_stores`; changing = settle; behaviour-changing -> `stale_rules.txt`.
- Heap: pre-header/node data ptr = slack; heap_alloc 0x120E60 / heap_free 0x121230 / res_ready_enqueue 0x123BE0 locate differing free. Sysheap `FFFFFFFF` pairs = SDK thread stack (`sdk_words.txt`). Packets: compare settled RS qwords (0x1F08F0..), REF tags -> targets; render_build_draw_constants stale rows accepted.
