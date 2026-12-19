#!/usr/bin/env python3
"""memdiff step 3: verify one native function against the retail R5900 code on the exact same RAM, and compare the
call trees. Generalises tools/oracle_lockstep.py (which only hooks one physics callback) to any decomp function.

  1. capture: build-32-trace/rr_game.exe (cmake -DRR_LEGACY_TRACE=ON) runs a scenario with RR_ORACLE_FN; every
     outermost call of the function(s) in the frame window dumps RAM before/after, its arguments and its native
     callee tree (tests/rr_trace.cpp, sparse LCR3 dumps in local/memdiff/oracle/<run>/).
  2. check: each dump's "before" RAM + retail code sections go into ps2tr's R5900/VU0 interpreter, the original
     function runs with the same arguments, and
       * RAM: every word either side changed is compared (floats with a relative tolerance: EE rounds toward zero)
       * calls: the original's callee sequence (entries of functions the native build also instruments) vs the
         native one; the first differing call is where the two implementations part ways.

  fnoracle.py capture SCN --fn NAME[,NAME...] [--frames A:B] [--max N] [--mod sandbox]
  fnoracle.py check [DUMP_DIR | file.lcr ...] [--show 30]
  fnoracle.py inputs CAPTURE.lcr PS2_CALL_DUMP.bin   (native capture inputs vs PS2 RAM at the same call entry)
  fnoracle.py run SCN --fn NAME ...                 capture + check
  fnoracle.py calltrace SCN --frames A:B            native call tree per frame (RR_CALLTRACE) -> calltrace.txt

Limits: return values are not captured natively (RAM effects are compared); functions that touch hardware
(DMA/VIF/GS registers), the IOP or VU1 cannot run in the interpreter; arguments must all be 4-byte (no u64/u128).
"""
from __future__ import annotations

import argparse
import csv
import os
import re
import shutil
import struct
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO = HERE.parent.parent
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(REPO / "tools"))
sys.path.insert(0, str(REPO / "ps2-decomp"))

import symbols as sy  # noqa: E402

TRACE_EXE = REPO / "build-32-trace" / "rr_game.exe"
ELF = REPO / "ps2gamefiles" / "extracted" / "SLUS_201.74"
MAGIC3 = 0x3352434C
BASE, SIZE, PAGE = 0x00100000, 0x01F00000, 0x1000


# ---------------------------------------------------------------------------------------------------- signatures
def fn_row(name_or_addr: str) -> dict:
    rows = list(csv.DictReader(open(REPO / "ps2-decomp" / "symbols" / "function_map.csv", newline="")))
    key = name_or_addr.lower()
    for r in rows:
        if key in (r["readable"].lower(), r["original"].lower(), r["address"].lower(), "0x" + r["address"][2:].lower()):
            return r
    try:
        a = int(name_or_addr, 16)
        for r in rows:
            if int(r["address"], 16) == a:
                return r
    except ValueError:
        pass
    raise SystemExit(f"unknown function {name_or_addr}")


def signature(row: dict) -> tuple[int, int, str]:
    """(nf, np, ret kind v/i/f) from the decomp source definition."""
    from ps2tr.protos import kinds
    name = row["readable"] or row["original"]
    path = REPO / "ps2-decomp" / row["path"] if row.get("path") else None
    if path and path.exists():
        t = path.read_text(errors="replace")
        m = re.search(r"([\w\s\*]+?)\b" + re.escape(name) + r"\s*\(([^)]*)\)\s*\{", t)
        if m:
            k = kinds(m.group(2)) or []
            ret = m.group(1).split()[-1] if m.group(1).split() else "void"
            rk = "v" if ret == "void" and "*" not in m.group(1) else "f" if ret in ("f32", "float") else "i"
            return k.count("F"), k.count("I"), rk
    print(f"[fnoracle] no definition found for {name}: assuming 0 floats, 4 ints", flush=True)
    return 0, 4, "i"


