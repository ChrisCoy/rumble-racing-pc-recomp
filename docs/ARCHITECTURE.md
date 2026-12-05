# Architecture — Rumble Racing Native Port (PC / Web / Multiplayer)

## Design Philosophy (revised 2026-12-05): Run the Real Game Natively + High-Level GS Backend

This repository is a **portable native port** of *Rumble Racing* (PS2, NTSC-U `SLUS_201.74`) built from the verified, human-readable C decompilation in the [`ps2-decomp/`](https://github.com/ChrisCoy/rumble-racing-ps2-decomp) Git submodule.

**Direction change (2026-12-05).** Until now we hand-assembled test scenes (`rr_legacy_exp --race/--view`) and
re-implemented rendering natively per asset type (obf/o3d viewer). That produced a lot of scaffolding but no game:
the game's own main loop never ran, and every renderer (HUD, FX, cars, menus, text) would have had to be rewritten.
The new direction is:

1. **The game's own code runs, top-down.** The decomp C (~994 files already compile in the 32-bit `build-32`)
   runs natively from `game_main` -> `engine_init` -> `game_main_loop` (frontend <-> race) on the identity-mapped
   `rr_compat` arena. CPU, math and game logic stay native C (no R5900 emulation). Progress is measured by
   **how far the real game gets** (boot -> FMV/LSC -> menus -> race -> results), not by test harnesses.
2. **High-level GS backend (`src/engine/gs/`, planned).** The game already builds its own draw data: GIF packets,
   VIF1 chains (`render_flush_dirty_state`, `O3dPacket`, `GsOtMgr`) and VU1 microprograms (`gVu1_code`). Instead of
   rewriting each renderer, we intercept at the **DMA kick boundary** (the SDK `sceDma*`/`dma_kick`-style calls) and
   translate the packets into GPU work:
   - **GIF** (PACKED / REGLIST / IMAGE) -> GS register state machine -> batched triangles/sprites + texture uploads
     (GS local memory 4 MB kept as a byte array; textures decoded from it with the PSM swizzles we already have in `txf`).
   - **VIF1** (UNPACK/STCYCL/STMASK/MSCAL/DIRECT...) -> VU1 data memory; **VU1 microprograms** run by a native C++
     VU1 interpreter (same ISA as VU0; reuse `ps2-decomp/ps2tr/vu0.py` semantics) that emits GIF output -> GS backend.
     Hot microprograms can later be replaced by GLSL (identified via `ghydra`), validated against the interpreter.
   - This is **not** cycle-accurate hardware emulation: no DMAC timing, no GS CRTC/PCRTC, no bus arbitration;
     packets are processed synchronously at kick time and the frame is presented at the game's vsync call.
3. **What stays high-level / native:** IOP is never emulated: `sceSif*`/RPC to `AUDIO.IRX`, CD/DVD streaming and
   memory card are replaced at the SDK boundary (native file I/O, miniaudio mixer + VAG ADPCM, local saves).
   FMV (`.FLM` MPEG-2) is decoded with FFmpeg; IPU calls are replaced at the SDK boundary.
4. **Bugs are fixed with the oracle:** the readable decomp C plus `ps2-decomp/ps2tr/` (R5900/VU0/IPU) and live
   `PCSX2-MCP` (screenshots, memory, GS dumps) are the ground truth when the native run diverges.
5. **Modernize later (Strangler Fig):** once a subsystem runs inside the real game and matches the oracle, it can be
   converted to clean native structs / native renderers (e.g. a GLSL replacement for a VU1 microprogram). The
   existing native `src/engine/` asset code (txf/obf/o3d, viewer) stays as tooling and as decoders reused by the
   GS backend.

The **addressing adaptation layer** (`include/rr/compat/rr_compat.h`) is unchanged: the EE RAM range is reserved at
the same virtual addresses the game used (`[0x00100000, 0x02000000)`), so legacy `u32` pointers, `GP32(off)` and
`D_XXXXXXXX` are valid host pointers in the 32-bit build (see `docs/MIGRATION_PLAN.md` Section 3.1).

## Repository Layers

```text
+-------------------------------------------------------------------+
|  game_main / game_main_loop (decomp C, unchanged logic)           |
|  src/game/ legacy build (build-32, rr_compat identity arena)      |
+-------------------------------------------------------------------+
|  SDK boundary replacements (src/game/support, src/engine/*):      |
|   - DMA kick -> src/engine/gs/ (GIF/VIF1 + VU1 interp -> GPU)     |
|   - sceSif/IOP RPC -> native audio / file I/O / saves             |
|   - pad, timers, vsync, threads -> rr::platform                   |
+-------------------------------------------------------------------+
|  src/engine/  — native decoders (txf/obf/o3d), GS backend, viewer |
+-------------------------------------------------------------------+
|  src/platform/ + include/rr/platform/                             |
|   - video.h   - audio.h   - input.h   - fs.h   - media.h          |
+-------------------------------------------------------------------+

Reference & Oracle Submodule (not compiled into PC binary):
  ps2-decomp/ (2,172 verified PS2 C functions + ps2tr/ + difftest)
```

Platform boundary (`include/rr/platform/`): `video.h` (window + GPU), `audio.h`, `input.h` (abstract
`ControllerState`, also the future multiplayer input path), `fs.h` (BYOD disc files), `media.h` (FFmpeg).
Never include `raylib.h`/`rlgl.h` outside `src/platform/raylib/`.
