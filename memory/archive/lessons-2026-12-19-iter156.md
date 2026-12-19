# Lessons & Reusable Knowledge

Concrete gotchas only. Verbatim pre-compaction: `memory/archive/lessons-2026-12-19-iter136.md` (older `-iter112`, `-iter083`...); memdiff log `memory/MEMDIFF.md`.

## Process
- `raylib.h`/`rlgl.h` only in `src/platform/raylib/`. BYOD: never commit `ps2gamefiles/`, `local/`, assets, ELFs/IRXs, build output, `ps2-decomp/work/`, `mods/debug_sandbox/build/`. Steps move the REAL game forward.
- Windows: Edit for `\n`/backslash strings; `D:/...` paths to Python; src CRLF (newline=''). Shared dirty files: stage own hunks (`git diff -U2` -> filter -> `git apply --cached --recount`).
- ps2-decomp / `legacy_common.py` / decomp edits need `cmake -S . -B build-32` (+ build-32-trace for fnoracle).

## Build & Link (`build-32`)
- i686 llvm-mingw, `-static-libgcc -static-libstdc++` (else 0xc0000139); `-fno-strict-aliasing -ffp-contract=off -fwrapv -frounding-math`. `--image-base=0x100000`, 31 MB `.arena` first, merged sections (`MSYS_NO_PATHCONV=1`); MMIO + uncached mirrors (+0x20000000/+0x30000000) via `rr_compat`. ELF `.text` off = `vaddr-0x100000+0x100`.
- Override = `overrides/<f>.c` + `legacy_exclude.txt` + drop from `legacy_sources32.txt` + `gen_link_support.py` (also new data externs; keep only absyms hunk if stubs gain unrelated entries). Its `LIBC` list must name every CRT/compiler helper (`_alloca`, `__chkstk`, `__divdi3`, `fwrite`, `puts`, math) or stubs shadow them. Host FS = Win32.
- `rr_stub_hit` watchdog = spin on a stub (`*_is_idle/ready`=0). `build-32-trace`: only `--target rr_game` (`__cyg_profile_*`); rebuild after every fix before fnoracle/`calls`. `RR_MXCSR_CHECK=1`.