# ---------------------------------------------------------------------------------------------------- dumps
def read_lcr(path: Path):
    with open(path, "rb") as f:
        hdr = list(struct.unpack("<16I", f.read(64)))
        assert hdr[0] == MAGIC3, f"not an LCR3 dump: {path}"
        before = bytearray(SIZE)
        n = struct.unpack("<I", f.read(4))[0]
        for _ in range(n):
            p = struct.unpack("<I", f.read(4))[0]
            before[p * PAGE:(p + 1) * PAGE] = f.read(PAGE)
        after = bytearray(before)
        n = struct.unpack("<I", f.read(4))[0]
        for _ in range(n):
            p = struct.unpack("<I", f.read(4))[0]
            after[p * PAGE:(p + 1) * PAGE] = f.read(PAGE)
    return hdr, normalize_host_ptrs(before), normalize_host_ptrs(after)


def normalize_host_ptrs(buf: bytearray) -> bytes:
    """Native function-pointer words in game RAM hold host (x86) addresses of the trace build; the retail interpreter
    would jump into the void (seen: car_update_physics_tick -> 'read of unmapped address 02137B70'). Map each one to
    the PS2 address of the same-named function, as memdiff.py does for the RAM dumps."""
    import numpy as np
    m = sy.host_to_ps2(str(TRACE_EXE))
    if not m:
        return bytes(buf)
    w = np.frombuffer(bytes(buf), dtype="<u4").copy()
    keys = np.array(sorted(m), dtype=np.uint32)
    vals = np.array([m[int(k)] for k in keys], dtype=np.uint32)
    cand = np.nonzero((w >= keys[0]) & (w <= keys[-1]))[0]
    if len(cand):
        pos = np.clip(np.searchsorted(keys, w[cand]), 0, len(keys) - 1)
        hit = keys[pos] == w[cand]
        w[cand[hit]] = vals[pos[hit]]
    return w.tobytes()


def native_calls(path: Path) -> list[tuple[int, int]]:
    """Native callee tree; host-only helpers (no PS2 address) are dropped and depths recomputed over the rest."""
    out, stack = [], []
    c = path.with_suffix(".calls")
    if c.exists():
        for ln in c.read_text().splitlines():
            d, a = ln.split()
            d, a = int(d), int(a, 16)
            if not a:
                continue
            while stack and stack[-1] >= d:
                stack.pop()
            out.append((len(stack) + 1, a))
            stack.append(d)
    return out


def instrumented_set() -> set[int]:
    """PS2 addresses of functions the native build compiles (and therefore instruments): the registered table minus
    generated stubs."""
    gen = REPO / "src" / "game" / "generated32"
    stubs = set(re.findall(r"rr_u64 (\w+)\(void\)", (gen / "legacy_stubs.c").read_text()))
    out = set()
    for a, n in re.findall(r"rr_fn_register_ps2\(0x([0-9A-Fa-f]+)u, \(void \*\)(\w+)\)", (gen / "legacy_fntable.c").read_text()):
        if n not in stubs:
            out.add(int(a, 16))
    return out


# ---------------------------------------------------------------------------------------------------- check
def text_end() -> int:
    """End of the retail .text. SLUS_201.74 has ONE exec PROGBITS section 0x00100000-0x001EEF80 that also holds
    .rodata/.data, so ol.make_machine's ELF load overwrote the captured runtime .data (mutated globals) with the ELF's
    initial values and ol.compare skipped every .data write (memdiff #10: car_engine_update 'retail' reset the
    engine to its initial rpm table)."""
    global _TEXT_END
    if _TEXT_END is None:
        from ps2tr import binary
        _TEXT_END = (max(f.end for f in binary.functions().values()) + 0xF) & ~0xF
    return _TEXT_END


_TEXT_END: int | None = None


