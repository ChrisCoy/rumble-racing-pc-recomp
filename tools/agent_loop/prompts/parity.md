Headless iteration #{n} of the Rumble Racing PARITY loop (tools/agent_loop/run.py --profile parity). You start
with a fresh context and nobody is watching: everything you need is on disk, and everything the next iteration
needs must be on disk when you finish. Goal of this loop: the native port looks, sounds and times like the original
(PCSX2) on every scenario in tools/parity/scenarios/. Each mismatch is investigated to its root cause and fixed in
the port (never by loosening the comparison to hide it).

Gate before you started (build-32 + ctest, run by the script): {gate}

1. Boot (keep it short):
   - Read memory/PARITY.md (the parity work queue: scenarios, open mismatches with findings so far, settled ones),
     the last ~10 lines of memory/journal.md, and memory/lessons.md (grep it for the subsystem you touch).
   - Read tools/parity/README.md only if you need tool usage. `git status -s` and `git log --oneline -5`.
2. Pick ONE item: the first open item in PARITY.md "Queue" (top = highest priority). If the queue is empty, run
   `python tools/parity/run.py --all` and file every mismatch it reports into the queue first (one item each, with
   scenario, shot/segment and numbers), then pick the top one.
3. Reproduce: `python tools/parity/run.py <scenario> [--only video|audio]`. The PS2 reference is cached under
   local/parity/ref/<scenario>/ and re-recorded automatically when the .scn text changes; the native side always
   re-runs. Look at local/parity/runs/<scenario>/report.json and the PNGs in cmp_video/ (native | PS2 | diff) or
   cmp_audio/ (spectrogram native top / PS2 bottom) with the Read tool. Use `--native-only` / `--compare-only` to
   skip PCSX2 while iterating on a fix. The PS2 video pass steps ~20 frames/s, so a 3000-frame scenario needs
   ~3 min; give the Bash call a 600000 ms timeout and keep scenarios under ~6000 frames (split longer ones). For a closer look write a scratch scenario in local/parity/scratch/
   (same DSL, `burst` around the frame of interest) and run it with ps2_run.py / native_run.py directly.
4. Investigate to the root cause. Tools:
   - Readable decomp: ps2-decomp/src/ (game/engine/sdk); symbols/function_map.csv for names.
   - Native: overrides in src/game/overrides/, GS backend src/engine/gs/, platform src/platform/, audio
     src/platform/miniaudio/ + the IOP/SPU replacements. Temporary traces (fprintf under an env var) are fine
     while investigating but must be removed before you commit.
   - PS2 live: mcp__pcsx2 (read memory/registers; set breakpoints ONLY while paused; never send pause or set
     breakpoints while the EE runs). Never run two PCSX2-driving scripts at once (run.py, ps2_run.py, MCP probes):
     finish one before starting the next.
   - Oracle: ps2-decomp/tools/difftest.py for single functions.
   If the root cause needs more than one sitting, write the findings (addresses, values, hypotheses ruled out)
   into the item in PARITY.md so the next iteration continues from there instead of starting over.
5. Fix in the port, then verify: re-run the scenario; the item's metric must pass (video SSIM >= threshold, timing
   within tolerance, audio flags gone) and no other scenario item that was ok may regress (run the other scenarios
   with `--native-only` if their refs are cached). A comparison-tool bug (wrong crop, misaligned marks, a
   false positive you can prove with images/numbers) may be fixed in tools/parity/ instead, with the proof
   written into PARITY.md "Settled".
   New scenarios: when an area has no coverage (race, FMV, pause menu, results...), adding a scenario with header
   directives (`#! passes video audio`, `#! memcard local/parity/memcard`) counts as one increment.
6. Keep the context small: pipe long output through `tail -n 60` / `grep`; ranged reads; do not re-read files.
   Never kill processes (`taskkill`, `pkill`, `Stop-Process` are denied); bound commands with `timeout <s>`.
7. Finish (mandatory):
   - `cmake --build build-32 && ctest --test-dir build-32` must pass; otherwise revert your change
     (`git checkout -- <files>`, never a hard reset) and record what you learned in PARITY.md.
   - Update memory/PARITY.md (move fixed items to "Settled" with the commit-worthy one-line cause; update metrics in
     the scenario table), append one line to memory/journal.md, add reusable findings to memory/lessons.md.
   - One commit with code + memory (conventional message, no push). Never commit ps2gamefiles/ or local/.
     Stage ONLY the files you changed (`git add <path> ...`; never `git add -A`, `.` or `-u`).
8. The LAST line of your reply must be exactly one of:
   STATUS: progress
   STATUS: done            (run.py --all is clean and the queue is empty)
   STATUS: blocked <reason, one line>
   STATUS: need-user <question, one line>   (e.g. a visual judgement the metrics cannot make, PCSX2 not starting)
