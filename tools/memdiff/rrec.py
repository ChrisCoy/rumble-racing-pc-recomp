#!/usr/bin/env python3
"""Reader for .rrec recordings made by the patched PCSX2's non-stop recorder (DebugServer `recorder_start`).

The recorder runs inside PCSX2 and never pauses the EE: at a frame trace point (normally gs_swap_buffers) it copies
the chosen memory regions and the EE/FPU/VU0 registers; a writer thread stores the 4 KiB pages that changed since the
previous snapshot (zstd). Call trace points and store watches append small events. This tool turns a recording
into the files tools/memdiff already uses:

  python tools/memdiff/rrec.py info REC
  python tools/memdiff/rrec.py dump REC --frame 120 --out local/x/dumps/f120.bin [--base 0x100000 --size 0x1F00000]
  python tools/memdiff/rrec.py dumps REC OUTDIR [--frames 60,120 | --every 60]
  python tools/memdiff/rrec.py regs REC --frame 120
  python tools/memdiff/rrec.py calls REC --out calls.csv [--sig 0x0012AB00:4:2 ...]
  python tools/memdiff/rrec.py watch REC --out watch.csv [--name hp=0x001F0000 ...]

Frame numbers follow tools/parity/ps2_run.py: a snapshot taken at the k-th frame trace point hit is frame k; calls
and writes between hits k and k+1 are logged as frame k+1. `dump` writes NAME.bin + NAME.json like the `dump`
directive (side "ps2"). Format (little endian):

  "RRECORD1" u32 hlen, JSON header[hlen]
  chunks: u8 type, u8[3] 0, u32 len, payload[len]
    1 SNAPSHOT u64 frame, u64 cycle, u32 pc, u32 flags(1=key), u32 rlen, regs[rlen], u32 n,
               n x (u32 region, u32 npages, u32 rawlen, u32 clen, zstd([u32 page]*npages + page bytes))
    2 CALL     u64 frame, u64 cycle, u32 pc, u32 ra, u32 sp, u32 a0..a7, u32 f12..f19
    3 WRITE    u64 frame, u64 cycle, u32 pc, u32 addr, u32 size, u32 watch, u8 old[16], u8 new[16],
               u32 wstart, u32 wlen, u8 wold[64], u32 n, u32 callers[n]
    4 END      JSON stats
    5 PROBES   u64 frame, u32 n, n x (u32 len (0xFFFFFFFF = missing), bytes[len])   (every frame, header "probes")
"""
from __future__ import annotations

import argparse
import json
import struct
import sys
from dataclasses import dataclass
from pathlib import Path

try:
    from compression import zstd as _zstd  # Python 3.14+

    def _unzstd(b: bytes) -> bytes:
        return _zstd.decompress(b)
except ImportError:  # pragma: no cover
    import zstandard as _zs  # type: ignore

    def _unzstd(b: bytes) -> bytes:
        return _zs.ZstdDecompressor().decompress(b, max_output_size=1 << 31)

SNAPSHOT, CALL, WRITE, END, PROBES = 1, 2, 3, 4, 5


@dataclass
class Snap:
    frame: int
    cycle: int
    pc: int
    key: bool
    offset: int  # file offset of the payload
    length: int


@dataclass
class Call:
    frame: int
    cycle: int
    pc: int
    ra: int
    sp: int
    a: tuple
    f: tuple


@dataclass
class Write:
    frame: int
    cycle: int
    pc: int
    addr: int
    size: int
    watch: int
    old: bytes
    new: bytes
    wstart: int
    wold: bytes
    callers: list

    def watch_value(self) -> bytes:
        """The watched range after the store (old range bytes with the stored bytes overlaid)."""
        v = bytearray(self.wold)
        for i in range(self.size):
            j = self.addr + i - self.wstart
            if 0 <= j < len(v):
                v[j] = self.new[i]
        return bytes(v)


