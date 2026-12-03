# REA Evidence Bundles (`game-recomp/rea/evidence/`)

Export persistent REA Evidence bundles and Unknown registries here across agent sessions:

```text
export_evidence_bundle(
  path="d:\\projetos\\rumble-racing-recomp\\game-recomp\\rea\\evidence\\<topic>.json",
  overwrite=true
)
```

Restore in a later session with:

```text
import_evidence_bundle(
  path="d:\\projetos\\rumble-racing-recomp\\game-recomp\\rea\\evidence\\<topic>.json"
)
```

Follow the DX-Ball / TH04 pattern from `https://rea.tools/`:
- Link conclusions in `PS2_PROJECT_STATE.md` to specific `ev_<sha256>` Evidence IDs and verified test oracles (`ps2x_tests.exe`, `PCSX2-MCP` A/B runs, Frida traces).
- Track unresolved subsystem/opcode/function hypotheses with `record_unknown` / `update_unknown` / `verify_unknown_resolution`.
