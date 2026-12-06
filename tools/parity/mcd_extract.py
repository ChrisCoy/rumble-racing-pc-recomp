"""Extract a PCSX2 .ps2 memory card image (PS2 MCFS, 8 MB, with/without ECC) into the native RR_MC_DIR layout
(<out>/card00/<dir>/<file>), so the native port and PCSX2 boot with the same save data.

  python tools/parity/mcd_extract.py %USERPROFILE%/Documents/PCSX2/memcards/Mcd001.ps2 local/parity/memcard --only BASLUS-20174RUMRAC
"""
from __future__ import annotations

import argparse
import shutil
import struct
import sys
from pathlib import Path


class Card:
    def __init__(self, data: bytes):
        if not data.startswith(b"Sony PS2 Memory Card Format "):
            raise SystemExit("not a PS2 memory card image")
        self.raw = data
        self.page_len, self.ppc = struct.unpack_from("<HH", data, 0x28)
        self.alloc_offset, = struct.unpack_from("<I", data, 0x34)
        self.root, = struct.unpack_from("<I", data, 0x3C)
        self.ifc = struct.unpack_from("<32I", data, 0x50)
        # raw page = 512 data + 16 ECC bytes when the image size says so
        n528 = len(data) // (self.page_len + 16)
        self.raw_page = self.page_len + 16 if len(data) % (self.page_len + 16) == 0 and n528 & (n528 - 1) == 0 else self.page_len
        self.csize = self.page_len * self.ppc

    def page(self, n: int) -> bytes:
        o = n * self.raw_page
        return self.raw[o:o + self.page_len]

    def cluster(self, n: int) -> bytes:
        return b"".join(self.page(n * self.ppc + i) for i in range(self.ppc))

    def fat(self, n: int) -> int:
        per = self.csize // 4
        ind = n // per
        ind_cl = struct.unpack_from("<I", self.cluster(self.ifc[ind // per]), (ind % per) * 4)[0]
        return struct.unpack_from("<I", self.cluster(ind_cl), (n % per) * 4)[0]

    def chain(self, first: int) -> list[int]:
        out, c = [], first
        while True:
            out.append(c)
            e = self.fat(c)
            if not e & 0x80000000 or (e & 0x7FFFFFFF) == 0x7FFFFFFF:
                return out
            c = e & 0x7FFFFFFF
            if len(out) > 16384:
                raise SystemExit("FAT loop")

    def read(self, first: int, length: int) -> bytes:
        return b"".join(self.cluster(self.alloc_offset + c) for c in self.chain(first))[:length]

    def entries(self, first: int, count: int):
        data = self.read(first, count * 512)
        for i in range(count):
            e = data[i * 512:(i + 1) * 512]
            mode, length = struct.unpack_from("<HxxI", e, 0)
            cluster, = struct.unpack_from("<I", e, 0x10)
            name = e[0x40:0x60].split(b"\0", 1)[0].decode("ascii", "replace")
            if mode & 0x8000 and name not in (".", ".."):
                yield name, mode, length, cluster


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("image")
    ap.add_argument("out")
    ap.add_argument("--only", action="append", help="top-level directory to extract (repeatable)")
    a = ap.parse_args()
    card = Card(Path(a.image).read_bytes())
    root = list(card.entries(card.root, struct.unpack_from("<I", card.read(card.root, 512), 4)[0]))
    out = Path(a.out)
    shutil.rmtree(out, ignore_errors=True)
    (out / "card00").mkdir(parents=True)
    (out / "card10").mkdir(parents=True)
    for name, mode, length, cl in root:
        if not mode & 0x20 or (a.only and name not in a.only):
            continue
        d = out / "card00" / name
        d.mkdir()
        for fn, fm, fl, fc in card.entries(cl, length):
            if fm & 0x10:
                (d / fn).write_bytes(card.read(fc, fl))
                print(f"{name}/{fn} {fl}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
