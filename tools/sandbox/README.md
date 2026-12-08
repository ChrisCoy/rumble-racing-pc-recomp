# Sandbox A/B suite: original (PCSX2) vs native port — telemetry, screenshots, audio

Port of the decomp's Debug Sandbox mod and its 54-test A/B suite (`ps2-decomp/mods/debug_sandbox/`,
`ps2-decomp/tests/sandbox/`), plus the `--ai-driver` mod (`ps2-decomp/tools/campaign.py`). In the decomp both
sides run in PCSX2 (original ELF vs full-C ELF) and audio is not recorded (both play the real IOP audio). Here:

| side | what runs | memory / pad / shots | audio |
|---|---|---|---|
| `ps2` | `ps2-decomp/work/SLUS_201.74.modded` (retail + decomp mod) in PCSX2 | DebugServer, pad mailbox stub, window capture cropped to 640x448 | `build-32/rr_loopback.exe` (WASAPI loopback), QPC marks |
| `native` | `build-32/rr_game.exe` with `RR_MOD=sandbox` (`src/mods/`) | control server `RR_CTL_PORT` (`tests/rr_ctl_server.cpp`) | `RR_AUDIO_DUMP` (what the device played), played-sample marks |

The test bodies are the decomp's own, imported unchanged (`ps2-decomp/tests/sandbox/test_*.py`), plus
`test_ai_driver.py` (category `ai_driver`) and `test_collisions.py` (category `collision`). Each test is bracketed by audio marks on both sides; the slices are
compared with `tools/parity/compare_audio.py` (LEVEL > 6 dB, SHAPE envelope corr < 0.6, PITCH > 25 cents,
DROPOUT > 60 ms, SILENT) and a spectrogram per test is written (native top, PS2 bottom).
Two PS2-vs-native differences that are not audio bugs are factored out: digital-silence runs >= 200 ms are cut from
the PS2 slice (CD loading during in-place reloads: a reload test takes ~15 s on the PS2 vs ~9 s natively;
`ps2_load_silence_s` in the report), and a native exact-zero gap is paired with a PS2 silence gap (the reload's
voice reset: ~70 ms natively, `reload_gaps`). Native gaps with no PS2 counterpart still flag DROPOUT.
SHAPE on reload / free-driving tests is mostly trajectory timing; look at the spectrogram before chasing it.

### Collision tests (`test_collisions.py`, category `collision`)
Seven tests sample every car every frame (one block read of the physics body per car) and measure the collision
response itself, not just "it happened":
- **Walls** (`collision_wall_headon_fast` / `_slow` / `_glancing`): approach speed at impact, where it hit, rebound
  speed / restitution, speed kept after 0.5 s, heading change, spin, containment; glancing: tangential speed kept and
  slide along the wall.
- **Car vs car** (`collision_car_tbone` / `_rear_end`): 2-car race, the CPU car is *parked* (unlinked from the AI list
  gp+0x1178, neutral controls, teleported twice so its wheel spin dies out) and P1 is aimed at its measured position.
  Metrics: contact tick, P1 speed kept, momentum handed over, response depth, the struck car's hop height / flip /
  shove distance / yaw, time the cars stay stuck together. (Car-vs-car contact only fires when the centres pass within
  ~0.5 m, on the PS2 too; the struck car hops +2.19 m/s and somersaults over P1: original behaviour.)
- **Objects** (`collision_objects_props` / `_eggs`): which Zone E props / Zone C eggs were hit, destroyed or knocked,
  speed lost per object, exit speed.

Each test also reports `sfx_requests`: the sound requests the game queued for the IOP during the impact, read from
the EE audio command buffers (0x002400C0, double-buffered, ops 0x03 / 0x13 / 0x1A / 0x21 / 0x1C). The EE code is the
same on both sides, so equal requests + different audio = a native audio-host mixing bug. Per-frame traces land in
`<run>/<side>/traces/<test>.json`.

**Audio events.** A test can ask for an extra audio comparison of a race-tick window (`_Tracker.audio_event`): the
collision tests compare 0.25 s before to 0.75 s after each contact (report column "Event audio", spectrograms
`audio_cmp/spec_<test>__impact.png`, flags prefixed `IMPACT:`). `RR_AUDIO_TRACE=1` makes rr_game log every 3D SFX
command it renders (`[audio-cmd]` / `[audio-sfx]` lines, gains included).

Runner order keeps `tracks_ui` last (its exit-to-main-menu test leaves the game in the frontend).

```
python tools/sandbox/run_ab.py --list                                   # 63 tests, 8 categories
python tools/sandbox/run_ab.py --category collision --shots               # walls, car vs car, objects
python tools/sandbox/run_ab.py --shots                                  # everything, both sides
python tools/sandbox/run_ab.py --category physics,powerups --shots
python tools/sandbox/run_ab.py --test powerup_6_nitro_boost,ai_driver_retail_se1 --shots --show
python tools/sandbox/run_ab.py --side native --category stunts          # iterate on a native fix, no PCSX2
python tools/sandbox/run_ab.py --compare-only local/sandbox/runs/<run>  # re-compare saved ps2.json + native.json
python tools/sandbox/run_ab.py --reinject ...                           # rebuild the PS2 modded ELF first
```
Output (git-ignored): `local/sandbox/runs/<stamp>/` — `ps2.json`, `native.json`, `ab_report.md/json`,
`{ps2,native}/shots/`, `ab_shots/<test>_ab.png` (PS2 | native), `audio/` (raw captures), `audio_cmp/`
(spectrograms). Exit code 0 = every test PASS with clean audio.

Setup: `ps2-decomp/config.toml` `[pcsx2]` (DebugServer build), `pip install -r ps2-decomp/requirements.txt`,
`cmake --build build-32 --target rr_game rr_loopback`, and once `python tools/sandbox/run_ab.py --reinject --list`
(or `ps2-decomp/mods/debug_sandbox/inject_mod.py --input <retail ELF> --output ps2-decomp/work/SLUS_201.74.modded`).
Windows builds < 20348 (Win10) record the PS2 audio from the default endpoint: keep the desktop quiet during the
PS2 pass. Only one PCSX2-driving tool at a time (parity, campaign, MCP probes).

## Mods (native)
- `src/mods/debug_sandbox/` — `debug_mod.c` + `sandbox_map.h`, ported from the decomp (logic unchanged; game RAM is
  identity-mapped, so raw `0x001Fxxxx` accesses are as on the PS2). The 7 PS2 JAL hooks are linker `--wrap`s of
  `frontend_run_screen` (boot), `frontend_screen_main_menu`, `race_sim_update_frame`, `race_render_frame`,
  `race_spawn_starting_grid`, `scene_vis_draw_sectors` (race render only) and `actor_pickup_on_collect`.
- `src/mods/ai_driver/` — `__wrap_ai_update_car_throttle_steer` = the campaign.py RAM stub in C: the CPU driver
  drives player 1 (private AI struct per race, built by `ai_car_init_state` without list link / `car_actor_init`).
- Enable: `RR_MOD=sandbox,ai_driver` (rr_game; inert by default) or at run time via the `rr_mod_flags` word.
  Play it: `RR_MOD=sandbox RR_WINDOW=1 build-32/rr_game.exe` (SELECT or L1+R1 opens the Trainer).
- Control server (`RR_CTL_PORT=<port>`): `r/w/pad/sym/frame/shot/quit`, see `tests/rr_ctl_server.hpp`.

Keep `src/mods/debug_sandbox/` in sync with the decomp mod when it changes (the PS2 side injects the decomp copy).
