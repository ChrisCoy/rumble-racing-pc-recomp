# Development Workflow

## 1. Prerequisites

- **C++20 / C11 toolchain + CMake >= 3.24** (Ninja + `clang-cl` or MSVC on Windows)
- **Git with submodules** (`git submodule update --init --recursive`)
- **Your own legal copy** of *Rumble Racing* (USA, `SLUS_201.74`) placed in `ps2gamefiles/` (gitignored, never committed)
- *(Optional, for running `ps2-decomp` verification tools)* Python 3.11+ venv in `ps2-decomp/.venv` and `ps2dev` R5900 GCC configured in `ps2-decomp/config.toml`

## 2. Building the PC Port

```powershell
cmake -S . -B build -G Ninja
cmake --build build
ctest --test-dir build --output-on-failure
```

### 2.1 The real game (32-bit legacy build, current main path)

Since 2026-12-05 the main path is running the real game main loop natively (see `docs/ARCHITECTURE.md`):

```bash
cmake -S . -B build-32 -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-i686-llvm-mingw.cmake
cmake --build build-32 && ctest --test-dir build-32 --output-on-failure
# disc files: RR_DISC_DIR must be an absolute Windows path (from MSYS: "$(cygpath -m "$PWD")/ps2gamefiles/extracted")
```

PowerShell: `$env:RR_DISC_DIR = "<abs path>\ps2gamefiles\extracted"` (bash `VAR=x cmd` syntax does not work there).
`rr_legacy_exp --race/--view` are frozen debugging aids from the M3 bring-up, not the product.

### 2.2 Native tools build (x64)

Run the executable (pointing to your local extracted disc directory):

```powershell
.\build\rumble_racing_pc.exe --disc-dir .\ps2gamefiles\extracted
```

## 3. Using `ps2-decomp` Tools & Oracle

Read [`ps2-decomp/docs/TOOLS_OVERVIEW.md`](https://github.com/ChrisCoy/rumble-racing-ps2-decomp/blob/main/docs/TOOLS_OVERVIEW.md) for the complete decision matrix and CLI flags. Always run `ps2-decomp` tools with working directory `ps2-decomp/` and its `.venv`:

```powershell
# Setup venv (first time)
python -m venv ps2-decomp\.venv
.\ps2-decomp\.venv\Scripts\pip install -r ps2-decomp\requirements.txt

# Offline test suite (R5900/VU0/IPU interpreter + ABI invariants)
Push-Location ps2-decomp
.\.venv\Scripts\python tests\run_tests.py

# Single-function differential test against recorded retail states
.\.venv\Scripts\python tools\difftest.py replay 0012B190 --show 20

# Verify readability edits are binary-neutral
.\.venv\Scripts\python tools\readable.py verify --changed
Pop-Location
```

## 4. Three-MCP Debugging Stack

| MCP Server | Role in the New Architecture |
|---|---|
| **`ghydra`** (`GhydraMCP`, Ghidra 11.4.2 + EmotionEngine) | Static analysis of `SLUS_201.74`, cross-checking data tables, structs, VU1 microcode (`gVu1_code`), and IRX modules |
| **`pcsx2`** (`PCSX2-MCP`) | Live PS2 ground-truth oracle for EE/FPR/VU1/GS state, RAM diffs, and running `ps2-decomp/mods/debug_sandbox/` |
| **`rea`** (`rea-agents`, Frida + Ghidra 12.1.4 Windows PE) | Runtime instrumentation of the native PC executable (`build/rumble_racing_pc.exe`) via Frida (`tools/rea/frida/`), offline PE/ELF/IRX inspection, and evidence bundles |

## 5. Keeping the Submodule Clean

- Do **not** commit local paths (`ps2-decomp/config.toml`), `ps2-decomp/work/`, or `.venv/` inside the submodule.
- When updating `ps2-decomp` upstream, commit/push inside `ps2-decomp/` first, then commit the updated submodule pointer in the parent repo.
