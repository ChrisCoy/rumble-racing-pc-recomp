# Rumble Racing — Native PC Port

A clean-slate native PC port of *Rumble Racing* (PS2, NTSC-U `SLUS_201.74`) built directly on top of the **verified, human-readable C decompilation** of all 2,172 game functions in [`rumble-racing-ps2-decomp`](https://github.com/ChrisCoy/rumble-racing-ps2-decomp) (included as the `ps2-decomp/` Git submodule).

## Legal Notice (BYOD — Bring Your Own Disc)

This repository contains **zero** copyrighted game assets, disc images, extracted files, PS2 BIOS, ELF/IRX binaries, or proprietary SDK files. To run or test the port, you must supply files extracted from your own legally owned copy of *Rumble Racing* (USA, `SLUS_201.74`) inside `ps2gamefiles/` (which is strictly gitignored).

## Repository Layout

| Path | Purpose |
|---|---|
| `ps2-decomp/` | Git submodule (`ChrisCoy/rumble-racing-ps2-decomp`): 2,172 verified C functions (`src/sdk`, `src/engine`, `src/game`), headers, symbol maps, R5900/VU0/IPU oracle (`ps2tr/`), and test/audit tools |
| `include/rr/hal/` | Native PC Hardware Abstraction Layer interfaces (Video/GS, Audio/SPU2, Input/PAD, FS/CDVD, Memory, DMA) |
| `include/rr/compat/` | Compatibility layer for compiling 32-bit EE C code natively on x64 PC |
| `src/` | PC entrypoint (`main.cpp`) and HAL/compat implementations |
| `tests/` | Unit and regression tests for the PC runtime/HAL (`ctest`) |
| `tools/` | PC port developer utilities (including Frida/REA runtime scripts in `tools/rea/`) |
| `docs/` | Architecture ([ARCHITECTURE.md](docs/ARCHITECTURE.md)), workflow ([WORKFLOW.md](docs/WORKFLOW.md)), and PS2 hardware notes ([ps2-hardware-notes.md](docs/ps2-hardware-notes.md)) |
| `ps2gamefiles/` | *(Local only, gitignored)* Your retail disc image and extracted files |
| `local/` | *(Local only, gitignored)* Machine-specific helper files (e.g., Ghidra CSV exports) |

## Quick Start

```powershell
# 1. Clone with submodule
git clone --recursive https://github.com/ChrisCoy/rumble-racing-pc-recomp.git
cd rumble-racing-pc-recomp

# 2. Configure, build, and run runtime smoke tests
cmake -S . -B build -G Ninja
cmake --build build
ctest --test-dir build --output-on-failure

# 3. Run the PC port skeleton (pointing to your local extracted disc)
.\build\rumble_racing_pc.exe --disc-dir .\ps2gamefiles\extracted
```

## Verification & Reference Oracle

All tooling from the PS2 decompilation repository — including the R5900/VU0/IPU interpreter, `difftest.py`, `readable.py`, static ABI auditors, and the Debug Sandbox Arena — is documented in [`ps2-decomp/docs/TOOLS_OVERVIEW.md`](https://github.com/ChrisCoy/rumble-racing-ps2-decomp/blob/main/docs/TOOLS_OVERVIEW.md).
