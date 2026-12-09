# Parity pipeline: native port vs original (PCSX2)

Runs the same scripted input (a *scenario*) on the native port and on the original game in PCSX2, then compares
screenshots frame by frame, screen/state transition timing, and audio. It is driven unattended by
`python tools/agent_loop/run.py --profile parity` (queue: `memory/PARITY.md`, prompt:
`tools/agent_loop/prompts/parity.md`).

```
python tools/parity/run.py --list                      # scenarios, cached refs, last result
python tools/parity/run.py boot_menu                   # PS2 ref (cached) + native + compare -> report
python tools/parity/run.py --all
python tools/parity/run.py title_attract --only video --native-only   # iterate on a fix without PCSX2
python tools/parity/run.py boot_menu --compare-only    # re-run only the comparison
python tools/parity/run.py boot_menu --refresh-ref     # re-record the PS2 reference
```
Exit codes: 0 every check passed, 1 mismatch, 2 a run failed. Outputs (git-ignored):
`local/parity/ref/<scn>/{video,audio}/` (PS2, cached; `ok.json` holds the scenario hash, so editing the .scn
re-records it), `local/parity/runs/<scn>/` (native `video/`, `audio/`, `cmp_video/`, `cmp_audio/`,
`report.json`, `report.html`).

## Pieces
| file | role |
|---|---|
| `scenario.py` / `tests/rr_scenario.cpp` | scenario DSL, Python (PS2 side) and C++ (native side) interpreters. Keep them in sync |
| `ps2_run.py` | PS2 side. Video pass: breakpoint on gs_swap_buffers (0x00122760) stops the EE once per frame; pad via the mailbox; shots `NAME@0..2.png` (display lag). Audio pass: EE free-runs, `rr_loopback.exe` records the PCSX2 process audio |
| `native_run.py` | native side: `build-32/rr_game.exe` with `RR_SCENARIO`/`RR_PARITY_OUT`; video headless + unpaced; audio paced with `RR_AUDIO_DUMP` (float32 stereo 48 kHz as played by the device) |
| `compare_video.py` | crops the PCSX2 window capture to the 4:3 display, best SSIM over lag candidates and ±8 px shift; `native | PS2 | diff` PNGs |
| `compare_audio.py` | segments between `mark`s; envelope cross-correlation alignment; flags PITCH (cents), DROPOUT, LEVEL, SHAPE, SILENT; spectrograms |
| `run.py` | orchestrator + timing check (first frame of each screen/state pair, `timing_tol`) + report |
| `mcd_extract.py` | PCSX2 memory card -> `RR_MC_DIR` layout, so both sides boot with the same save |
| `contact.py` | contact sheet of every shot pair |
| `rr_loopback.cpp` | WASAPI process-loopback recorder (built as `build-32/rr_loopback.exe`) |

## Scenario DSL
One tick per presented frame (gs_swap_buffers). Header directives `#! passes video audio`,
`#! memcard local/parity/memcard`, `#! threshold 0.80`, `#! timing_tol 8`, `#! timeout 300`. Commands:
`define NAME ADDR`, `wait N`, `until TYPE ADDR OP VALUE [timeout N]`, `press BUTTONS [N]`, `hold`/`release`,
`shot NAME`, `burst NAME COUNT [STEP]`, `mark NAME` (audio segment boundary), `poke u8|u16|u32 ADDR VALUE` (memory write, both sides), `end`. Addresses: `0x1234`,
`gp+0x120C`, `[gp+0x120C]+0x10`. Useful state: screen id s16 `[gp+0x120C]`, frontend state u8 `gp+0xAF4`.

## Rules
- Only one PCSX2-driving process at a time (run.py, ps2_run.py, MCP probes).
- PCSX2: breakpoints only while paused; never pause the EE from outside while it runs.
- A mismatch is fixed in the port. The comparison is changed only for a proven tool bug (record the proof in
  `memory/PARITY.md` "Settled").
- PCSX2 shots are window captures: keep the PCSX2 window unobstructed and at a stable size during a video pass.
- Setup (once): `mcd_extract.py <Mcd001.ps2> local/parity/memcard --only BASLUS-20174RUMRAC`.
