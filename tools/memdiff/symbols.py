"""Address -> name for EE RAM words: static data symbols, newlib/game-heap blocks, region map, host code pointers.

Sources (no PCSX2, no build needed except the optional host symbol table):
  * src/game/generated32/legacy_absyms.s  every D_XXXXXXXX the native build references (address only)
  * ps2-decomp/symbols/data_map.csv        readable data names
  * ps2-decomp/src/**/*.c                  `extern T name; /* D_XXXXXXXX */` comments and D_ uses (readable aliases)
  * ps2-decomp/symbols/function_map.csv    PS2 function address <-> readable name
  * llvm-nm build-32/rr_game.exe           host function address -> name (normalises native function pointers)
"""
from __future__ import annotations

import bisect
import csv
import json
import os
import re
import subprocess
from functools import lru_cache
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent.parent
GP = 0x001F16F0
RAM_BASE, RAM_END = 0x00100000, 0x02000000

# Retail SLUS_201.74 layout (crt0 _start.c, function_map.csv): code up to fx_wave_sys_shutdown, data, bss.
CODE_END = 0x001D7C00
DATA_END = 0x001EEF80
BSS_END = 0x0024B010
STACK_BASE = 0x01FF0000      # 64 KB main-thread stack (SetupThread stack -1) on the PS2
MOD_BASE = 0x01F40000        # debug sandbox overlay (ps2-decomp/mods/debug_sandbox, PS2 side only)

CACHE = REPO / "local" / "memdiff" / "cache"


def _resolve_d(a: int) -> int:
    """D_0000XXXX / D_FFFFXXXX are $gp-relative aliases (gen_link_support.resolve_addr)."""
    if a >= 0xFFFF0000:
        return (GP + a - 0x100000000) & 0xFFFFFFFF
    if a < 0x10000:
        return (GP + (a - 0x10000 if a >= 0x8000 else a)) & 0xFFFFFFFF
    if a < 0x100000:
        return GP + a
    return a


@lru_cache(maxsize=None)
def data_symbols() -> tuple[list[int], list[str]]:
    """Sorted (addresses, names) of static data symbols; readable names win over D_ names."""
    CACHE.mkdir(parents=True, exist_ok=True)
    src = REPO / "ps2-decomp" / "src"
    cache = CACHE / "data_symbols.json"
    stamp = max((p.stat().st_mtime for p in (REPO / "ps2-decomp" / "symbols" / "data_map.csv",
                                             REPO / "src" / "game" / "generated32" / "legacy_absyms.s") if p.exists()),
                default=0)
    if cache.exists() and cache.stat().st_mtime >= stamp:
        d = json.loads(cache.read_text())
        return d["a"], d["n"]
    names: dict[int, str] = {}
    prio: dict[int, int] = {}

    def put(addr: int, name: str, p: int):
        if not (RAM_BASE <= addr < RAM_END):
            return
        if p >= prio.get(addr, -1):
            names[addr], prio[addr] = name, p
    absyms = REPO / "src" / "game" / "generated32" / "legacy_absyms.s"
    if absyms.exists():
        for m in re.finditer(r"\.set _?(\w+), 0x([0-9A-Fa-f]+)", absyms.read_text()):
            put(int(m.group(2), 16), m.group(1), 0)
    ext = re.compile(r"\b([A-Za-z_]\w*)\s*(?:\[[^\]]*\])*\s*;\s*/\*\s*(?:D_|=?\s*)([0-9A-Fa-f]{8})\b")
    for p in src.rglob("*.c"):
        try:
            t = p.read_text(errors="replace")
        except OSError:
            continue
        for m in ext.finditer(t):
            nm = m.group(1)
            if not nm.startswith("D_"):
                put(_resolve_d(int(m.group(2), 16)), nm, 1)
    dm = REPO / "ps2-decomp" / "symbols" / "data_map.csv"
    if dm.exists():
        for row in csv.DictReader(open(dm, newline="")):
            if row.get("readable"):
                put(_resolve_d(int(row["address"], 16)), row["readable"], 2)
    a = sorted(names)
    n = [names[x] for x in a]
    cache.write_text(json.dumps({"a": a, "n": n}))
    return a, n