def interp_run(hdr, before: bytes, elf: bytes, keep: set[int]):
    import oracle_lockstep as ol
    m, ram, sp = ol.make_machine(hdr, before, elf)
    # pointer args into the HOST stack (native caller's locals, e.g. ai_find_nearest_cars' out-params 0x07F7FDxx,
    # phys_body_add_force's vector) are outside the 32 MB arena -> the interpreter faulted ("write to unmapped
    # address"). Redirect each to a zeroed 0x40-byte scratch slot in [sp, sp+0x100) (compare() skips that window):
    # out-params then run and everything else is compared; IN-params read zeros there, so a DIFFER of such a call
    # is only meaningful if the pointee is pure output (memdiff #132).
    for i in range(hdr[12]):
        v = hdr[6 + i]
        if 0x02000000 <= v < 0x10000000:
            print(f"   note: a{i} = host-stack ptr {v:08X} -> scratch {sp + 0x40 * i:08X} (zeroed, not compared)")
            m.w32(4 + i, sp + 0x40 * i + (v & 0xF))
    # put the captured .data back (the native arena holds host data over .text, so only above text_end; pages the
    # sparse capture left out were all zero natively -> keep the ELF bytes there)
    lo, hi = text_end(), max(a + len(d) for a, d in ol.exec_sections(elf))
    for pa in range(lo & ~(PAGE - 1), hi, PAGE):
        o = pa - BASE
        if any(before[o:o + PAGE]):
            s = max(pa, lo)
            e = min(pa + PAGE, hi)
            ram[s:e] = before[s - BASE:e - BASE]
    calls: list[tuple[int, int]] = []
    stack: list[int] = []

    def mk(addr):
        def hook(mm):
            cur = mm.r(29) & 0xFFFFFFFF
            while stack and stack[-1] <= cur:
                stack.pop()
            calls.append((len(stack), addr))     # stack[0] = the checked function itself
            stack.append(cur)
        return hook
    root_sp = sp
    stack.append(root_sp + 1)            # depth 1 = direct children of the checked function
    for a in keep:
        if a != hdr[1]:
            m.hooks[a] = mk(a)
    m.call(hdr[1], max_insns=50_000_000)
    return bytes(ram[BASE:BASE + SIZE]), calls, sp


def compare_calls(orig: list[tuple[int, int]], nat: list[tuple[int, int]], keep: set[int]) -> str | None:
    o = [(d, a) for d, a in orig if a in keep]
    n = [(d, a) for d, a in nat if a in keep]
    for i, (x, y) in enumerate(zip(o, n)):
        if x != y:
            ctx = lambda L: " | ".join(f"{'.' * (d - 1)}{sy.ps2_function_at(a)}" for d, a in L[max(0, i - 3):i + 3])
            return (f"call #{i}: retail {'.' * (x[0] - 1)}{sy.ps2_function_at(x[1])} vs native "
                    f"{'.' * (y[0] - 1)}{sy.ps2_function_at(y[1])}\n      retail: {ctx(o)}\n      native: {ctx(n)}")
    if len(o) != len(n):
        longer, who = (o, "retail") if len(o) > len(n) else (n, "native")
        d, a = longer[min(len(o), len(n))]
        return f"{who} makes {abs(len(o) - len(n))} more call(s), first extra #{min(len(o), len(n))}: {sy.ps2_function_at(a)}"
    return None


def check(paths: list[Path], show: int, tol: float) -> int:
    import oracle_lockstep as ol
    elf = ELF.read_bytes()
    keep = instrumented_set()
    worst = 0
    for p in paths:
        hdr, before, after = read_lcr(p)
        try:
            ref, calls, sp = interp_run(hdr, before, elf, keep)
        except Exception as e:  # noqa: BLE001
            print(f"== {p.name}: interpreter failed: {e}")
            worst = max(worst, 2)
            continue
        bad = ol.compare(hdr, before, ref, after, elf, tol, show, sp, ref_name="retail", got_name="native",
                         skip=(0x00100000, text_end()))
        cd = compare_calls(calls, native_calls(p), keep)
        print(f"   calls: {len([c for c in calls if c[1] in keep])} retail / {len(native_calls(p))} native"
              + (f" -> DIFFER: {cd}" if cd else " -> same sequence"))
        worst = max(worst, 1 if (bad or cd) else 0)
    return worst