class Rec:
    def __init__(self, path: str | Path):
        self.path = Path(path)
        self.f = open(self.path, "rb")
        if self.f.read(8) != b"RRECORD1":
            raise ValueError(f"{path}: not an .rrec file")
        (hlen,) = struct.unpack("<I", self.f.read(4))
        self.header = json.loads(self.f.read(hlen))
        self.regions = self.header["regions"]
        self.page = self.header["page_size"]
        self.snaps: list[Snap] = []
        self.calls: list[Call] = []
        self.writes: list[Write] = []
        self.end: dict | None = None
        self.probes: list[tuple[int, list[bytes | None]]] = []   # (frame, value per header probe)
        self.truncated = False
        self._scan()

    def _scan(self) -> None:
        f = self.f
        while True:
            hdr = f.read(8)
            if len(hdr) < 8:
                if hdr:
                    self.truncated = True
                break
            typ, ln = hdr[0], struct.unpack_from("<I", hdr, 4)[0]
            off = f.tell()
            if typ == SNAPSHOT:
                head = f.read(24)
                if len(head) < 24:
                    self.truncated = True
                    break
                frame, cycle, pc, flags = struct.unpack("<QQII", head)
                self.snaps.append(Snap(frame, cycle, pc, bool(flags & 1), off, ln))
                f.seek(off + ln)
            else:
                p = f.read(ln)
                if len(p) < ln:
                    self.truncated = True
                    break
                if typ == CALL:
                    v = struct.unpack_from("<QQIII8I8I", p)
                    self.calls.append(Call(v[0] + 1, v[1], v[2], v[3], v[4], v[5:13], v[13:21]))
                elif typ == WRITE:
                    frame, cycle, pc, addr, size, watch = struct.unpack_from("<QQIIII", p)
                    old, new = p[32:48], p[48:64]
                    wstart, wlen = struct.unpack_from("<II", p, 64)
                    wold = p[72:72 + wlen]
                    (n,) = struct.unpack_from("<I", p, 136)
                    callers = list(struct.unpack_from(f"<{n}I", p, 140))
                    self.writes.append(Write(frame + 1, cycle, pc, addr, size, watch, old[:size], new[:size],
                                             wstart, wold, callers))
                elif typ == PROBES:
                    frame, n = struct.unpack_from("<QI", p)
                    pos, vals = 12, []
                    for _ in range(n):
                        (ln,) = struct.unpack_from("<I", p, pos)
                        pos += 4
                        if ln == 0xFFFFFFFF:
                            vals.append(None)
                        else:
                            vals.append(p[pos:pos + ln])
                            pos += ln
                    self.probes.append((frame, vals))
                elif typ == END:
                    self.end = json.loads(p)
        if self.truncated:
            print(f"[rrec] {self.path.name}: truncated (recorder not stopped?) - using complete chunks",
                  file=sys.stderr)

    # ---- snapshots ----
    def _payload(self, s: Snap) -> bytes:
        self.f.seek(s.offset)
        return self.f.read(s.length)

    def _apply(self, s: Snap, mem: list[bytearray | None], regs_out: list) -> None:
        p = self._payload(s)
        (rlen,) = struct.unpack_from("<I", p, 24)
        regs_out[0] = p[28:28 + rlen]
        pos = 28 + rlen
        (n,) = struct.unpack_from("<I", p, pos)
        pos += 4
        for _ in range(n):
            r, npages, rawlen, clen = struct.unpack_from("<IIII", p, pos)
            pos += 16
            blob = p[pos:pos + clen]
            pos += clen
            if npages == 0:
                continue
            raw = _unzstd(blob)
            assert len(raw) == rawlen, "corrupt region payload"
            size = self.regions[r]["size"]
            if mem[r] is None:
                mem[r] = bytearray(size)
            idx = struct.unpack_from(f"<{npages}I", raw)
            data = 4 * npages
            for pg in idx:
                o = pg * self.page
                ln = min(self.page, size - o)
                mem[r][o:o + ln] = raw[data:data + ln]
                data += ln

    def snap_index(self, frame: int) -> int:
        for i, s in enumerate(self.snaps):
            if s.frame == frame:
                return i
        near = sorted(self.snaps, key=lambda s: abs(s.frame - frame))[:3]
        raise KeyError(f"no snapshot at frame {frame} (nearest: {[s.frame for s in near]})")

    def state(self, frame: int) -> tuple[list[bytes | None], bytes]:
        """Memory of every region and the register blob at a snapshot frame."""
        i = self.snap_index(frame)
        k = i
        while k > 0 and not self.snaps[k].key:
            k -= 1
        mem: list[bytearray | None] = [None] * len(self.regions)
        regs = [b""]
        for j in range(k, i + 1):
            self._apply(self.snaps[j], mem, regs)
        return [bytes(m) if m is not None else None for m in mem], regs[0]

    def iter_states(self, frames: set[int] | None = None):
        """Sequential replay: yields (frame, mem, regs) for every snapshot (or those in `frames`)."""
        mem: list[bytearray | None] = [None] * len(self.regions)
        regs = [b""]
        for s in self.snaps:
            self._apply(s, mem, regs)
            if frames is None or s.frame in frames:
                yield s.frame, mem, regs[0]

    def region_index(self, name: str) -> int:
        for i, r in enumerate(self.regions):
            if r["name"] == name or r["name"].split(":")[0] == name:
                return i
        raise KeyError(f"no region {name!r} (have {[r['name'] for r in self.regions]})")

    def regs(self, blob: bytes) -> dict:
        lay = self.header["regs_layout"]

        def words(name, n):
            o, ln = lay[name]
            return list(struct.unpack_from(f"<{ln // n}{'I' if n == 4 else 'Q'}", blob, o))
        gpr = [blob[lay["gpr"][0] + 16 * i: lay["gpr"][0] + 16 * i + 16] for i in range(32)]
        return {
            "gpr": [int.from_bytes(g, "little") for g in gpr],
            "pc": words("pc", 4)[0],
            "fpr": words("fpr", 4),
            "vf": [struct.unpack_from("<4I", blob, lay["vf"][0] + 16 * i) for i in range(32)],
            "vi": words("vi", 4),
            "cop0": words("cop0", 4),
        }