@lru_cache(maxsize=None)
def ps2_functions() -> dict[str, int]:
    out = {}
    for row in csv.DictReader(open(REPO / "ps2-decomp" / "symbols" / "function_map.csv", newline="")):
        a = int(row["address"], 16)
        for k in (row.get("readable"), row.get("original"), row.get("ghidra_name")):
            if k:
                out.setdefault(k, a)
    return out


@lru_cache(maxsize=None)
def ps2_function_names() -> tuple[list[int], list[str], list[int]]:
    rows = []
    for row in csv.DictReader(open(REPO / "ps2-decomp" / "symbols" / "function_map.csv", newline="")):
        rows.append((int(row["address"], 16), row.get("readable") or row["original"], int(row["size"] or 4)))
    rows.sort()
    return [r[0] for r in rows], [r[1] for r in rows], [r[2] for r in rows]


def ps2_function_at(addr: int) -> str:
    a, n, s = ps2_function_names()
    i = bisect.bisect_right(a, addr) - 1
    if i >= 0 and addr < a[i] + s[i]:
        return n[i] if addr == a[i] else f"{n[i]}+0x{addr - a[i]:X}"
    return f"0x{addr:08X}"


def _nm_exe() -> str:
    cc = REPO / "build-32" / "CMakeCache.txt"
    if cc.exists():
        m = re.search(r"CMAKE_NM:FILEPATH=(.+)", cc.read_text())
        if m:
            return m.group(1).strip()
    return "llvm-nm"


@lru_cache(maxsize=None)
def host_functions(exe: str | None = None) -> dict[int, str]:
    """Host (x86) text address -> symbol name of build-32/rr_game.exe (cached per exe mtime)."""
    exe = exe or str(REPO / "build-32" / "rr_game.exe")
    if not os.path.exists(exe):
        return {}
    CACHE.mkdir(parents=True, exist_ok=True)
    tag = Path(exe).resolve().parent.name
    cache = CACHE / ("host_syms_%s_%d.json" % (tag, int(os.path.getmtime(exe))))
    if cache.exists():
        return {int(k): v for k, v in json.loads(cache.read_text()).items()}
    out = {}
    txt = subprocess.run([_nm_exe(), exe], capture_output=True, text=True).stdout
    for line in txt.splitlines():
        p = line.split()
        if len(p) == 3 and p[1] in "Tt":
            nm = p[2][1:] if p[2].startswith("_") else p[2]
            out[int(p[0], 16)] = nm
    for old in CACHE.glob("host_syms_%s_*.json" % tag):
        old.unlink()
    cache.write_text(json.dumps(out))
    return out


@lru_cache(maxsize=None)
def host_to_ps2(exe: str | None = None) -> dict[int, int]:
    """Host function address -> PS2 function address (same readable name), for native function-pointer words.
    `exe` defaults to build-32/rr_game.exe (fnoracle passes the instrumented build-32-trace one)."""
    fmap = ps2_functions()
    out = {}
    for ha, nm in host_functions(exe).items():
        for cand in (nm, nm[len("__wrap_"):] if nm.startswith("__wrap_") else None):
            if cand and cand in fmap:
                out[ha] = fmap[cand]
                break
        else:
            # unnamed decomp functions keep their address in the name (func_0015A5F0 is not in the name map)
            m = re.fullmatch(r"(?:__wrap_)?func_([0-9A-Fa-f]{8})", nm)
            if m:
                out[ha] = int(m.group(1), 16)
    return out


@lru_cache(maxsize=None)
def game_symbols() -> set[int]:
    """Static symbol addresses referenced by at least one decomp source the native build compiles (the game side);
    everything else (SDK state, data only stubbed/replaced code touches, unnamed SDK bss) is the HAL side: the port
    replaces that layer, so its RAM is expected to differ."""
    import fnmatch
    CACHE.mkdir(parents=True, exist_ok=True)
    lst = REPO / "src" / "game" / "legacy_sources32.txt"
    cache = CACHE / "game_symbols.json"
    if cache.exists() and cache.stat().st_mtime >= lst.stat().st_mtime:
        return set(json.loads(cache.read_text()))
    excl = [ln.strip() for ln in open(REPO / "src" / "game" / "legacy_exclude.txt") if ln.strip() and not ln.startswith("#")]
    files = [ln.strip() for ln in open(lst) if ln.strip()]
    files = [f for f in files if not any(fnmatch.fnmatch(f, pat) for pat in excl)]
    a, n = data_symbols()
    by_name = {nm: ad for ad, nm in zip(a, n)}
    out: set[int] = set()
    tok = re.compile(r"\bD_([0-9A-Fa-f]{8})\b|\b([A-Za-z_]\w*)\b")
    gp = re.compile(r"GP(?:8|16|32|F|_U8|_U16|_U32|_S8|_S16|_S32)?\s*\(\s*(-?0x[0-9A-Fa-f]+|-?\d+)\s*\)")
    for f in files:
        try:
            t = (REPO / "ps2-decomp" / "src" / f).read_text(errors="replace")
        except OSError:
            continue
        for m in tok.finditer(t):
            if m.group(1):
                out.add(_resolve_d(int(m.group(1), 16)))
            elif m.group(2) in by_name:
                out.add(by_name[m.group(2)])
        for m in gp.finditer(t):
            out.add((GP + int(m.group(1), 0)) & 0xFFFFFFFF)
    cache.write_text(json.dumps(sorted(out)))
    return out