# ---------------------------------------------------------------------------------------------------- capture
def run_native(scn: str, env_extra: dict, out: Path, mod: str | None, timeout: float) -> int:
    if not TRACE_EXE.exists():
        raise SystemExit(f"{TRACE_EXE} missing: cmake -S . -B build-32-trace -G Ninja "
                         f"-DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-i686-llvm-mingw.cmake -DRR_LEGACY_TRACE=ON && "
                         f"cmake --build build-32-trace --target rr_game")
    out.mkdir(parents=True, exist_ok=True)
    env = dict(os.environ)
    hdrs = {}
    for ln in Path(scn).read_text().splitlines():
        if ln.startswith("#!"):
            t = ln[2:].split()
            if t:
                hdrs[t[0]] = t[1:]
    env.update({"RR_DISC_DIR": str(REPO / "ps2gamefiles" / "extracted"),
                "RR_MC_DIR": str(REPO / hdrs["memcard"][0]) if "memcard" in hdrs else str(REPO / "local" / "memcard_empty"),
                "RR_STUB_QUIET": "1", "RR_GAME_SECONDS": str(int(timeout)), "RR_NO_AUDIO": "1",
                "RR_DETERMINISTIC": "1",
                "RR_SCENARIO": str(Path(scn).resolve()), "RR_PARITY_OUT": str(out / "scn")})
    # Same determinism headers as run.py native() (memdiff #139: without rand-seeds the race_ai captures came from a
    # different race than the memdiff run, so `inputs` vs PS2 calldumps compared unrelated states).
    if "field-phase" in hdrs:
        env["RR_DET_FIELD_PHASE"] = (hdrs["field-phase"] or ["1"])[0]
    if "rand-seeds" in hdrs:
        env["RR_DET_RAND_SEEDS"] = (hdrs["rand-seeds"] or [""])[0]
    if "music-lag" in hdrs:
        env["RR_DET_MUSIC_LAG"] = (hdrs["music-lag"] or ["0"])[0]
    mods = mod or (",".join(hdrs["mod"]) if "mod" in hdrs else None)
    if mods:
        env["RR_MOD"] = mods
    if mods and "ai_driver" in mods:
        # The interpreter runs the UNPATCHED retail ELF: the ai_driver RAM stub (jal at 0x17B0D8 -> human-car AI pass)
        # is absent, so race_update_cars (and its callers) show an extra native path_lookahead/steering/throttle_steer
        # and human-car words (car 0x952E00, its AI/body ~0xF95000..0xF98000, 0x10DC...) as DIFFER. Not a port bug.
        print("[fnoracle] WARNING: mod ai_driver - functions that reach ai_update_car_throttle_steer via 0x17B0D8 "
              "(race_update_cars and up) differ on the human car by construction; judge only CPU-car words", flush=True)
    env.update(env_extra)
    with open(out / "stderr.log", "w") as log:
        rc = subprocess.run([str(TRACE_EXE)], env=env, stdout=log, stderr=subprocess.STDOUT, cwd=str(REPO),
                            timeout=timeout + 60).returncode
    print(f"[fnoracle] native trace run rc={rc} -> {out}", flush=True)
    return rc


def cmd_capture(a) -> Path:
    rows = [fn_row(n) for n in a.fn.split(",")]
    sigs = [signature(r) for r in rows]
    out = Path(a.out) if a.out else REPO / "local" / "memdiff" / "oracle" / Path(a.scenario).stem
    if out.exists() and not a.keep:
        shutil.rmtree(out)
    env = {"RR_ORACLE_FN": ",".join(r["address"][2:] for r in rows),
           "RR_ORACLE_SIG": ",".join(f"{nf}:{np}" for nf, np, _ in sigs),
           "RR_ORACLE_FRAMES": a.frames, "RR_ORACLE_MAX": str(a.max), "RR_ORACLE_DIR": str(out)}
    for r, (nf, np, rk) in zip(rows, sigs):
        print(f"[fnoracle] {r['readable'] or r['original']} @{r['address']} sig {nf}F {np}I ret {rk}", flush=True)
    run_native(a.scenario, env, out, a.mod, a.timeout)
    n = len(list(out.glob("*.lcr")))
    print(f"[fnoracle] {n} call dump(s) in {out}", flush=True)
    return out


def cmd_check(a) -> int:
    paths: list[Path] = []
    for x in a.paths or [str(REPO / "local" / "memdiff" / "oracle")]:
        p = Path(x)
        paths += sorted(p.rglob("*.lcr")) if p.is_dir() else [p]
    return check(paths, a.show, a.tol)


def lcr_before_pages(path: Path) -> list[int]:
    with open(path, "rb") as f:
        f.read(64)
        pages = []
        for _ in range(struct.unpack("<I", f.read(4))[0]):
            pages.append(struct.unpack("<I", f.read(4))[0])
            f.seek(PAGE, 1)
    return pages


