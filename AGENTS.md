# Rumble Racing Native Port — Agent Guide

This repository is a **portable native port** (PC first, designed for future Web/WASM and Multiplayer) of *Rumble Racing* (PS2, `SLUS_201.74`), built by directly porting the verified C decompilation from the `ps2-decomp/` Git submodule (`https://github.com/ChrisCoy/rumble-racing-ps2-decomp`).

## First Reads
0. [`memory/NEXT.md`](memory/NEXT.md) — **resume point** (current phase / last step / next step); then `memory/progress.md`, tail of `memory/journal.md`, `memory/lessons.md`. Full plan: [`docs/MIGRATION_PLAN.md`](docs/MIGRATION_PLAN.md). Update these at the end of every session (see skill `pc-port-workflow`).
1. [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md) — Native port design (revised 2026-12-05): the real game main loop runs natively from the decomp C on the `rr_compat` identity arena, and a high-level GS backend translates the game's own GIF/VIF1/VU1 output into GPU draws
2. [`docs/WORKFLOW.md`](docs/WORKFLOW.md) — CMake build, `ps2-decomp` oracle usage, and Three-MCP workflow
3. [`docs/ps2-hardware-notes.md`](docs/ps2-hardware-notes.md) — Retail `SLUS_201.74` asset/FMV/disc format notes
4. [`ps2-decomp/docs/TOOLS_OVERVIEW.md`](https://github.com/ChrisCoy/rumble-racing-ps2-decomp/blob/main/docs/TOOLS_OVERVIEW.md) — Complete CLI matrix for all decomp, oracle (`ps2tr/`), audit, and sandbox tools

## Quick Rules
- **Run the real game (direction since 2026-12-05):** the goal is `game_main` -> `engine_init` -> `game_main_loop` running natively (32-bit `build-32`, decomp C on the `rr_compat` identity-mapped arena) and getting further each step: boot -> FMV/LSC -> menus -> race -> results. Measure progress as "the real game reaches X", never as new test-harness features (`rr_legacy_exp --race/--view` are frozen debugging aids).
- **Rendering = high-level GS backend, not per-asset rewrites:** intercept the game's DMA kicks and translate GIF packets (GS register state -> GPU draws, GS local memory -> textures) and VIF1 + VU1 microprograms (native VU1 interpreter first, GLSL replacements later) in `src/engine/gs/`. Not cycle-accurate: no DMAC timing, no CRTC. IOP/SPU2/CDVD/memcard are never emulated; replace them at the SDK call boundary (native file I/O, miniaudio, local saves). `src/platform/` stays the only place that touches Raylib/miniaudio/FFmpeg.
- **Fix bugs with the oracle:** readable decomp C + `ps2-decomp/ps2tr/` + live `PCSX2-MCP` are the ground truth when the native run diverges.
- **BYOD:** Never commit files from `ps2gamefiles/` or `local/`, nor any disc image, ELF, IRX, BIOS, or build artifact.
- **Build & Test:** `cmake -S . -B build -G Ninja`, `cmake --build build`, `ctest --test-dir build --output-on-failure`.
- **Oracle Discipline:** Keep `ps2-decomp/` clean as the bit-exact PS2 reference; run its Python tools from `ps2-decomp/` using `ps2-decomp/.venv/Scripts/python`.
