---
name: pc-port-workflow
description: Build, develop, and debug the Rumble Racing portable native port (PC / Web / Multiplayer) by running the real game main loop (game_main -> game_main_loop) natively from the verified ps2-decomp/ C on the rr_compat identity arena (32-bit build-32), with a high-level GS backend that translates the game's own GIF/VIF1/VU1 output into GPU draws over a thin src/platform/ layer (Raylib/miniaudio/FFmpeg); bugs fixed against the R5900/VU0/IPU oracle in ps2-decomp/ps2tr/ and Three-MCP (ghydra, pcsx2, rea).
---

# Rumble Racing Native Port Workflow

Invoking this skill means: **start or resume the recomp**. Do not just summarize; follow the Boot protocol and then work.

## Boot (every session — mandatory)
1. Read `memory/NEXT.md` (current phase, last step, next step, blockers, decisions already taken).
2. Read `memory/progress.md` (phase checklist) and the tail of `memory/journal.md`.
3. Read `memory/lessons.md`, and `docs/MIGRATION_PLAN.md` (only the sections for the current phase + Sections 2–3 on first run).
4. Run `git status -s` and `git log --oneline -5` to confirm the repo matches the memory (if not, trust git, fix the memory).
5. Tell the user in 2–3 lines: current phase, what you will do now. Then execute the "Next step" from `NEXT.md` without asking, unless a blocker/open question exists.

## Loop
- Work in small verifiable increments: build (`cmake --build build-32`), `ctest --test-dir build-32`, validate against the oracle when touching physics/AI/asset parsing.
- **Every step must move the REAL game forward** (direction since 2026-12-05): the real `game_main` run gets further (later fault, fewer stub hits, a new screen/frame drawn by the game itself via the GS backend). Do NOT add features to test scaffolding (`rr_legacy_exp --race/--view`, CSV replay, auto-steer, viewer feeds); use them only as debugging aids. If a step only improves scaffolding, it is the wrong step.
- After each meaningful milestone: tick the item in `memory/progress.md`, record reusable findings in `memory/lessons.md`, commit code + memory together.

## Unattended runs: `tools/agent_loop/run.py` (not `/loop`)
`/loop` re-fires the prompt inside one conversation, so context (and per-turn cost) only grows. For unattended
work run `python tools/agent_loop/run.py` from a terminal: each iteration is a fresh `claude -p` session that
boots from `memory/`, does ONE increment (`prompts/step.md`; `prompts/fix.md` when the script's build-32+ctest
gate is red), commits, and ends with a `STATUS:` line. It stops on done/blocked/need-user, 2 iterations without a
commit, `--total-budget`, or `local/agent_loop/STOP`. Ledger/logs: `local/agent_loop/<profile>/` (`--report`).
`--profile readable --repo <ps2-code-recomp-translation>` runs `readable-c` auto ticks the same way (sonnet/low,
no commits, progress = work-tree diff). `--profile parity` runs the native-vs-PCSX2 video/audio/timing parity
loop via `run.py` (Claude, `--total-budget`) or `run_gemini.py` (Antigravity `agy -p`, bound with `--iters`,
model `gemini-4-neon-medium`, stop file `local/agent_loop/PARITY_STOP`): queue in `memory/PARITY.md`, pipeline
tools in `tools/parity/README.md`. So NEXT.md must always name one concrete, verifiable next step.

## End of session (mandatory, also when the user stops mid-task)
1. Rewrite `memory/NEXT.md`: phase, last step, next step (concrete, actionable), open questions.
2. Append one line to `memory/journal.md` (`date | phase | done | commit | next`).
3. Update `memory/progress.md` checkboxes. Commit the `memory/` changes with the work. Never delete `memory/`.

## Core Strategy (revised 2026-12-05): run the real game, translate its rendering
1. **Real main loop, native C.** `game_main` -> `engine_init` -> `game_main_loop` (frontend <-> race) from the decomp
   C (~994 files compile in `build-32`, i686 llvm-mingw) on the `rr_compat` identity-mapped arena: EE RAM is reserved
   at its PS2 virtual addresses (`[0x00100000, 0x02000000)`), so legacy `u32` pointers, `GP32(off)` and `D_XXXXXXXX`
   are valid host pointers. CPU/math/logic are native (no R5900 emulation). Missing functions are link stubs that log
   `[rr] stub called:`; the stub-hit list + first fault are the work queue.
2. **High-level GS backend (`src/engine/gs/`).** Intercept the game's DMA kicks (VIF1/GIF channels) and translate:
   GIF PACKED/REGLIST/IMAGE -> GS register state -> batched GPU draws; GS local memory (4 MB byte array) -> textures
   (reuse `txf` PSM swizzle/CLUT code); VIF1 UNPACK/MSCAL -> VU1 memory + native VU1 interpreter -> GIF output.
   Synchronous, not cycle-accurate (no DMAC timing, no CRTC); present at the game's vsync. GLSL replacements for hot
   VU1 microprograms come later, validated against the interpreter.
3. **SDK-boundary replacements, never hardware:** IOP/`sceSif` RPC (audio, CD streaming), memcard, pad, timers,
   threads/semaphores -> native implementations behind `rr::platform`. Never emulate IOP/SPU2/CDVD.
4. **Bugs -> oracle.** When the native run diverges, compare against `ps2-decomp/ps2tr/` (`difftest.py`, savestate
   lockstep) and live `PCSX2-MCP` (memory, screenshots). Use the readable decomp C to reason.
5. **Modernize afterwards.** Only after a subsystem runs inside the real game and matches the oracle, refactor it to
   clean native types / native renderers (Strangler Fig). `src/platform/` stays 100% native C++20; never include
   `raylib.h`/`rlgl.h` outside `src/platform/raylib/`.

## Architecture Summary
- **Reference & Oracle (submodule):** `ps2-decomp/src/{sdk,engine,game}/` (2,172 verified PS2 functions) + `ps2-decomp/ps2tr/` + `ps2-decomp/symbols/`.
- **Native Port Codebase:** `src/game/`, `src/engine/`, `src/platform/`, `include/rr/platform/`, `src/main.cpp`, `tests/`.
- **Docs:** `docs/ARCHITECTURE.md`, `docs/WORKFLOW.md`, `docs/ps2-hardware-notes.md`, and `ps2-decomp/docs/TOOLS_OVERVIEW.md`.

## Build & Test Loop
```bash
# 32-bit legacy build (the real game): i686 llvm-mingw toolchain
cmake -S . -B build-32 -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-i686-llvm-mingw.cmake
cmake --build build-32 && ctest --test-dir build-32 --output-on-failure
# after any change to src/game/legacy_sources32.txt: re-run tools/gen_link_support.py (see memory/lessons.md)
```

## Principles
1. **The real game is the product.** Progress = how far `game_main` gets and what it draws itself.
2. **Translate the game's output, do not re-implement its renderers.** GIF/VIF1/VU1 -> GS backend -> GPU.
3. **Design for PC, Web (Emscripten/WASM), and Multiplayer:** portable C/C++ types, abstract `ControllerState`, simulation decoupled from platform I/O. (The 32-bit identity arena is a PC bring-up choice; Web/x64 portability is revisited after the game runs.)
4. **Validate against ground truth:** `ps2-decomp/ps2tr/` (`tools/difftest.py`), live `PCSX2-MCP`, `ps2-decomp/mods/debug_sandbox/`.
5. **Strict BYOD:** Never commit anything from `ps2gamefiles/` or `local/`.