def cmd_inputs(a) -> int:
    """Native capture inputs (RAM at the function entry, the pages the call touched) vs a PS2 RAM dump taken at the
    entry of the same call (ps2_run.py `calls` + RR_PS2_CALL_DUMP=N -> runs/<scn>/ps2/calldumps/<fn>_<k>.bin).
    When `check` says the function agrees on native inputs but its result differs from PS2, this names the input
    words that differ. Same classification as memdiff.py (code/stack/hal masked, `--ulp` float tolerance)."""
    import numpy as np
    import memdiff as md
    hdr, before, _ = read_lcr(Path(a.lcr))
    base = BASE                    # LCR RAM and the PS2 call dump both start at BASE
    ps2 = np.fromfile(a.dump, dtype="<u4")
    nat = np.frombuffer(before, dtype="<u4")[:len(ps2)].copy()
    ps2 = ps2[:len(nat)]
    keep = np.zeros(len(ps2), dtype=bool)
    for p in lcr_before_pages(Path(a.lcr)):
        lo = max(0, (p * PAGE) >> 2)
        hi = min(len(ps2), ((p + 1) * PAGE) >> 2)
        if hi > lo:
            keep[lo:hi] = True
    nat[~keep] = ps2[~keep]
    res = md.diff_pair(ps2, nat, base, ulp=a.ulp)
    print(f"[inputs] {a.lcr} frame={hdr[2] if len(hdr) > 2 else '?'} vs {a.dump}: {int(keep.sum())} words in "
          f"captured pages, exact {res['exact']} ulp {res['ulp']}")
    shown = 0
    for o in md.summarize(res).values():
        if a.exact_only and not o["exact"]:
            continue
        print(f"  {o['region']:6} {o.get('owner', ''):4} {o['object'][:48]:48} exact={o['exact']:6} ulp={o['ulp']:5}  "
              f"{md.fmt_sample(o['first']['sample'][:3])}")
        shown += 1
        if shown >= a.show:
            break
    return 1 if res["exact"] else 0


def cmd_calltrace(a) -> int:
    out = Path(a.out) if a.out else REPO / "local" / "memdiff" / "calltrace" / Path(a.scenario).stem
    run_native(a.scenario, {"RR_CALLTRACE": a.frames, "RR_CALLTRACE_OUT": str(out / "calltrace.txt")}, out, a.mod,
               a.timeout)
    # symbolised, indented copy
    src = out / "calltrace.txt"
    if src.exists():
        with open(out / "calltrace_named.txt", "w") as f:
            for ln in src.read_text().splitlines():
                if ln.startswith("F "):
                    f.write(f"== frame {ln[2:]}\n")
                    continue
                d, ad = ln.split()
                f.write("  " * (int(d) - 1) + sy.ps2_function_at(int(ad, 16)) + "\n")
        print(f"[fnoracle] {out / 'calltrace_named.txt'}")
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    for name in ("capture", "run", "calltrace"):
        p = sub.add_parser(name)
        p.add_argument("scenario")
        if name != "calltrace":
            p.add_argument("--fn", required=True)
            p.add_argument("--max", type=int, default=4)
            p.add_argument("--keep", action="store_true")
        p.add_argument("--frames", default="1:999999")
        p.add_argument("--mod")
        p.add_argument("--out")
        p.add_argument("--timeout", type=float, default=300)
        p.add_argument("--show", type=int, default=30)
        p.add_argument("--tol", type=float, default=1e-5)
    p = sub.add_parser("check")
    p.add_argument("paths", nargs="*")
    p.add_argument("--show", type=int, default=30)
    p.add_argument("--tol", type=float, default=1e-5)
    p = sub.add_parser("inputs")
    p.add_argument("lcr")
    p.add_argument("dump")
    p.add_argument("--ulp", type=int, default=16)
    p.add_argument("--show", type=int, default=60)
    p.add_argument("--exact-only", action="store_true")
    a = ap.parse_args()
    if a.cmd == "inputs":
        return cmd_inputs(a)
    if a.cmd == "capture":
        cmd_capture(a)
        return 0
    if a.cmd == "run":
        out = cmd_capture(a)
        return check(sorted(out.glob("*.lcr")), a.show, a.tol)
    if a.cmd == "check":
        return cmd_check(a)
    return cmd_calltrace(a)


if __name__ == "__main__":
    sys.exit(main())
