# REA Project Integration (`rumble-racing-recomp`)

Project-local REA CLI wrapper, Frida instrumentation scripts, and evidence bundle directory for the **Rumble Racing (`SLUS_201.74`) native PC port**.

## Tool Division (`rea` + `ghydra` + `pcsx2`)

| Layer / Target | Tool | Notes |
|---|---|---|
| Verified PS2 C source & R5900/VU0/IPU offline oracle | `ps2-decomp/` (`ps2tr/`, `tools/difftest.py`) | Primary reference for game logic and bit-exact verification |
| Original MIPS R5900 ELF (`SLUS_201.74`) static analysis | `ghydra` (`GhydraMCP`) | `D:\programas\ghidra_11.4.2_PUBLIC` + `ghidra-emotionengine-reloaded` (`r5900:LE:32:default`) |
| Live PS2 hardware / EE / VU1 / IOP ground truth | `pcsx2` (`PCSX2-MCP`) | DebugServer port `21512` |
| Live `rumble_racing_pc.exe` instrumentation (Windows x64) | `rea` (`Frida` tools) | `start_frida_session` / `load_frida_script` / `instrument_with_frida` |
| Offline ELF / `.IRX` / PE inspection | `rea` (`inspect_pe_imports`, `inspect_binary_hardening`, `inspect_byte_entropy`, `inspect_with_objdump`) | Note: `inspect_binary_layout` requires Linux x64 |
| Native PC PE static analysis | `rea` (`Ghidra 12.1.4` provider) | `D:\programas\ghidra_12.1.4_PUBLIC` + `D:\programas\jdk-21` |
| Evidence bundles & Unknown ledger | `rea` (`export_evidence_bundle`, `record_unknown`, `verify_reconstruction`) | Saved under `tools/rea/evidence/` |

## CLI Wrapper (`tools/rea/rea.ps1`)

```powershell
.\tools\rea\rea.ps1 doctor --client antigravity --provider ghidra --json
.\tools\rea\rea.ps1 inspect-byte-entropy slus --json
.\tools\rea\rea.ps1 inspect-pe-imports pc --json
```