def _hex(s: str) -> int:
    return int(s, 0)


def ee_slice(rec: Rec, mem: list, base: int, size: int) -> bytes:
    r = rec.region_index("ee")
    reg = rec.regions[r]
    rb = int(reg["base"], 16)
    if mem[r] is None or not (rb <= base and base + size <= rb + reg["size"]):
        raise ValueError(f"ee region {reg['name']} does not cover {base:08X}+{size:X}")
    return bytes(mem[r][base - rb: base - rb + size])


def write_dump(rec: Rec, mem: list, frame: int, out: Path, base: int, size: int) -> None:
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_bytes(ee_slice(rec, mem, base, size))
    out.with_suffix(".json").write_text(json.dumps({"side": "ps2", "frame": frame, "line": 0, "base": base,
                                                    "size": size, "source": str(rec.path)}))


def export_calls(rec: Rec, out: Path, sig: dict[int, tuple[int, int]]) -> int:
    """calls.csv with the tools/parity/ps2_run.py columns; sig = {fn: (int args, float args)} (default 4, 0)."""
    with open(out, "w", newline="") as f:
        f.write("frame,fn,caller,args\n")
        for c in rec.calls:
            ni, nf = sig.get(c.pc, (4, 0))
            args = [f"{c.a[i]:08X}" for i in range(min(ni, 8))] + [f"f{c.f[i]:08X}" for i in range(min(nf, 8))]
            f.write(f"{c.frame},{c.pc:08X},{(c.ra - 8) & 0xFFFFFFFF:08X}," + " ".join(args) + "\n")
    return len(rec.calls)


