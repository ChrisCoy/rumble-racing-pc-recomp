# Parity work queue (native vs PCSX2)

Driven by `python tools/agent_loop/run.py --profile parity` (prompt `tools/agent_loop/prompts/parity.md`).
Tools: `tools/parity/README.md`. One item per iteration; top of the Queue first. Keep this file < 120 lines:
fixed items move to Settled as one line.

## Scenarios
| scenario | passes | last result (date) |
|---|---|---|
| boot_menu | video audio | 2026-12-07: video 5/5 ok (title ssim 0.9725); timing 0 off (state 4 at 780 vs 780); audio ref invalid (PCSX2 muted in Volume Mixer, Dec 6 ref had desktop audio) |
| menu_music | audio | 2026-12-07: BLOCKED (PCSX2 muted in Windows Volume Mixer -> 0.0 silence; Dec 6 ref was desktop audio) |
| title_attract | video | 2026-12-07: OK (video 24/24 ok, timing 0 off, state 4 at 779 vs 779) |

## Queue (open mismatches, highest priority first)
1. **Audio: menu music brighter/louder than PS2** (menu_music, calibration scenario; user reports "som mais agudo" and
   dropouts).
   - **BLOCKED on user:** `D:\programas\PCSX2-MCP\pcsx2-qt.exe` is **muted** (and at 62.5% volume) in Windows Volume
     Mixer (`HKCU\...\Audio\PolicyConfig\PropertyStore\3ff39b67_0\{219ED5A0-9CBF-4F3A-B927-37C9E5C5F14F}`: val `5` =
     `VT_BOOL 0xFFFF` muted, val `3` = `0x3F1FEF40` = 0.625). Dec 6 cached refs (`menu_music`, `boot_menu`) only had
     audio from another desktop app (`-31..-37 dB` during silent PS2 boot `0..15s`, `env_corr <= 0.28` vs `FE2.TRK`
     `MGAV` at all rates). Fresh `--refresh-ref` on a quiet desktop recorded `4,488,000` frames of exact `0.0` silence
     (`rr_loopback --system` verified OK with a 440 Hz tone, peak `0.383`). Unmute `pcsx2-qt.exe` at 100% in Volume
     Mixer, then re-record `menu_music` and `boot_menu` (`--refresh-ref`). Added pure-silence rejection (`rc=5`) to
     `tools/parity/ps2_run.py` so muted captures are never cached.
   - **Native bugs already identified (ready to fix once clean PS2 ref exists):**
     - `FE2.TRK` `MGAV` (173 chunks @ `0x1f8c040`) stereo layout (`L/R` `0x2fc0` halves) & VAG decode verified clean
       (smooth chunk boundaries, L/R corr `+0.54..+0.85`).
     - `rr_mix_stream_ring` & `rr_audio_mix` (`src/game/overrides/audio_iop_host.c`) use zero-order hold resampling
       `22050->48000 Hz` (`-20.1 dB` imaging in `10-24 kHz` = "som mais agudo") -> implement 4-point SPU2 Gaussian
       interpolation.
     - `func_001AC3F0(ch, vol)` (`src/game/overrides/audio_set_channel_volume.c`) is a no-op (`audio_init.c` sets
       `ch1..5 = 0x4B, 0x38, 0x40, 0x4B, 0x40`); wire to mixer gains and calibrate against clean PS2 dBFS.
2. **Coverage: add scenarios** for menu -> 1P race (in-race video + engine/music audio), the intro FMV (audio
   sync), pause menu and results screen. One scenario per iteration, then file its mismatches.

## Settled (fixed or proven benign; one line each: what, cause, commit)
- `title_attract` / `boot_menu` title screen (`SPLASH1.LSC`) zoomed 2x & copyright missing: `mpeg_render_begin`/`mpeg_render_end` were stubbed in `legacy_stubs.c` and omitted from `mpeg_host.c`, leaving `prim_set_screen` in frame mode (`512x448`) after `EAGAMES.FLM` instead of restoring field mode (`512x224`); compiled both real + bracketed `mpeg_play_file` (`boot_menu` 5/5 ok, `title_attract` 20/24 ok, title ssim 0.22 -> 0.9725, commit `66efec2`).
- `title_attract` / `boot_menu` -34f title->menu timing & fade boundary mismatches (`t_000`/`001`/`014`/`015`): `mpeg_play_movie` was stubbed and omitted from `mpeg_host.c` (missing 2 swaps in `EAGAMES.FLM` + 32 swaps in `INTRO.FLM` = 34f), and `gs_ot_kick.c` / `rr_game.cpp` lacked GS `ALPHA_1=0x89` (`Cd * C`) + double-buffered RT retention for iterative fade-outs/clears; compiled real `mpeg_play_movie`, handled `ALPHA` `Cd*C`, and added 2 ping-pong RTs in `rr_game.cpp` (`title_attract` OK 24/24 + 0f delta, `boot_menu` video 5/5 + 0f delta).
