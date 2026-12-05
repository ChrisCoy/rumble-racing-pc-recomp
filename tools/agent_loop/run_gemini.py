#!/usr/bin/env python3
"""Gemini variant of run.py: same pipeline, one fresh Antigravity CLI (`agy -p`) session per iteration.

Reuses run.py for the gate, prompts (prompts/*.md), STATUS parsing, progress detection, ledger and stop
rules; only the agent call differs. Default model: gemini-4-neon-low (Gemini 4 Neon, low effort; the effort
is part of the model id, see `agy models`).

UNTESTED against a live agy session (written 2026-12-05 without quota). Things to check on the first run
(`--iters 1`, then look at local/agent_loop/gemini-<profile>/iter-NNN.json):
  - the JSON shape of `agy -p --output-format json` (parse_agy_result() tries several common keys and falls
    back to the raw text for the STATUS line; cost/tokens are recorded only if the JSON has them);
  - permissions: agy has no per-command allow/deny list on the command line. `--mode auto` approves tool
    calls, so the `git push` / `reset --hard` / `clean` denials of the Claude runner are NOT enforced here,
    only asked for in the prompt. Use `--mode accept-edits` if that is too loose (shell commands may then
    block waiting for approval in print mode).

Usage (from this repo's root):
  python tools/agent_loop/run_gemini.py --iters 1
  python tools/agent_loop/run_gemini.py --model gemini-4-neon-medium
  python tools/agent_loop/run_gemini.py --profile readable --repo D:/path/to/ps2-code-recomp-translation
  python tools/agent_loop/run_gemini.py --report
"""
from __future__ import annotations

import argparse
import datetime as dt
import json
import shutil
import subprocess
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import run  # noqa: E402  (shared gate/prompt/status/ledger helpers)

DEFAULT_MODEL = "gemini-4-neon-low"
SAFETY_NOTE = ("\n\nRunner safety rules (not enforced by the CLI, follow them): never run `git push`, "
               "`git reset --hard`, `git clean`, or delete files outside this repo.\n")


def parse_agy_result(raw: str) -> dict:
    """Normalize agy's JSON (shape unverified) to {text, cost, turns, tokens, session, models, is_error}."""
    out = {"text": raw or "", "cost": 0.0, "turns": None, "tokens": 0, "session": None, "models": [],
           "is_error": False}
    try:
        data = json.loads(raw)
    except Exception:
        # stream of JSON lines, or plain text: keep the raw text (STATUS is parsed from it)
        return out
    if isinstance(data, list):  # list of events/messages: use the last one that carries text
        data = next((d for d in reversed(data) if isinstance(d, dict) and any(
            k in d for k in ("result", "response", "text", "output"))), data[-1] if data else {})
    if not isinstance(data, dict):
        return out
    for k in ("result", "response", "text", "output", "content", "message"):
        v = data.get(k)
        if isinstance(v, str) and v.strip():
            out["text"] = v
            break
    out["is_error"] = bool(data.get("is_error") or data.get("error"))
    out["cost"] = data.get("total_cost_usd") or data.get("cost_usd") or data.get("cost") or 0.0
    out["turns"] = data.get("num_turns") or data.get("turns")
    out["session"] = data.get("session_id") or data.get("conversation_id") or data.get("conversationId")
    usage = data.get("usage") or data.get("stats") or {}
    if isinstance(usage, dict):
        out["tokens"] = sum(v for k, v in usage.items() if isinstance(v, (int, float)) and "token" in k.lower()
                            and "output" not in k.lower())
    model = data.get("model")
    out["models"] = [model] if isinstance(model, str) else list((data.get("modelUsage") or {}).keys())
    return out


