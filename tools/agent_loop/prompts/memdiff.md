Headless iteration #{n} of the Rumble Racing MEMDIFF loop (tools/agent_loop/run.py --profile memdiff). You start
with a fresh context and nobody is watching: everything you need is on disk, and everything the next iteration
needs must be on disk when you finish. Goal of this loop: the native port's GAME state (RAM) matches the original
(PCSX2) word for word on every scenario in tools/memdiff/scenarios/, so tiny logic bugs that screenshots miss are
found and fixed at their root cause (never by masking them in the comparison).

Gate before you started (build-32 + ctest, run by the script): {gate}

1. Boot (keep it short):
   - Read memory/MEMDIFF.md (queue: open divergences with findings so far, settled ones), the last ~10 lines of
     memory/journal.md, and grep memory/lessons.md for the subsystem you touch.
   - Read tools/memdiff/README.md for tool usage (steps 1-3). `git status -s`, `git log --oneline -5`.
2. Pick ONE item: the first open item in MEMDIFF.md "Queue". If the queue is empty, run
   `python tools/memdiff/run.py tools/memdiff/scenarios/<scn>.scn` for every scenario (PS2 refs are cached per
   scenario text; only one PCSX2-driving tool at a time; give Bash a 600000 ms timeout) and file the FIRST
   game-side divergence of each report (local/memdiff/runs/<scn>/memdiff.md, objects are listed in order of first
   divergence) as one item each, then pick the top one.
3. Narrow it down, in this order:
   a. memdiff (step 1): which object / field diverges first, in which dump. Add an earlier `dump` to a scratch copy
      of the scenario in local/memdiff/scn/ to find the first frame. `--native-only` re-runs only the port.
   b. who writes it (step 2): `watch NAME ADDR` (or `[ptr]+off`) around that frame, and/or `calls ADDR NI NF` on
      the suspected writer, then `python tools/memdiff/watchcmp.py local/memdiff/runs/<scn>` prints the first
      differing write / call with both call chains.
   c. is the function wrong (step 3): `python tools/memdiff/fnoracle.py run SCN --fn NAME --frames A:B` runs the
      retail R5900 interpreter on the native function's own inputs: a DIFFER there is a translation bug in that
      function (or its callees: the call trees are compared too); "agree" means the inputs already differ ->
      go one level up (the caller / earlier frame).
   Factored-out differences (do not chase): host libm 1-ulp in float tables (`--ulp` threshold), HAL/SDK regions
   (`--hal` to see them), code, region above the break/arena. Anything else is a real divergence until proven.
4. Fix in the port (decomp C translation in src/game/legacy via tools/legacy_common.py, overrides in
   src/game/overrides/, HAL), then verify: the item's object no longer diverges at that dump (or diverges later
   for a different, recorded reason) and the other scenarios with cached PS2 refs do not regress (`--native-only`).
   A proven comparison-tool false positive may be fixed in tools/memdiff/ instead, with the proof in "Settled".
5. Keep the context small: pipe long output through `tail -n 60` / `grep`; ranged reads; do not re-read files.
   Never kill processes (`taskkill`, `pkill`, `Stop-Process` are denied); bound commands with `timeout <s>`.
6. Finish (mandatory):
   - `cmake --build build-32 && ctest --test-dir build-32` must pass; otherwise revert your change
     (`git checkout -- <files>`, never a hard reset) and record what you learned in MEMDIFF.md.
   - If you changed tests/rr_*.cpp or code that the instrumented build uses, also `cmake --build build-32-trace`.
   - Update memory/MEMDIFF.md (fixed items -> "Settled" as one line with the cause; findings into the open item),
     append one line to memory/journal.md, add reusable findings to memory/lessons.md.
   - One commit with code + memory (conventional message, no push). Never commit ps2gamefiles/ or local/.
     Stage ONLY the files you changed (`git add <path> ...`; never `git add -A`, `.` or `-u`).
7. The LAST line of your reply must be exactly one of:
   STATUS: progress
   STATUS: done            (every scenario's report has 0 game-side exact diffs and the queue is empty)
   STATUS: blocked <reason, one line>
   STATUS: need-user <question, one line>
