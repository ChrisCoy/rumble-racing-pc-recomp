Headless iteration #{n} of the Rumble Racing MEMDIFF loop (tools/agent_loop/run.py --profile memdiff). You start
with a fresh context and nobody is watching: everything you need is on disk, and everything the next iteration
needs must be on disk when you finish. Goal of this loop: the native port BEHAVES like the original (PCSX2) and its
GAME state matches it, on every scenario in tools/memdiff/scenarios/, so logic bugs that screenshots miss are found
and fixed at their root cause (never by masking them in the comparison).

Gate before you started (build-32 + ctest, run by the script): {gate}
Deadline: {deadline}. The runner kills this session then (whole process tree, nothing is committed). Be finished with
step 6 (build, ctest, memory, commit) 8 minutes before it; never start a command that cannot end before it.
{prev}

0. What counts as progress (read this first; iterations #92-#111 produced 19 "explained one more word" commits and
   no fix):
   - A FIX in the port, or a proven narrowing of a LOGIC divergence (first frame / first function), is progress.
   - Explaining one more stale-stack or load-timing word is NOT, unless it also extends the classifier so the whole
     family stops showing up in every scenario (tools/memdiff/stale_rules.txt, timing_words.txt, clock_words.txt,
     with the proof). Never write a Settled line for a word the report already classes stale / timing / hal / clock.
1. Boot (keep it short):
   - Read memory/MEMDIFF.md (queue + settled), the last ~10 lines of memory/journal.md, and grep memory/lessons.md
     for the subsystem you touch. `git status -s`, `git log --oneline -5`.
   - Read tools/memdiff/README.md only for the tool you are about to use (grep its section).
2. Pick ONE item, in this priority order:
   a. the first open item in MEMDIFF.md "Queue";
   b. if the queue is empty: re-run the scenarios with cached PS2 refs (`--native-only`) and file, per scenario, the
      FIRST divergence of its memdiff.md in this order: "Behaviour" section (shifted timeline step, car trajectory
      gap > 0.01, moved heap block) before any word diff; then the first game-class object.
   Inside an item always chase the EARLIEST behaviour divergence: a car gap that starts at frame F is caused at or
   before F; a heap block that moved at dump D makes every word of it after D a consequence (do not explain those).
3. Narrow it down, in this order:
   a. memdiff.md "Behaviour" (trajcmp.py: `python tools/memdiff/trajcmp.py RUN --around F` prints both car traces),
      then the object list (game class, first-divergence order). Add an earlier `dump` to a scratch copy of the
      scenario in local/memdiff/scn/ to find the first frame; `--native-only` re-runs only the port.
   b. who writes it: `watch NAME ADDR` (or `[ptr]+off`) around that frame and/or `calls ADDR NI NF`, then
      `python tools/memdiff/watchcmp.py local/memdiff/runs/<scn>` (first differing write / call, both call chains).
   c. is the function wrong: `python tools/memdiff/fnoracle.py run SCN --fn NAME --frames A:B` (DIFFER = translation
      bug in that function or its callees; "agree" = the inputs already differ -> one level up). If it reports
      "0 call dump(s)" the function was not called in that range: do not re-run it with other frames blindly, find the
      caller first (calltrace).
   Classes in the report: game (bug candidates) / stale (settled stale-stack families, tools/memdiff/stale_rules.txt)
   / timing (CDVD stream / IOP phase words, timing_words.txt) / hal / clock. Only game words are candidates. When you
   prove a NEW stale-stack or timing family, add an object-type rule (`vt` / `size`, README "Stale rules") or a
   timing word with the proof, instead of one Settled line per object. Native dumps are tied to the exe that made
   them (host pointers): after any rebuild re-run `--native-only` before reading a report.
4. Time budget: a scratch scenario that needs a NEW PS2 capture of a race costs 5-15 min of PCSX2 (real time);
   plan at most one per iteration, run it in the foreground with `timeout 900`, and only when native-only tools
   (dumps you already have, `--native-only` watches / calltrace / fnoracle, the cached PS2 rrec) cannot answer the
   question. Never `timeout` above 900 s and never background a PCSX2 run and then wait on it.
5. Fix in the port (decomp C translation in src/game/legacy via tools/legacy_common.py, overrides in
   src/game/overrides/, HAL), then verify: the item's divergence is gone at that frame / dump (or moved later for a
   different, recorded reason) and the other scenarios with cached PS2 refs do not regress (`--native-only`).
   A proven comparison-tool false positive may be fixed in tools/memdiff/ instead, with the proof in "Settled".
   Keep the context small: pipe long output through `tail -n 60` / `grep`; ranged reads; do not re-read files.
   Never kill processes (`taskkill`, `pkill`, `Stop-Process` are denied); bound commands with `timeout <s>`.
6. Finish (mandatory, before the deadline above):
   - `cmake --build build-32 && ctest --test-dir build-32` must pass; otherwise revert your change
     (`git checkout -- <files>`, never a hard reset) and record what you learned in MEMDIFF.md.
   - If you changed tests/rr_*.cpp or code that the instrumented build uses, also `cmake --build build-32-trace`.
   - Update memory/MEMDIFF.md (fixed items -> "Settled" as one line with the cause; findings into the open item; an
     unfinished narrowing = the exact next command for the next iteration), append one line to memory/journal.md,
     add reusable findings to memory/lessons.md.
   - One commit with code + memory (conventional message, no push). Never commit ps2gamefiles/ or local/.
     Stage ONLY the files you changed (`git add <path> ...`; never `git add -A`, `.` or `-u`).
7. The LAST line of your reply must be exactly one of:
   STATUS: progress
   STATUS: done            (every scenario's report has no behaviour divergence, 0 game-class exact diffs, and the
                            queue is empty)
   STATUS: blocked <reason, one line>
   STATUS: need-user <question, one line>
