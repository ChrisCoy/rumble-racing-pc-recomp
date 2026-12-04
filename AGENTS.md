# Rumble Racing Native Port — Agent Guide

This repository is a **portable native port** (PC first, designed for future Web/WASM and Multiplayer) of *Rumble Racing* (PS2, `SLUS_201.74`), built by directly porting the verified C decompilation from the `ps2-decomp/` Git submodule (`https://github.com/ChrisCoy/rumble-racing-ps2-decomp`).

## First Reads
0. [`memory/NEXT.md`](memory/NEXT.md) — **resume point** (current phase / last step / next step); then `memory/progress.md`, tail of `memory/journal.md`, `memory/lessons.md`. Full plan: [`docs/MIGRATION_PLAN.md`](docs/MIGRATION_PLAN.md). Update these at the end of every session (see skill `pc-port-workflow`).
1. [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md) — Direct native port design (no PS2 hardware emulation; PC/Web/Multiplayer friendly)
2. [`docs/WORKFLOW.md`](docs/WORKFLOW.md) — CMake build, `ps2-decomp` oracle usage, and Three-MCP workflow
3. [`docs/ps2-hardware-notes.md`](docs/ps2-hardware-notes.md) — Retail `SLUS_201.74` asset/FMV/disc format notes
4. [`ps2-decomp/docs/TOOLS_OVERVIEW.md`](https://github.com/ChrisCoy/rumble-racing-ps2-decomp/blob/main/docs/TOOLS_OVERVIEW.md) — Complete CLI matrix for all decomp, oracle (`ps2tr/`), audit, and sandbox tools

## Quick Rules
- **Direct Native Port:** Port & refactor game/engine code directly into `src/game/` and `src/engine/` with clean native types and a thin `src/platform/` layer (`video`, `audio`, `input`, `fs`). Do **not** emulate EE RAM/DMAC/IOP/VU1 hardware.
- **BYOD:** Never commit files from `ps2gamefiles/` or `local/`, nor any disc image, ELF, IRX, BIOS, or build artifact.
- **Build & Test:** `cmake -S . -B build -G Ninja`, `cmake --build build`, `ctest --test-dir build --output-on-failure`.
- **Oracle Discipline:** Keep `ps2-decomp/` clean as the bit-exact PS2 reference; run its Python tools from `ps2-decomp/` using `ps2-decomp/.venv/Scripts/python`.