def static_symbol(addr: int) -> int | None:
    a, _ = data_symbols()
    i = bisect.bisect_right(a, addr) - 1
    return a[i] if i >= 0 and addr - a[i] <= 0x4000 else None


def owner(addr: int, region: str) -> str:
    """'game' or 'hal' (see game_symbols). Heap memory belongs to the game."""
    if region in ("arena", "sysheap"):
        return "game"
    if region not in ("data", "bss"):
        return "hal"
    s = static_symbol(addr)
    return "game" if s is not None and s in game_symbols() else "hal"


def static_name(addr: int) -> str:
    a, n = data_symbols()
    i = bisect.bisect_right(a, addr) - 1
    if i < 0:
        return f"0x{addr:08X}"
    off = addr - a[i]
    if off > 0x4000:
        return f"0x{addr:08X}"
    return n[i] if off == 0 else f"{n[i]}+0x{off:X}"


class Layout:
    """Region map of one dump (heap bounds read from the dump itself)."""

    def __init__(self, words, base: int = RAM_BASE):
        self.words, self.base = words, base

        def rd(a):
            i = (a - base) >> 2
            return int(words[i]) if 0 <= i < len(words) else 0
        self.rd = rd
        self.brk = rd(0x001DBF64)
        self.arena_base = rd(GP - 0x2764)
        self.arena_size = rd(GP - 0x2768)
        self.arena_end = self.arena_base + self.arena_size
        self.ranges_ptr = rd(GP - 0x2750)
        self.range_count = rd(GP - 0x2754)

    def region(self, addr: int) -> str:
        if addr < CODE_END:
            return "code"
        if addr < DATA_END:
            return "data"
        if addr < BSS_END:
            return "bss"
        if self.arena_base and addr < self.arena_base:
            return "sysheap"
        if self.arena_base and addr < self.arena_end:
            return "arena"
        if addr < self.brk:
            return "sysheap"
        if addr >= STACK_BASE:
            return "stack"
        return "free"

    def free_ranges(self) -> list[tuple[int, int]]:
        """Game heap free ranges [start, end) from the boundary table (pairs at odd indices)."""
        out = []
        if not (RAM_BASE <= self.ranges_ptr < RAM_END) or not 0 < self.range_count < 4096:
            return out
        b = [self.rd(self.ranges_ptr + 4 * i) for i in range(self.range_count + 1)]
        for i in range(1, self.range_count, 2):
            if b[i] < b[i + 1]:
                out.append((b[i], b[i + 1]))
        return out

    @lru_cache(maxsize=None)
    def arena_blocks(self) -> tuple[list[int], list[int], list[int]]:
        """Used game-heap blocks (start, size, user pointer). heap_alloc writes [user-8] = block start and
        [user-4] = block size (alignment slack < 0x200): every word pair matching that pattern inside the arena is a
        header candidate; overlapping candidates are resolved in address order (first block wins)."""
        import numpy as np
        if not self.arena_base or self.arena_size <= 0:
            return [], [], []
        lo = (self.arena_base - self.base) >> 2
        hi = min(len(self.words), (self.arena_end - self.base) >> 2)
        w = self.words[lo:hi].astype(np.int64)
        if len(w) < 2:
            return [], [], []
        addr = self.arena_base + 4 * np.arange(len(w), dtype=np.int64)     # address of the start word = user-8
        start, size = w[:-1], w[1:]
        user = addr[:-1] + 8
        ok = ((start >= self.arena_base) & (start <= addr[:-1]) & (addr[:-1] - start < 0x200) & (size >= 8)
              & (size % 4 == 0) & (start + size >= user) & (start + size <= self.arena_end))
        idx = np.nonzero(ok)[0]
        order = np.argsort(start[idx], kind="stable")
        starts, sizes, users = [], [], []
        end = 0
        for k in idx[order]:
            st, sz = int(start[k]), int(size[k])
            if st < end:
                continue
            starts.append(st)
            sizes.append(sz)
            users.append(int(user[k]))
            end = st + sz
        return starts, sizes, users

    @lru_cache(maxsize=None)
    def sysheap_chunks(self) -> tuple[list[int], list[int]]:
        """newlib chunks from the start of the break: [chunk+4] = size | PREV_INUSE."""
        end = self.brk if RAM_BASE < self.brk <= RAM_END else 0
        sbrk_base = self.rd(0x001DC780)
        base = sbrk_base if BSS_END <= sbrk_base < end else BSS_END
        best: tuple[list[int], list[int]] = ([], [])
        for skew in range(0, 0x40, 4):            # sbrk alignment correction: keep the longest consistent chain
            starts, sizes = [], []
            p = base + skew
            while p + 8 <= end and len(starts) < 200000:
                sz = self.rd(p + 4) & ~3
                if sz < 16 or p + sz > end or sz & 7:
                    break
                starts.append(p)
                sizes.append(sz)
                p += sz
            if sum(sizes) > sum(best[1]):
                best = (starts, sizes)
        return best

    @lru_cache(maxsize=None)
    def blocks(self) -> tuple[list[int], list[int], list[int]]:
        """All heap blocks, sorted: (start, end, data start). Game-heap blocks: data = heap_alloc's user pointer;
        newlib chunks: data = chunk + 8 (heap_sys_alloc's aligned pointer lies a few bytes further)."""
        st, sz, us = self.arena_blocks()
        cs, csz = self.sysheap_chunks()
        rows = sorted([(s, s + z, u) for s, z, u in zip(st, sz, us)] + [(c, c + z, c + 8) for c, z in zip(cs, csz)])
        return [r[0] for r in rows], [r[1] for r in rows], [r[2] for r in rows]

    @lru_cache(maxsize=None)
    def pointer_owners(self) -> dict[int, str]:
        """Heap block start -> static symbol holding a pointer into the block (nearest to its data start wins)."""
        import numpy as np
        starts, ends, datas = self.blocks()
        if not starts:
            return {}
        lo, hi = (CODE_END - self.base) >> 2, (BSS_END - self.base) >> 2
        seg = self.words[lo:hi]
        st = np.array(starts, dtype=np.uint64)
        cand = np.nonzero((seg >= starts[0]) & (seg < ends[-1]))[0]
        vals = seg[cand].astype(np.uint64)
        k = np.searchsorted(st, vals, side="right") - 1
        out: dict[int, tuple[int, str]] = {}
        for i, v, b in zip(cand, vals, k):
            if b < 0 or v >= ends[b]:
                continue
            dist = abs(int(v) - datas[b])
            if starts[b] not in out or dist < out[starts[b]][0]:
                out[starts[b]] = (dist, static_name(self.base + ((lo + int(i)) << 2)))
        return {s: n for s, (_, n) in out.items()}

    def name(self, addr: int) -> str:
        reg = self.region(addr)
        if reg in ("data", "bss", "code"):
            return ps2_function_at(addr) if reg == "code" else static_name(addr)
        if reg in ("arena", "sysheap"):
            starts, ends, datas = self.blocks()
            i = bisect.bisect_right(starts, addr) - 1
            if i >= 0 and addr < ends[i]:
                owner = self.pointer_owners().get(starts[i])
                kind = "blk" if reg == "arena" else "chunk"
                tag = (f"*({owner})" if "+" in owner else f"*{owner}") if owner else f"{kind}@{datas[i]:08X}"
                return f"{tag}+0x{addr - datas[i]:X}" if addr >= datas[i] else f"{tag}-hdr{datas[i] - addr}"
            return f"{reg}+0x{addr - (self.arena_base if reg == 'arena' else BSS_END):X}"
        if reg == "stack":
            return f"stack+0x{addr - STACK_BASE:X}"
        return f"0x{addr:08X}"