def export_watch(rec: Rec, out: Path, names: dict[int, str]) -> int:
    """watch.csv with the ps2_run.py columns; names = {watched start address: name} (default w<ADDR>)."""
    norm = {a & 0x1FFFFFFF: n for a, n in names.items()}
    with open(out, "w", newline="") as f:
        f.write("frame,name,addr,value,pc,callers\n")
        for w in rec.writes:
            nm = norm.get(w.wstart & 0x1FFFFFFF, f"w{w.wstart:08X}")
            v = int.from_bytes(w.watch_value(), "little")
            callers = " ".join(f"{c:08X}" for c in w.callers)
            f.write(f"{w.frame},{nm},{w.wstart:08X},{v:0{len(w.wold) * 2}X},{w.pc:08X},{callers}\n")
    return len(rec.writes)


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sp = ap.add_subparsers(dest="cmd", required=True)
    p = sp.add_parser("info")
    p.add_argument("rec")
    p = sp.add_parser("dump")
    p.add_argument("rec")
    p.add_argument("--frame", type=int, required=True)
    p.add_argument("--out", required=True)
    p.add_argument("--base", type=_hex, default=0x00100000)
    p.add_argument("--size", type=_hex, default=0x01F00000)
    p = sp.add_parser("dumps")
    p.add_argument("rec")
    p.add_argument("outdir")
    p.add_argument("--frames", default="")
    p.add_argument("--every", type=int, default=0)
    p.add_argument("--base", type=_hex, default=0x00100000)
    p.add_argument("--size", type=_hex, default=0x01F00000)
    p = sp.add_parser("regs")
    p.add_argument("rec")
    p.add_argument("--frame", type=int, required=True)
    p = sp.add_parser("calls")
    p.add_argument("rec")
    p.add_argument("--out", required=True)
    p.add_argument("--sig", nargs="*", default=[], help="FN:NINT:NFLOAT argument counts (default 4:0)")
    p = sp.add_parser("watch")
    p.add_argument("rec")
    p.add_argument("--out", required=True)
    p.add_argument("--name", nargs="*", default=[], help="NAME=ADDR for watches starting at ADDR")
    a = ap.parse_args()

    rec = Rec(a.rec)
    if a.cmd == "info":
        h = rec.header
        print(f"regions: " + ", ".join(f"{r['name']}@{r['base']}+{r['size']:#x}" for r in rec.regions))
        print(f"frame_pc {h['frame_pc']} every {h['every']} keyframe_every {h['keyframe_every']}")
        if rec.snaps:
            print(f"snapshots: {len(rec.snaps)} frames {rec.snaps[0].frame}..{rec.snaps[-1].frame} "
                  f"({sum(s.key for s in rec.snaps)} key)")
        print(f"calls: {len(rec.calls)}  writes: {len(rec.writes)}  file: {rec.path.stat().st_size / 1e6:.1f} MB")
        if rec.end:
            print("stats:", json.dumps(rec.end))
        return 0
    if a.cmd == "dump":
        mem, _ = rec.state(a.frame)
        write_dump(rec, mem, a.frame, Path(a.out), a.base, a.size)
        print(f"wrote {a.out} ({a.size >> 10} KiB @ {a.base:08X}, frame {a.frame})")
        return 0
    if a.cmd == "dumps":
        want = {int(x) for x in a.frames.split(",") if x} or None
        if a.every:
            want = {s.frame for s in rec.snaps if s.frame % a.every == 0}
        n = 0
        for frame, mem, _ in rec.iter_states(want):
            write_dump(rec, mem, frame, Path(a.outdir) / f"f{frame:06d}.bin", a.base, a.size)
            n += 1
        print(f"wrote {n} dumps to {a.outdir}")
        return 0
    if a.cmd == "regs":
        _, blob = rec.state(a.frame)
        r = rec.regs(blob)
        names = ("zero at v0 v1 a0 a1 a2 a3 t0 t1 t2 t3 t4 t5 t6 t7 s0 s1 s2 s3 s4 s5 s6 s7 t8 t9 k0 k1 gp sp "
                 "fp ra").split()
        print(f"pc {r['pc']:08X}")
        for i in range(0, 32, 4):
            print("  ".join(f"{names[i + k]:>4} {r['gpr'][i + k] & 0xFFFFFFFFFFFFFFFF:016X}" for k in range(4)))
        return 0
    if a.cmd == "calls":
        sig = {}
        for s in a.sig:
            fn, ni, nf = s.split(":")
            sig[int(fn, 16)] = (int(ni), int(nf))
        n = export_calls(rec, Path(a.out), sig)
        print(f"wrote {n} calls to {a.out}")
        return 0
    if a.cmd == "watch":
        names = {}
        for s in a.name:
            nm, ad = s.split("=")
            names[int(ad, 0)] = nm
        n = export_watch(rec, Path(a.out), names)
        print(f"wrote {n} writes to {a.out}")
        return 0
    return 1


if __name__ == "__main__":
    sys.exit(main())
