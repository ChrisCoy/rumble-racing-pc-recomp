# memdiff: memory and call comparison, native port vs original (PCSX2)

`tools/parity` compares pictures, sound and timing. memdiff compares **state**: the EE RAM word by word, who writes a
word, and what a function does with the same input. It is the port counterpart of the decomp's difftest/oracle tools.
It works because both sides keep the game's memory at the same addresses:

* identity arena: the native build maps the PS2 RAM at 0x00100000..0x02000000 (`include/rr/compat/rr_compat.h`);
* same heap: the 32-bit build links the game's own newlib malloc (`sdk/libc` in `src/game/legacy_sources32.txt`) on
  a native `sbrk`/`EndOfHeap` with the PS2 limits (`src/game/overrides/ps2_heap_host.c`: retail 0x01FF0000, Debug
  Sandbox mod 0x01F2B010, `RR_HEAP_END` overrides). Every `heap_sys_alloc` block, the game heap arena and everything
  carved from it land at the PS2 addresses;
* the same frame tick: both sides run scenario steps at `gs_swap_buffers` (`tools/parity` DSL);
* a deterministic native clock: `run.py` / `fnoracle.py` set `RR_DETERMINISTIC=1` (`src/game/overrides/host_clock.c`:
  COP0 Count advances a fixed step per read and jumps to the next vsync at every frame, no host timer), so two
  native runs of a scenario give identical RAM (measured: 0 noise words over 9 sandbox dumps; before: 22-35k).
  PRNG seeds come from Count, so scenarios still poke the PRNG state after race start (see `sandbox_drive.scn`).

## Step 1: RAM diff per frame (`run.py`, `memdiff.py`)

Scenario directive `dump NAME [ADDR LEN]` (default all RAM above the kernel) writes `dumps/NAME.bin` on both sides
(`tools/parity/scenario.py`, `tests/rr_scenario.cpp`, `tools/parity/ps2_run.py`; ~18 s per dump on PCSX2).

```
python tools/memdiff/run.py tools/memdiff/scenarios/sandbox_drive.scn --noise 1 --noise-ps2 1   # first time
python tools/memdiff/run.py tools/memdiff/scenarios/sandbox_drive.scn --native-only             # after a fix
python tools/memdiff/memdiff.py diff PS2.bin NATIVE.bin                                         # one pair
```
`#! mod sandbox` boots the Debug Sandbox Arena on both sides (PS2 `ps2-decomp/work/SLUS_201.74.modded`, native
`RR_MOD=sandbox`). Output `local/memdiff/runs/<scn>/memdiff.md` (+ `.json`): per dump the compared / mismatching
words, then every object in **first-divergence order**. Exit 0 = no game-side exact mismatch.

What is factored out, so that what remains is a bug candidate:

| source of difference | handling |
|---|---|
| code 0x00100000..0x001D7C00 (native holds x86 jump trampolines) | not compared (`--code` to compare) |
| PS2 thread stack, RAM above the break (sandbox overlay) | not compared |
| native function pointers (host x86 addresses) | mapped to the PS2 address of the same-named function (llvm-nm) |
| run-to-run noise of either side | `--noise N` / `--noise-ps2 N` extra runs: words that differ between two runs of the same side are masked (`noise/<dump>.npy`) |
| EE vs x86 float rounding | float words within `--ulp` (16) units in the last place are counted as `ulp`, not `exact` |
| SDK / hardware-layer state the port replaces (sif/pad/mc/cdvd/GS env, stubbed code) | classified **hal** (symbol not referenced by any decomp file the port compiles); listed separately |
| raw COP0 Count timestamps / hardware timing (timer manager + slots, perf tracker, GS DMA times, replay seed) | classified **clock** from `clock_words.txt` (`ADDR WORDS` or `[PTR]+0xOFF`); values derived from them (sim dt, load factor, PRNG) stay game |
| CDVD stream / IOP reply / music-start phase words (when PCSX2's CD / IOP answered) | classified **timing** from `timing_words.txt` (same format; every entry needs its Settled proof) |
| settled stale-stack families (retail copies never-written stack bytes: old return addresses, stack pointers, floats; native 0) | classified **stale** from `stale_rules.txt` (below) |

**Stale rules (`stale_rules.txt`).** A settled stale-stack family is written down once as an object-TYPE rule, so it
stops showing up on every scenario / track: `vt HEX OFFS` (object whose word +0, the vtable, is HEX), `size HEX OFFS`
(heap block of exactly HEX bytes), or a static `ADDR WORDS` / `[PTR]+OFF` line. A mismatch is classed **stale** only
when a rule matches AND the native word is 0 (the native $sp stand-in frame `rr_frame_` holds 0 there); a nonzero
different native word stays game. `memdiff.py run RUN --no-stale` turns the rules off. Each rule needs its proof in
MEMDIFF.md "Settled". An automatic native A/B (fill the stand-in frame with a pattern, diff two native runs) was
tried on 2026-12-18 and dropped: retail CONSUMES stale frame words (phys_collider_base_init
`buf = *(void **)desc` from car_create's frame: nonzero = no heap_alloc), so any fill changes behaviour (faults at
0xA5A5A5A5, then a NULL+0x150 write in car_update_fx with a stack-address fill).

**Behaviour (`trajcmp.py`, top of memdiff.md).** Before the word lists the report says whether the native game DID
the same thing: (1) timeline: the first scenario step reached at a different frame (an `until` / load that waited
longer), (2) player-car trajectory: PS2 `car.log` vs native `[car]` lines (run.py sets `RR_CAR_TRACE=1`), first PS2
frame where |pos| differs by > 0.01 / 0.1 / 1 / 10, (3) heap layout: first dump where a game-heap block or
newlib chunk lands at another address / size (every later word of a moved block is a consequence).
`python tools/memdiff/trajcmp.py RUN [--around F]` prints the same, plus both car traces around PS2 frame F.

Names: static symbols from `legacy_absyms.s`, `data_map.csv` and `extern T name; /* D_XXXXXXXX */` comments; heap
words as `*OWNER+0xOFF` (game-heap block or newlib chunk, OWNER = the static variable that points at it) or
`blk@ADDR+0xOFF`.

## Step 2: who wrote it (`watch`, `watchcmp.py`)

Directive `watch NAME ADDR [LEN]` (ADDR may be `[ptr]+off`, resolved at that frame) logs every write to the word:
PS2 = PCSX2 write memcheck (pc of the store, decoded to the exact watch; caller chain from PCSX2's stack walk),
native = x86 debug registers DR0-DR3 (`tests/rr_watch.cpp`; EIP + EBP chain; max 4 watches). `unwatch` / `end` drop
them. Both write `watch.csv`; then

```
python tools/memdiff/watchcmp.py local/memdiff/runs/<scn>
```
names every writer (PS2 `function_map.csv`, native llvm-nm of `rr_game.exe`) and prints the first frame whose writer
sequence or final value differs, with both call chains. Sandbox overlay code (PS2 0x01F40000+, no symbols) is named
`mod` and matches any native caller (the native mod is C with other function names). Typical loop: memdiff names `D_xxx+0x40` first diverging at
dump d090 -> add `watch x D_xxx+0x40` a few frames before d090 -> watchcmp names the writer.

Directive `calls ADDR [NI [NF]]` logs every call of the function at PS2 address ADDR: frame, caller, NI integer
arguments (a0..) and NF float arguments (f12..) to `calls.csv` (PS2: entry breakpoint, `ra`; native: the
`-finstrument-functions` hook, so `run.py` switches to `build-32-trace/rr_game.exe` when a scenario uses `calls`).
`uncalls` stops. `watchcmp.py` compares the call sequences per function (caller function name + arguments + frame).
Example `scenarios/sandbox_heap.scn`: all 484 `heap_alloc` calls of the sandbox load are identical on both sides.

Frame numbers: the two sides reach the same scenario step at different absolute frames (`until` waits);
`watchcmp.py` maps native frames to PS2 frames with the offset of the last common `dump` (dumps/*.json).

## Step 3: function oracle and call trees (`fnoracle.py`, instrumented build)

```
cmake -S . -B build-32-trace -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-i686-llvm-mingw.cmake -DRR_LEGACY_TRACE=ON
cmake --build build-32-trace --target rr_game
python tools/memdiff/fnoracle.py run tools/memdiff/scenarios/sandbox_drive.scn --fn phys_body_integrate --frames 300:320
python tools/memdiff/fnoracle.py calltrace tools/memdiff/scenarios/sandbox_drive.scn --frames 300:301
```
`-finstrument-functions` hooks (`tests/rr_trace.cpp`) capture each outermost call of the function(s): RAM before and
after (sparse LCR3 dump), the arguments (read from the frame, floats first) and the native callee tree. `check` runs
the retail code on the same RAM in ps2tr's R5900/VU0 interpreter and reports differing RAM words and the first call
where the retail and native callee sequences part. `calltrace` writes the native call tree of every frame in a range.
When `check` agrees but the PS2 result still differs, the inputs differ: record PS2 RAM at the entry of the same
call (`calls ADDR` in the scenario + `RR_PS2_CALL_DUMP=N` -> `runs/<scn>/ps2/calldumps/<ADDR>_<k>.bin`, first N calls)
and diff it against the native capture:
```
RR_PS2_CALL_DUMP=2 python tools/memdiff/run.py SCN_WITH_CALLS
python tools/memdiff/fnoracle.py inputs local/memdiff/oracle/<scn>/<fn>_<frame>_<k>.lcr runs/<scn>/ps2/calldumps/<fn>_<k>.bin
```
(lists the differing words of the pages the call touched, memdiff classification). To find which of them matters,
patch PS2 words into the capture and re-run `interp_run` (memdiff #5 found the PRNG table this way).
Limits: native return values are not captured (their RAM effects are), no hardware/IOP/VU1 code in the interpreter,
4-byte arguments only.

## Non-stop recording on PCSX2 (`rrec.py`)

The PS2 side above stops the EE for every frame, memcheck and call (`ps2_run.py`), and a 31 MiB `dump` takes
~16 s over the DebugServer. The patched PCSX2 in `D:/programas/pcsx2-src` (branch `mcp-recorder`, upstream
e3badc754 = savestate 0x9A59, same as the old `D:/programas/PCSX2-MCP` exe; build `build-mcp.bat`, run
`bin/pcsx2-qt.exe`) adds a recorder that captures **without pausing**:

* frame trace point (e.g. `gs_swap_buffers` 0x00122760): copies the chosen regions (`ee`, `ee:BASE:SIZE`, `spr`,
  `hw`, `vu0`, `vu1`, `iop`, `vu0micro`, `vu1micro`) + GPR/HI/LO/FPR/VU0/COP0 on the EE thread; a writer thread
  stores the changed 4 KiB pages (zstd) to a `.rrec` file;
* call trace points: frame, ra, sp, a0..a7, f12..f19 per call;
* store watches: inline range checks before each EE store (no block splitting); pc, address, old/new bytes, the
  watched range and the caller chain (stack walk), then the game continues.

Trace points and watches are private to the recorder (installed on the CPU thread, not `CBreakPoints`), so they never
conflict with user breakpoints or the doorbell. DebugServer commands:

```
{"cmd":"recorder_start","path":"D:/.../x.rrec","frame_pc":"0x122760","regions":"ee,spr","every":1,
 "calls":"0x10EBF0","watches":"0x1EF384:4"}            # optional: first_frame max_snapshots keyframe_every slots
{"cmd":"recorder_status"}   {"cmd":"recorder_stop"}
```
```
python tools/memdiff/rrec.py info  local/rrec/x.rrec
python tools/memdiff/rrec.py dump  local/rrec/x.rrec --frame 1200 --out local/x/dumps/f1200.bin   # memdiff .bin+.json
python tools/memdiff/rrec.py dumps local/rrec/x.rrec OUTDIR --every 60
python tools/memdiff/rrec.py calls local/rrec/x.rrec --out calls.csv --sig 0x0010EBF0:3:0       # ps2_run columns
python tools/memdiff/rrec.py watch local/rrec/x.rrec --out watch.csv --name swaps=0x001EF384      # watchcmp input
python tools/memdiff/rrec_selftest.py      # boot, record, stop at 2 checkpoints, compare live RAM/GPRs vs .rrec
```
Measured (2026-12-11): self-test 0 differing words / GPRs at two checkpoints 900 frames apart; in a race (user
savestate) 58.6 swaps/s with and without recording all EE RAM + scratchpad every frame, copy 4.2 ms/frame, ~164 KB
per frame on disk (use `every`, smaller `ee:BASE:SIZE` regions or `max_snapshots` for long runs). The file is
readable while recording (flushed per snapshot). `vu1`/`vu1micro` snapshots first wait for the MTVU thread to drain
(a short sync, not a pause). Limits: a watched store in the delay slot of a branch-likely is logged even when the
branch is not taken; event `cycle` is the block start. Frame numbers match `ps2_run.py` (snapshot at hit k = frame
k, events after hit k = frame k+1). More commands while recording: `recorder_snapshot {frame}` (snapshot now, e.g.
at a breakpoint stop), `recorder_add {calls, watches}`, `recorder_remove {calls: bool, watches: bool}`.

**`ps2_run.py` uses it automatically** (`ps2-decomp/config.toml` [pcsx2] exe = the patched build): the recorder is
armed at the boot stop together with the frame breakpoint; `watch` / `calls` become recorder targets (no EE stops),
`dump` is a recorder snapshot at the frame stop (~5 ms instead of ~16 s), all exported from `OUT/ps2.rrec` at the
end to the usual `dumps/`, `watch.csv`, `calls.csv`. Fallback to the stop-based path: older exe,
`RR_PS2_NO_RECORDER=1`, or `RR_PS2_CALL_DUMP>0` (calls only). `RR_PS2_RECORDER_VERIFY=1` also reads each dump live
at the same stop into `dumps_live/` and prints the differing words. sandbox_heap.scn: 22.6 s instead of 58 s;
calls.csv / watch.csv byte-identical to the stop-based reference; dumps 0 words vs the live read; two recorder runs
0 words apart, while two stop-based runs differ by 25-26 words and diverge ~300 words from the recorder runs after
`watch` starts (PCSX2 memchecks split every load/store into its own block, which shifts emulated timing).

**Sparse frame stops.** `ps2_run.py` no longer stops every frame: after each tick `next_wake()` computes the next
frame where the scenario can act (end of `wait`/`press`, `burst`/`shot` frames, the next step) and arms
`recorder_break {frame, conds}`; an `until` becomes a condition the recorder evaluates inside PCSX2 at every
gs_swap_buffers (same read rules as `scenario.read_value`), so the EE pauses itself exactly on that frame.
`trace.csv` / `car.log` stay per frame: the recorder logs `probes` (`BASE[>OFF...]/LEN`, `>OFF` = follow a u32
pointer then add OFF) every frame, and the line / pad mask between stops is constant. race_finish.scn: 55 stops
instead of 1797, timeline / trace / car.log / shots identical; sandbox_heap.scn: 8 stops instead of 334, all
outputs (incl. dumps, calls, watch) byte-identical. Most remaining wall time is the game's own loading at real-time
speed. `RR_PS2_EVERY_FRAME=1` = the old per-frame stops. MCP: `pcsx2_recorder_break`, `probes` on start.

**MCP** (`D:/programas/PCSX2-MCP/pcsx2-mcp-server/dist/index.js`, backup `index.js.bak-pre-recorder`):
`pcsx2_recorder_start/status/stop/snapshot/add/remove` drive it; `pcsx2_recorder_info`, `pcsx2_recorder_read_memory
{path, frame, address}` and `pcsx2_recorder_events {kind: calls|writes, match}` read a .rrec without touching the
emulator (Node 24 zlib zstd).

## Coverage scenarios (menus + every track)

`python tools/memdiff/gen_scenarios.py` writes them into `scenarios/` (edit the generator, not the `.scn`):

| scenario | covers |
|---|---|
| `menu_race_select` | 1 Player -> Race Selection, Single Race car select (browse, colour) / track preview (browse) / track records, Championship, Stunt Challenge, Showdown, Single Race Options (laps 3 -> 4 -> 3) |
| `menu_options` | main-menu Difficulty / Power-Ups toggles, Game Options: Audio Options (music slider), Set Name, Load and Save (memory card screen, Password grid: unlock-all code), Clear Records (No), Rear-View, Controller Config |
| `menu_extras` | 2 Players, Hall of Champs, Showcase list, then idle on the main menu until the attract demo (CPU-only race, ~60 s) and START back |
| `race_ai_NN_<track>` | 15 tracks: unlock-all password, 1 Player -> Single Race -> default car -> track N (RIGHT x N), `#! mod ai_driver` = the game's CPU driver drives the human car on both sides, whole 3-lap race + results screen |

All boot cold with the parity memory card (`#! memcard local/parity/memcard`, Continue) and poke the clock-seeded PRNG
to the same state on both sides at the main menu (and at the track preview / race start, like `race_1p.scn`), so the
menu carousel, the attract demo track and the race rosters match. One `dump` per screen after it settled; races dump
at race start, +1/5/10/20/30 s, then every 30 s (frames from the native probe, `RACE_FRAMES`), at the end of the race,
on the results screen and 10 s later. Navigation is checked on the native side with screenshots:
`gen_scenarios.py --shots DIR` (menus with a `shot` + screen id `log` per dump) and `--probe DIR` (races without dumps,
marks `race_start` / `race_over` -> `RACE_FRAMES`). Track list (track preview RIGHT presses): 0 True Grits, 1 Flip Out,
2 Car Go, 3 So Refined, 4 Passing Through, 5 Sun Burn, 6 Falls Down, 7 The Gauntlet, 8 Touch and Go, 9 Surf and Turf,
10 Coal Cuts, 11 Wild Kingdom, 12 Over Easy, 13 Outer Limits, 14 Circus Minimus (entry 15 wraps).
Headers `#! max-frames N` / `#! timeout S` give the long race scenarios their own PS2 frame budget / native time limit.
A race takes ~5-6 min of PCSX2 time (real-time speed) and ~20 dumps x 31 MiB per side.

## Gotchas

* Only one PCSX2-driving tool at a time (memdiff, parity, sandbox A/B, MCP probes).
* Automation: `python tools/agent_loop/run.py --profile memdiff` (prompt `tools/agent_loop/prompts/memdiff.md`,
  queue `memory/MEMDIFF.md`, stop file `local/agent_loop/MEMDIFF_STOP`).
* PCSX2 write memchecks stop before the store executes: `ps2_run.py` logs the value from the store's source
  register (sb/sh/sw/sd/sq/swc1; memory for swl/swr/sdl/sdr/sqc2).
* PCSX2 write memchecks also stop on stores that do not touch the watched word (seen: `scePadRead`); `ps2_run.py`
  decodes the store at the stop pc and drops those hits.
* Re-recording happens when the .scn text changes (hash in `ps2/ok.json`); `--refresh-ps2` forces it.
* `src/game/legacy_sources32.txt` lists the `sdk/libc` malloc files by hand: `tools/probe_legacy.py` only probes the
  directories it is given, so keep them when regenerating the list.
* A dump is taken at the scenario tick (entry of `gs_swap_buffers`), the same point on both sides; writes logged by
  `watch` after tick N are labelled frame N+1 on both sides.