## 32-bit Legacy ABI
- `$gp`=0x001F16F0; `D_0000XXXX` (0x8000..0xFFFF) = negative gp offsets. `fix_div_by_zero`; NULL low reads (EE 0..0x7FFFF readable): `fix_null_low_reads` + `strcpy/strcat --wrap`.
- cdecl: `u64` ptr args shift stack; `s32` fn declared `extern s64` reads garbage edx; fn-ptr callbacks pass all arg regs the original sets. Unprepped overrides: mixed f32+int params = floats first (fn-ptr casts too); `(f32)bits` of `mtc1` = bug.
- Prep silently drops unparseable lqc2/sqc2 to `;`. Live VU0 hand-offs: grep `rr_vu0_vf` (`track_collide_obb_terrain` 0x163400 vf20..27 -> `phys_solve_wall_contacts`; `render_obj_shadow_init` vf11=1.3f). Physics: `RR_ORACLE_DUMP` + `oracle_lockstep.py`.
- COP0 `$9` -> `ps2_mfc0_count()` (`$12`->0) else camera culls cars; `gs_ot_kick` adds ticks to `D_001F4AD0.last_count`. PRNG seeded from Count in `game_mode_init` (0 = always Bad Gas); LCG gp-0x7f88.
- Data-table callbacks need `rr_fn_register_ps2` (grep for the list; missing ones broke plate TEX0, meshes, Stunt bonus, phys_obj, thrown power-ups). No-op stand-ins (`ps2_missing_functions.c`) can leave blocks zero (0x001C0440, #49).
- HAL overrides keep every GAME-RAM side effect (diff vs decomp D_/gp stores): unused heap allocs, `D_001EF384++` + field latch in `gs_swap_buffers` AND `gs_wait_vsync` (#61), stubbed fns' vsync calls; EE->IOP consumers replay queue bookkeeping + `audio_cmd_alloc` packets.

## EE FPU exactness
- mul/add RZ, div/sqrt RN: MXCSR RZ+FTZ+DAZ (`ee_fpu.c`); `ee_fpu_cc.py` brackets div/sqrt/double to RN. `(s32)(k*angle)` -> `ps2_mul_s`/`ps2_cvt_w_s`. div.s x/0 = +-MAX (`ps2_div_s` + `fix_ee_div_zero`; 0xFFC00000). `-frounding-math` stops RN folding. VU0 `vrsqrt`/`vdiv` CHOP: `1.0f/sqrtf` over COP2 normalize -> `ps2_rsqrtf_rz` (#128).
- PCSX2 add/sub masks smaller operand's low `expdiff-1` bits (`x -= dt` drifts 1 ulp/frame). `tools/ee_fpu_mask.txt`: whole files w/o COP2; mixed files UNMASKED except listed lines / `stem:~A-B`. COP2 = raw word `w>>26==0x12` (`local/fpuops.py`); `a.x += b.x` may be VU0 `vadd`, census "mixed" can be wrong: confirm per pc via `ps2tr.binary.original_insns` (#46/#81/#130). Rerun `ee_fpu_mask_gen.py` after new decomp files. Mask edit rebuilds ~1500 objs (~3 min/dir).
- Native `watch` of a word that a 128-bit store/memset writes shows nothing if armed too late; arm it right after an earlier `dump` (e.g. track_preview) and run native-only via run.native (30 s) -> writer + host chain; then fnoracle that writer at the write frame (mixed-file unmasked add/sub is the usual 1-ulp cause, #127/#130/#140/#141). Map a watched address to its C store by objdump of the legacy .obj (`movss %xmm,OFF(%reg)`), not by guessing the expression; a rounding sim must compare the FULL 32-bit result (#146 matched one byte and blamed the wrong op, #147).
- Mixed (VU0) files are unmasked by default: a 1-ulp float accumulator diff -> simulate the writer with the mask model from a common dump before editing ee_fpu_mask.txt (fx_ribbon_push_point #140). Native-only watch of a NEW scratch scn: call `run.native()` directly (run.py refuses w/o PS2 ref). `calls` scns run build-32-trace: rebuild `--target rr_game` there (its test exes fail to link, cyg_profile).
- Native mods are EE code (ee_fpu_cc + `debug_mod` mask; launcher matches ABSOLUTE `/src/mods/<x>/`, `/legacy_src/`).
- Host libm ulps NOT benign: newlib float `src/sdk/libm` (`_EE_LIBM`, logf #80); still host: asinf/acosf/fmodf/expf/sqrtf.

## GS / VIF1 / VU1
- DMA END qwc>0 carries data; VIF1 DIRECT not 16-B aligned. VU1: E-bit ends after delay slot; SQ base=IT, LQ/ISW/ILW base=IS; DMEM[69],[94] clipper GIFTAG, [122]=128.0f; Q delay + 4-cycle MAC latency matter.
- VU1 AOT `gen_vu1_rec.py` (uncommitted output); `RR_VU1_INTERP=1`; `RR_VU1_VERIFY=1` must be 0 mismatches. No `getenv()` in hot paths.
- Alpha test per-tri 0x80=1.0; race = GEQUAL 0x80 + AFAIL FB_ONLY. Vertex colour doubled only TME=1; IIP=0/sprites flat. ALPHA 0x48 add, 0x89 fade (ping-pong RTs), 0x46 shadow, FIX via c=2, 0x62 Subtract + CLAMP_1.
- Raylib: ctx via `eff_prim.CTXT`; tex key `(dbp,psm)`, PSMT8 often 16-bit CLUT + TEXA; `rlBegin` before `rlSetTexture`; flush before screenshot. Skip RGB-masked passes + FB self-blits (TBP0=0x0700).
- Scale: field Y 2x; y_scale needs XYOFFSET centre; X `640/(fbw*64)` if 0<FBW<10; SCISSOR +1.
- Present = `gs_swap_buffers()`; pump `rr_cd_poll()` there + drain spins. `mpeg_play_movie((flags&0xff)|1)` before `mpeg_render_begin()`.

## IPU / FMV
- `ipum` CTRL/DTD at src[0x10]; real `ipu_image_free.c`. `.FLM` = MGAV/LLIF/2GPM -> libmpeg2 (`mpeg_host.c`); FMV audio outside `g_audio_paused`.
- `ipu_decode_image.c` bit-exact (integer IDCT, PERMUTED scan, SETIQ 0x1DBEE0, QSC raw, 6-bit CSC, no mismatch control). IPU/DMA never trips PCSX2 memchecks: probe RAM at ELF entry; iterate offline in local/memdiff/ipu/.

## Audio (`audio_iop_host.c`)
- Kinds 3/4/7 release chunks; reply status = echo of last cmd buffer state block (#64, exceptions in code; byte 7 0x4B in fades unmodeled); XFER_IN_FLIGHT 1 until next poll; 0x1C emitters key-on next variant, never loop; pause ops set `g_world_paused`; `0x03`/`0x1A` gains GUESSES (x0.45/x0.20), IRX 0x9acc distance model.
- Engine `buf+0xA40+r*0x40`, listener `+0xC40`; cmd bufs 0x002400C0+i*0xCC0 (poll both). IOP state follows GAME time (`RR_DETERMINISTIC`); replies in EE consumer order; completion side effects after last drain.

## Memcard / Pad
- Buffers 64-B aligned. PCSX2 model (#62/#63/#65, in `mc_host.c`): fds 0-based; GetDir card order + real dates from `mcd_extract.py` `.mcdir`/`.mcinfo` (re-extract parity card after pulling; `cardP0/.mcinfo` must exist); GetInfo latency in presented frames (`rr_clock_det_frame`). Phase shifts: watch `D_0022B1CC`, `RR_MC_TRACE=1`.
- Deterministic runs never read live host input.
- Pad timeline in `libpad_host.c` (#60; first Read frame 25). `D_001EF600[port]+2` active-high byte-swapped (Cross 0x0040, Start 0x0800, Left 0x8000); headless boot needs `cross` at memcard.

## Mods, Sandbox, Parity
- JAL hooks -> `-Wl,--wrap` + `rr_mod_flags`/`__real_`; data fn addrs need `rr_fn`. `run_ab.py`: AI diverges in seconds; strip PS2 reload silence; PS2 refs cached by scn text -> `--refresh-ps2` after stub changes.
- ai_driver swaps car+0x158 (player_info -> AI struct): player_info readers (car_powerup_reset_all via respawn) need the human pointer back (#58).
- 14-car award: `cfg[8]=0x3FFF` overflows `ctx+0xAC4` -> fault in `ui_exit_to_main_menu_and_reenter`. Still CPU car: unlink `gp+0x1178`, car+0xEC=1, control byte car+0xEC+0x34.
- Parity: frame = one `gs_swap_buffers`; Win10 <20348 `rr_loopback --system`; all-zero WAV / `frame 25` exit = broken env; ssim ±0.03 -> `--native-only`; `gp+0xAF4 5` -> Race Selection; PRNG pokes before final track-preview cross.

## Memdiff (`tools/memdiff/`)
- Read `memdiff.md` "Behaviour" first (step shift, trajcmp gap, first moved heap block; diffs inside moved blocks are consequences). `--compare-only` re-diffs in seconds; native dumps tied to their exe -> `--native-only` after rebuild.
- Native = PS2 minus 0x30000000/0x20000000. `D_xxx` = nearest symbol below. Dumps 0x100000-0x1F00000 (offset = addr-0x100000; 0x1F22xxx camera stack needs explicit `dump`).
- Timing classes (poke, not bug): CDVD load (`#! field-phase 1`); Count busy-wait dt 20/21 (`D_001F22C0`, gp+0xBCC); clock-seeded state after `math_rand_sys_init`; `#! music-lag N`; car-physics clock `gp-0x700` poke 0 (#102); car_select PRNG follows CD load (#68).
- Seeds: `#! rand-seeds`; race seed at replay header 0x24B394 of a PS2 race dump (not a `calls` run, #74); header change -> re-stamp `ps2/ok.json` (#101). Scratch scns get fresh Count seeds: copy menu_extras' (#92/#98).
- FMV: `D_001EF388`/`D_001EF640` = mpeg_player_run_loop spins; `calls 0x123090` + watchcmp run-lengths find hidden loops (#66).
- Recorder: dumps lag 2-3 frames, arm at frame 3; PS2 memcheck misses DMA; PS2 `watch` drops stores, logs stale/SQC2-garbage values, `sq` = one word (#95/#127/#129) -> trust native watch.csv (max 4/run) + writers, PS2 values from dumps. rc=1 only from recorder_stop -> write ps2/ok.json by hand. Load-frame 'writer sequence differs' = noise (#98).
- PS2 dumps of a WATCHED qword can stay stale (r08_p #143: j1 dump kept the f3798 value while PS2 watch.csv logged the f3799/3800 writes = native): never read a diff on a watched address in a PS2 dump taken while the watch is armed.
- capstone misdecodes lq/sq/lqc2/sqc2 -> `ps2tr.binary.disasm`. CRT printf vs Python %-format round floats differently: compare raw words (#114).
- Drift chase (#122): scratch scn of full dumps (`wait N; dump bF`, ~3 min) -> last bit-exact dump -> fnoracle per-car fn right after.
- fnoracle `inputs` is only valid if its native run = the memdiff run: check one known word (lcr vs `runs/<scn>/native/dumps`) first. #139: fnoracle ignored `#! rand-seeds` (now applied) -> different race. A `calls` scn whose text is unchanged reuses the cached PS2 ref and DROPS calldumps: change the text (comment line) + `RR_PS2_CALL_DUMP=N` to recapture.

## fnoracle
- ALWAYS `--tol 0`. Compares RAM words + call trees, NOT float returns (#90); no-arg / heap-ptr fns compare few words (#119). Runs on NATIVE inputs: 'agree' doesn't clear a dump diff -> watch earliest differing word for frame/writer first (#134); big fn agrees -> check helpers.
- Host-stack ptr args fail ("unmapped 0x0245xxxx", #131); LCR3 = 4 int args (5-8 args -> check caller, #132). Never load retail ELF above `text_end()`.
- `--max` (default 4) caps TOTAL calls per fn: per-car -> `--max 8 --frames F:F`. No F+1 dumps if scn ends at F (#118/#131).
- `fnoracle.py inputs NATIVE.lcr PS2_CALLDUMP.bin` (`calls ADDR` + `RR_PS2_CALL_DUMP=N`), patch-bisect PS2 words. Surviving 1-ulp: diff (b-a)/t rate fields (#91).
- DIFFER gone under `PS2TR_MASK_ADD=0` -> bisect `PS2TR_MASK_ONLY=lo-hi` on saved .lcr (#84/#132); not gone -> complement `0-A,B-2000000` finds native's unmasked sites (#133). C++ fast path UNMASKED -> `PS2TR_PY_ONLY=1`; `PS2TR_MASK_HITS`.
- Unpatched retail ELF: in `#! mod ai_driver` scns, callers of the 0x17B0D8 throttle_steer jal (race_update_cars) show extra AI calls + human-car DIFFERs by construction; judge CPU-car words only (#135).

## Stale stack / heap
- COPIED: seed PS2 values / 0x5EED000n env-gated in `build-32/legacy_src` + `--native-only`; only seeded words move => accept (proof: watchcmp copier has no `sw/sq/swc1 ..(sp)` there, #50/#95).
- CONSUMED: differs only build-32 vs -trace = host stale stack (#56); constant across PS2 dumps -> `fix_missing_stores` (`padNN[]` hides stores); changing = garbage, settle (#96); behaviour-changing reads -> `stale_rules.txt`.
- Heap (#54): words before header / node data ptr = slack; heap_alloc 0x120E60 / heap_free 0x121230 / res_ready_enqueue 0x123BE0 find the differing free. Sysheap `FFFFFFFF` pairs = SDK thread stack (`sdk_words.txt`, #55); constant IOP words = IRX constant.
- Packets: compare settled RS qwords (0x1F08F0..); REF tags differing only in address -> compare targets. render_build_draw_constants stale rows accepted (#97).
- memdiff region dumps (`dump NAME 0x00900000 0x00700000`, ~4x cheaper on PCSX2): the report has no heap headers for them, so heap words land in the `free` class and the game/ulp counts read 0 -> grep the `| dumpname | free |` rows (minus `(stale)`). Good for frame-bisecting a heap divergence (#137).
- Do not judge 'exact at frame F' from memdiff.md rows: diff the raw dump .bin files (ps2/ vs native/ dumps, base from the .json, here 0x900000; full dumps base 0x100000) and filter 1-16-ulp float words; #137 missed 56 body ulp words at f3800 that way. Native-only A/B experiments: copy runs/<scn>/ps2 to a new scn's run dir and rewrite ps2/ok.json with the new scn sha1[:12] so `--native-only` accepts it (pokes/watches on the native side only); a native race run takes ~20 s.
- fnoracle `--max N` covers more than the default 4 calls (e.g. all 8 car bodies); one frame per run (~30 s, PS2 calldumps from the cached rrec). race_update_cars oracle: human car words always differ (mod ai_driver), judge CPU cars only.
- memdiff #145: before calling a heap region "exact" from region dumps, diff the raw .bin words (free class hides them, see line above); `fnoracle inputs` vs a PS2 call dump (scratch scn: `calls ADDR 1 0` + RR_PS2_CALL_DUMP=3, ~4 min for a 3800-frame race) is the fast way to prove an input diff; rrec.py dump of a frame-snapshot is NOT a call-entry substitute (counters 1-2 frames off).
- memdiff fnoracle inputs: pair by FRAME, not by call index k: the PS2 calldump index counts from the `calls` line (r08_ab k0 = f3801), the native lcr index counts from --frames start (00152D90_03801_01); check ps2/calls.csv frames first, a 1-frame mismatch makes every counter differ by one step (#148).
- memdiff #149: PS2 call dumps vs native lcr: PS2 calls.csv frame F+1 pairs with native `<fn>_<F>_<idx>.lcr`; native idx counts calls over the whole run (8 bodies: f3800 = _00.._07, f3801 = _08.._15) while PS2 `<fn>_<k>.bin` k counts from the `calls` line -> check the frame counter words (D_00245C98, 0x24A11C) match before reading diffs.
- fnoracle inputs bisects WITHIN a frame: with `calls FN 1` + RR_PS2_CALL_DUMP=16 one capture gives the entry RAM of all 8 car ticks of two frames; the first k whose entry shows the word = the tick that wrote it (#150, grep the address in each `inputs` output, the top-N list hides it).
- VU0 vmul/vmulbc truncate (round toward zero) on PCSX2: a C `a*b` translation of a VU0 multiply is RN and 1 ulp high in ~half the lanes. Test: exact double product, chop vs RN against PS2 dumps (local/memdiff/scratch/chop.py pattern); fix with a chop helper (race_update_cars vu0_mul_rz, #150b). ps2tr also RN here, so fnoracle "agree" does not clear VU0 code. Decomp edits: `cmake -S . -B build-32` AND build-32-trace reconfigure, else the exe is not relinked.
- Editing ps2-decomp/src needs a RE-CONFIGURE (`cmake build-32-trace` / `cmake build-32`): tools/legacy_prep.py copies sources into build-*/legacy_src at configure time; ninja alone says 'no work to do' (#151). Quick per-tick word trace: read addr from oracle lcr before/after pages (fnoracle.read_lcr) vs PS2 calldumps .bin (offset addr-BASE).
- Watch writer histogram (memdiff #152): `awk -F, 'NR>1{split($6,c," ");print $1,$5"<"c[1]}' watch.csv | sort | uniq -c` on both sides shows BRANCH divergences (a call site present on one side only). PS2 watch drops stores, so only 'PS2 has more writes than native' is proof.
- memdiff calldumps: RR_PS2_CALL_DUMP=N dumps the first N calls after the `calls` directive; per-car functions run 8x/frame in races (8 cars), so N=8 covers ONE frame only (#153).
- memdiff #154: ps2tr models PCSX2 chop for VU0 (vu0.py) AND EE add/mul (r5900.py add_rz); a native "agree" from fnoracle therefore already includes chop semantics. `fnoracle run` OVERWRITES local/memdiff/oracle/<scn>/ (earlier lcrs are lost); PS2 calldumps from a different scratch run (other ok.json/timeline) can be 40 vsyncs off -> check D_001F22B8 frame counter matches before reading `fnoracle inputs`.
- memdiff #155: before reading a PS2 calldump/region diff of a moving object, check the object actually MOVES across PS2 dumps (h6 -> j1 -> k1, k0..7 -> k8..15); a PS2 value frozen while native moves (r08_af/ag car-7 0x953760, 0xE99C28) means the two PS2 captures of one scenario diverged (r08_ad moved), not a native bug. run.py --native-only on a scratch scn without PS2 ref: write runs/<scn>/ps2/ok.json {"scn": sha1(scn)[:12]} (native watch.csv only, report meaningless).
