# Architecture — Rumble Racing Native Port (PC / Web / Multiplayer)

## Design Philosophy: Direct Native Source Port (No PS2 Hardware Emulation)

This repository is a **clean-slate, portable native port** of *Rumble Racing* (PS2, NTSC-U `SLUS_201.74`) built from the verified, human-readable C decompilation in the [`ps2-decomp/`](https://github.com/ChrisCoy/rumble-racing-ps2-decomp) Git submodule.

Instead of emulating PS2 hardware (EE RAM layout, DMAC, GIF/VIF packets, VU1 microcode, or IOP modules) or keeping a 32-bit compatibility shim:

1. **`ps2-decomp/` is our bit-exact reference & oracle (read-only submodule):**
   - Contains all 2,172 verified C functions (`src/{sdk,engine,game}/`), headers, symbol maps, the R5900/VU0/IPU interpreter (`ps2tr/`), `difftest.py`, and the 54-scenario `debug_sandbox`.
   - Whenever we port a subsystem and want to verify exact physics, AI, stunt, or powerup behavior, we validate against `ps2-decomp/` and live `PCSX2-MCP`.
2. **`src/game/` and `src/engine/` are native, editable C/C++ ported directly for modern targets:**
   - Standard native pointers and structs (64-bit desktop & 32-bit WebAssembly/Emscripten friendly).
   - Game simulation state kept cleanly decoupled from rendering and input so we can support **Web (Emscripten/WASM)** and **online multiplayer** (deterministic simulation / remote inputs / rollback or state sync) in the future.
3. **`src/platform/` + `include/rr/platform/` is a thin, portable platform boundary:**
   - `video.h` — Windowing & modern 3D rendering (Desktop GPU today, WebGL/WebGPU later)
   - `audio.h` — Audio mixer & streaming (Desktop audio today, WebAudio later)
   - `input.h` — Normalized player inputs (keyboard, gamepad, or remote network peers)
   - `fs.h` — BYOD asset loading from extracted disc files (or virtual FS on Web)

## Repository Layers

```text
+-------------------------------------------------------------------+
|  src/main.cpp — Portable Entrypoint & Frame Loop (PC / Web)       |
+-------------------------------------------------------------------+
|  src/game/    — Directly ported game logic (cars, physics, AI,    |
|                 tracks, stunts, powerups, UI, future multiplayer) |
+-------------------------------------------------------------------+
|  src/engine/  — Directly ported high-level engine (scene, meshes, |
|                 textures, animations, audio triggers, asset I/O)  |
+-------------------------------------------------------------------+
|  src/platform/ + include/rr/platform/                             |
|   - video.h   - audio.h   - input.h   - fs.h                      |
+-------------------------------------------------------------------+

Reference & Oracle Submodule (not compiled into PC binary):
  ps2-decomp/ (2,172 verified PS2 C functions + ps2tr/ + difftest)
```
