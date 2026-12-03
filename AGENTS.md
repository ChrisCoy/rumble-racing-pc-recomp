# Rumble Racing Native PC Port — Agent Guide

This repository is the **native PC port** of *Rumble Racing* (PS2, `SLUS_201.74`) built on top of the verified C decompilation in the `ps2-decomp/` Git submodule (`https://github.com/ChrisCoy/rumble-racing-ps2-decomp`).

## First Reads
1. [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md) — Native PC port layers & HAL design
2. [`docs/WORKFLOW.md`](docs/WORKFLOW.md) — CMake build, `ps2-decomp` oracle usage, and Three-MCP workflow
3. [`docs/ps2-hardware-notes.md`](docs/ps2-hardware-notes.md) — Retail `SLUS_201.74` hardware/FMV/IPU/SIF notes
4. [`ps2-decomp/docs/TOOLS_OVERVIEW.md`](https://github.com/ChrisCoy/rumble-racing-ps2-decomp/blob/main/docs/TOOLS_OVERVIEW.md) — Complete CLI matrix for all decomp, oracle (`ps2tr/`), audit, and sandbox tools

## Quick Rules
- **BYOD:** Never commit files from `ps2gamefiles/` or `local/`, nor any disc image, ELF, IRX, BIOS, or build artifact.
- **PC Port Build:** `cmake -S . -B build -G Ninja`, `cmake --build build`, `ctest --test-dir build --output-on-failure`.
- **Submodule Discipline:** Run `ps2-decomp` Python tools from `ps2-decomp/` using `ps2-decomp/.venv/Scripts/python`. Gate any edits inside `ps2-decomp/` with `tools/difftest.py` and/or `tools/readable.py verify`.
- **MCP Stack:** `ghydra` (`SLUS_201.74` MIPS ELF), `pcsx2` (live PS2 oracle), `rea` (Frida/PE on `build/rumble_racing_pc.exe`, offline ELF/IRX inspection).
