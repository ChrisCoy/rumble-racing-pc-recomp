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
