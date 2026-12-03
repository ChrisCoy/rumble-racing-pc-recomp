# Rumble Racing — Native Port (PC / Web / Multiplayer)

> [!WARNING]
> **Early Work in Progress (WIP) — Not Playable Yet.**
> This repository is in its initial clean-slate setup phase. The verified PS2 C decompilation is complete in the [`ps2-decomp/`](https://github.com/ChrisCoy/rumble-racing-ps2-decomp) submodule, and porting the engine, rendering, audio, and game subsystems to native PC (with future Web/WASM and Multiplayer support) is actively starting here.

A clean-slate, portable native port of *Rumble Racing* (PS2, NTSC-U `SLUS_201.74`) built by directly porting the verified, human-readable C decompilation from [`rumble-racing-ps2-decomp`](https://github.com/ChrisCoy/rumble-racing-ps2-decomp) (included as the `ps2-decomp/` Git submodule for reference and oracle verification).

Designed from day one without PS2 hardware emulation overhead — targeting **native PC first**, with clean architecture for future **Web (WebAssembly/Emscripten)** and **Multiplayer** support.

## Legal Notice (BYOD — Bring Your Own Disc)

This repository contains **zero** copyrighted game assets, disc images, extracted files, PS2 BIOS, ELF/IRX binaries, or proprietary SDK files. To run or test the port, you must supply files extracted from your own legally owned copy of *Rumble Racing* (USA, `SLUS_201.74`) inside `ps2gamefiles/` (which is strictly gitignored).

## Repository Layout

| Path | Purpose |
|---|---|
| `src/game/` | Directly ported, editable game logic (physics, cars, AI, tracks, stunts, powerups, UI) |
| `src/engine/` | Directly ported high-level engine subsystems (rendering, asset loaders, audio, camera) |
| `src/platform/` & `include/rr/platform/` | Thin portable platform layer (`video`, `audio`, `input`, `fs`) for PC and future Web/WASM |
| `src/main.cpp` | Portable entrypoint and main loop |
| `tests/` | Unit and regression tests (`ctest`) |
| `tools/` | Developer utilities (including Frida/REA scripts in `tools/rea/`) |
| `docs/` | Architecture ([ARCHITECTURE.md](docs/ARCHITECTURE.md)), workflow ([WORKFLOW.md](docs/WORKFLOW.md)), and PS2 notes ([ps2-hardware-notes.md](docs/ps2-hardware-notes.md)) |
| `ps2-decomp/` | Git submodule (`ChrisCoy/rumble-racing-ps2-decomp`): 2,172 bit-exact PS2 C functions + R5900/VU0/IPU oracle (`ps2tr/`) used as ground-truth reference |
| `ps2gamefiles/` | *(Local only, gitignored)* Your retail disc image and extracted files |
| `local/` | *(Local only, gitignored)* Machine-specific helper files (e.g., Ghidra CSV exports) |

## Quick Start

```powershell
# 1. Clone with submodule
git clone --recursive https://github.com/ChrisCoy/rumble-racing-pc-recomp.git
cd rumble-racing-pc-recomp

# 2. Configure, build, and run tests
cmake -S . -B build -G Ninja
cmake --build build
ctest --test-dir build --output-on-failure

# 3. Run (pointing to your local extracted disc)
.\build\rumble_racing_pc.exe --disc-dir .\ps2gamefiles\extracted
```

## Verification & Reference Oracle

All tooling from the PS2 decompilation repository — including the R5900/VU0/IPU interpreter, `difftest.py`, `readable.py`, static ABI auditors, and the Debug Sandbox Arena — is documented in [`ps2-decomp/docs/TOOLS_OVERVIEW.md`](https://github.com/ChrisCoy/rumble-racing-ps2-decomp/blob/main/docs/TOOLS_OVERVIEW.md).