def call_agy(prompt: str, a: argparse.Namespace, n: int, repo: Path, log_dir: Path) -> dict:
    cmd = [a.agy, "-p", prompt, "--model", a.model, "--output-format", "json",
           "--mode", a.mode, "--print-timeout", f"{a.iter_timeout * 60}s"]
    if a.effort:
        cmd += ["--effort", a.effort]
    t0 = time.time()
    try:
        p = subprocess.run(cmd, cwd=repo, capture_output=True, text=True, encoding="utf-8",
                           errors="replace", timeout=a.iter_timeout * 60 + 120)
        raw, err, rc = p.stdout, p.stderr, p.returncode
    except subprocess.TimeoutExpired as e:
        raw = e.stdout.decode(errors="replace") if isinstance(e.stdout, bytes) else (e.stdout or "")
        err, rc = f"timeout after {a.iter_timeout} min", 124
    (log_dir / f"iter-{n:03d}.json").write_text(raw or "", encoding="utf-8")
    if err.strip():
        (log_dir / f"iter-{n:03d}.stderr.txt").write_text(err, encoding="utf-8")
    res = parse_agy_result(raw)
    if rc != 0:
        res["is_error"] = True
        res["text"] += "\n" + err[-2000:]
    res["secs"] = round(time.time() - t0)
    return res


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--profile", choices=sorted(run.PROFILES), default="port")
    ap.add_argument("--repo")
    ap.add_argument("--iters", type=int, default=20)
    ap.add_argument("--iter-timeout", type=int, default=60, help="minutes per agy call (default 60)")
    ap.add_argument("--model", default=DEFAULT_MODEL, help=f"agy model id (default {DEFAULT_MODEL}; see `agy models`)")
    ap.add_argument("--effort", default="", help="extra --effort for agy (normally encoded in the model id)")
    ap.add_argument("--mode", default="auto", choices=["auto", "accept-edits", "plan"])
    ap.add_argument("--gate", action="append")
    ap.add_argument("--no-gate", action="store_true")
    ap.add_argument("--stop-file")
    ap.add_argument("--agy", default=shutil.which("agy") or "agy")
    ap.add_argument("--dry-run", action="store_true")
    ap.add_argument("--report", action="store_true")
    a = ap.parse_args()

    prof = run.PROFILES[a.profile]
    log_dir = run.ROOT / "local" / "agent_loop" / f"gemini-{a.profile}"
    log_dir.mkdir(parents=True, exist_ok=True)
    ledger = log_dir / "ledger.jsonl"
    if a.report:
        run.report(ledger)
        return 0

    repo = Path(a.repo or prof["repo"])
    repo = (repo if repo.is_absolute() else run.ROOT / repo).resolve()
    if not (repo / prof["needs"]).exists():
        print(f"[gemini] {repo} has no {prof['needs']}: wrong --repo for profile '{a.profile}'")
        return 2
    gate = [] if a.no_gate else (a.gate or prof["gate"])
    stop_file = Path(a.stop_file or prof["stop_file"])
    stop_file = stop_file if stop_file.is_absolute() else repo / stop_file
    fingerprint = run.head_sha if prof["progress"] == "commit" else run.tree_fingerprint

    print(f"[gemini] profile={a.profile}  MODEL={a.model}  EFFORT={a.effort or 'from model id'}  "
          f"mode={a.mode}  iters<={a.iters}")
    print(f"[gemini] repo={repo}  gate={'; '.join(gate) or 'none'}  stop-file={stop_file}")

    stale, red = 0, 0
    start_n = 1 + (sum(1 for _ in ledger.open(encoding="utf-8")) if ledger.exists() else 0)
    for n in range(start_n, start_n + a.iters):
        if stop_file.exists():
            print(f"[gemini] {stop_file} present: stopping (delete it to resume)")
            break
        ok, gate_summary = run.run_gate(gate, n, repo, log_dir) if gate else (True, "none (profile has no external gate)")
        mode = "step" if ok else "fix"
        red = 0 if ok else red + 1
        if red > 2:
            print("[gemini] gate still red after 2 fix iterations: stopping for a human")
            break
        template = run.PROMPTS / (prof["step"] if ok else prof["fix"])
        prompt = run.build_prompt(template, n=n, gate=gate_summary, stop_file=stop_file) + SAFETY_NOTE
        print(f"[gemini] {a.profile} #{n} {dt.datetime.now():%H:%M} gate={'ok' if ok else 'RED'} -> {mode} "
              f"(model={a.model})")
        if a.dry_run:
            print(prompt)
            break

        before = fingerprint(repo)
        res = call_agy(prompt, a, n, repo, log_dir)
        after = fingerprint(repo)
        status, detail = run.parse_status(res["text"])
        if res["is_error"] and status == "unknown":
            status, detail = "error", res["text"].strip()[-200:]
        row = {
            "ts": dt.datetime.now().isoformat(timespec="seconds"), "n": n, "profile": a.profile, "mode": mode,
            "status": status, "detail": detail, "model": a.model, "effort": a.effort or "model-id",
            "models_used": res["models"], "cost_usd": round(res["cost"] or 0, 4), "turns": res["turns"],
            "secs": res["secs"], "in_tokens": res["tokens"], "session": res["session"],
            "before": before[:12], "after": after[:12], "progressed": before != after, "agent": "agy",
        }
        with ledger.open("a", encoding="utf-8") as f:
            f.write(json.dumps(row) + "\n")
        print(f"[gemini] #{n} {status} {detail[:80]} | {row['secs']}s "
              f"{'progress' if row['progressed'] else 'NO change'} | ran on: {', '.join(res['models']) or a.model}")

        if status in ("done", "blocked", "need-user", "error"):
            print(f"[gemini] stopping: {status} {detail}")
            break
        stale = 0 if row["progressed"] else stale + 1
        if stale >= 2:
            print("[gemini] two iterations without progress: stopping")
            break
    run.report(ledger)
    return 0


if __name__ == "__main__":
    sys.exit(main())
