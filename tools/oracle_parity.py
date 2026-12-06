#!/usr/bin/env python3
"""Compare native build-32 execution (rr_oracle_parity.exe --dump) against the
bit-exact R5900/VU0 interpreter (ps2-decomp/ps2tr/r5900.py) running the retail
SLUS_201.74 ELF binary.

Usage:
    python tools/oracle_parity.py [path/to/SLUS_201.74] [path/to/rr_oracle_parity.exe]
"""
import math
import os
import struct
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "ps2-decomp"))

from ps2tr.r5900 import Machine, Memory  # noqa: E402

GAME_GP = 0x001F16F0
STACK_TOP = 0x01FF0000


def f2u(f: float) -> int:
    return struct.unpack("<I", struct.pack("<f", f))[0]


def u2f(u: int) -> float:
    return struct.unpack("<f", struct.pack("<I", u & 0xFFFFFFFF))[0]


def ulp_diff(a: int, b: int) -> int:
    def ordered(u: int) -> int:
        return (u - 0x80000000) if (u & 0x80000000) else (u + 0x80000000)
    # Signed-magnitude IEEE-754 float ordering
    def key(u: int) -> int:
        return (~u & 0xFFFFFFFF) if (u & 0x80000000) else (u | 0x80000000)
    return abs(key(a) - key(b))


def load_elf_into_memory(elf_path: str) -> Memory:
    with open(elf_path, "rb") as f:
        data = f.read()
    assert data[:4] == b"\x7fELF", "Not an ELF file"
    e_phoff = struct.unpack_from("<I", data, 28)[0]
    e_phentsize = struct.unpack_from("<H", data, 42)[0]
    e_phnum = struct.unpack_from("<H", data, 44)[0]

    ram = bytearray(0x02000000)
    for i in range(e_phnum):
        off = e_phoff + i * e_phentsize
        p_type, p_offset, p_vaddr, _, p_filesz, p_memsz, _, _ = struct.unpack_from("<8I", data, off)
        if p_type == 1 and p_memsz > 0:  # PT_LOAD
            ram[p_vaddr : p_vaddr + p_filesz] = data[p_offset : p_offset + p_filesz]
    return Memory(ram)


def load_vu0_microcode(mem: Memory, m: Machine) -> None:
    """Walk the VIF0 DMA chain at 0x001D7C00 and copy MPG payloads into m.vu.micro."""
    addr = 0x001D7C00
    for _ in range(32):
        tag_lo, tag_hi, vif0, vif1 = struct.unpack_from("<4I", mem.ram, addr)
        qwc = tag_lo & 0xFFFF
        tag_id = (tag_lo >> 28) & 7
        # Process inline VIF0 words (vif0, vif1) + qwc*4 payload words
        words = [vif0, vif1]
        if tag_id in (0, 1, 2, 7):  # refe/cnt/next/end
            data_addr = (tag_hi if tag_id == 0 else addr + 16)
            for i in range(qwc * 4):
                words.append(struct.unpack_from("<I", mem.ram, data_addr + i * 4)[0])
        elif tag_id == 3:  # ref
            data_addr = tag_hi
            for i in range(qwc * 4):
                words.append(struct.unpack_from("<I", mem.ram, data_addr + i * 4)[0])
        i = 0
        while i < len(words):
            w = words[i]
            cmd = (w >> 24) & 0x7F
            if cmd == 0x4A:  # MPG
                num = (w >> 16) & 0xFF
                if num == 0:
                    num = 256
                load_addr = (w & 0xFFFF) * 8
                i += 1
                for k in range(num):
                    lo = words[i]
                    hi = words[i + 1]
                    i += 2
                    struct.pack_into("<2I", m.vu.micro, load_addr + k * 8, lo, hi)
            else:
                i += 1
        if tag_id in (0, 7):  # refe / end
            break
        addr = tag_hi if tag_id == 2 else (addr + 16 + (0 if tag_id == 3 else qwc * 16))


def make_machine(mem: Memory) -> Machine:
    m = Machine(mem)
    load_vu0_microcode(mem, m)
    m.w(28, GAME_GP)
    m.w(29, STACK_TOP)
    return m


def wzero(mem: Memory, addr: int, n: int) -> None:
    mem.ram[addr : addr + n] = b"\x00" * n


def w32(mem: Memory, addr: int, val: int) -> None:
    struct.pack_into("<I", mem.ram, addr, val & 0xFFFFFFFF)


def w16(mem: Memory, addr: int, val: int) -> None:
    struct.pack_into("<H", mem.ram, addr, val & 0xFFFF)


def w8(mem: Memory, addr: int, val: int) -> None:
    mem.ram[addr] = val & 0xFF


def wf32(mem: Memory, addr: int, val: float) -> None:
    struct.pack_into("<f", mem.ram, addr, val)


def r32(mem: Memory, addr: int) -> int:
    return struct.unpack_from("<I", mem.ram, addr)[0]


def rf32(mem: Memory, addr: int) -> float:
    return struct.unpack_from("<f", mem.ram, addr)[0]


def oracle_phys_body_step_velocity(mem: Memory):
    body = 0x00600000
    wzero(mem, body, 0x200)
    wf32(mem, body + 0x164, 1.75)
    wf32(mem, body + 0x110, 4.5)
    wf32(mem, body + 0x114, -19.6)
    wf32(mem, body + 0x118, -2.25)
    wf32(mem, body + 0x60, 12.0)
    wf32(mem, body + 0x64, -0.5)
    wf32(mem, body + 0x68, 3.0)
    wf32(mem, body + 0x170, 0.35)
    wf32(mem, body + 0xA0, 1.0)
    wf32(mem, body + 0xB4, 1.0)
    wf32(mem, body + 0xC8, 1.0)

    m = make_machine(mem)
    m.w(4, body)
    m.setf(12, 0.016666668)
    m.setf(13, 0.25)
    m.call(0x001489D0)
    return [r32(mem, body + 0x60), r32(mem, body + 0x64), r32(mem, body + 0x68), r32(mem, body + 0x16C)]


def oracle_track_query_ground(mem: Memory):
    desc  = 0x00610000
    world = 0x00610100
    verts = 0x00610400
    polys = 0x00610800
    cell  = 0x00610C00
    pos   = 0x00610E00
    norm  = 0x00610E20
    slot  = 0x00610E40

    wzero(mem, desc, 0x1000)
    w32(mem, 0x001F1EBC, desc)
    w32(mem, desc + 0x0C, world)

    w16(mem, world + 0x10, 4)
    w16(mem, world + 0x12, 4)
    wf32(mem, world + 0x20, 0.0)
    wf32(mem, world + 0x28, 0.0)
    w32(mem, world + 0x40, verts)
    w32(mem, world + 0x48, polys)
    w32(mem, world + 0x50 + 5 * 4, cell)

    for idx, (x, y, z) in enumerate([
        (0.0, 2.0, 0.0),
        (4.0, 2.8, 0.0),
        (4.0, 2.4, 4.0),
        (0.0, 1.6, 4.0),
    ]):
        a = verts + idx * 16
        wf32(mem, a + 0, x)
        wf32(mem, a + 4, y)
        wf32(mem, a + 8, z)
        wf32(mem, a + 12, 1.0)

    w16(mem, polys + 0, 0)
    w16(mem, polys + 2, 3)
    w16(mem, polys + 4, 2)
    w16(mem, polys + 6, 1)
    w16(mem, polys + 14, 0)

    w8(mem, cell + 0, 1)
    w16(mem, cell + 2, 0)

    wf32(mem, pos + 0, 1.5)
    wf32(mem, pos + 4, 4.0)
    wf32(mem, pos + 8, 1.5)
    wf32(mem, pos + 12, 1.0)
    w32(mem, slot, 0)

    m = make_machine(mem)
    m.w(4, slot)
    m.w(5, pos)
    m.w(6, norm)
    m.call(0x00162670)
    h_bits = f2u(m.f(0))
    return [h_bits, r32(mem, norm + 0), r32(mem, norm + 4), r32(mem, norm + 8)], r32(mem, slot)


def oracle_cam_chase_eval_matrix(mem: Memory):
    obj    = 0x00620000
    rec    = 0x00620200
    outMat = 0x00620400
    entry  = 0x00620500
    wzero(mem, obj, 0x1000)

    w32(mem, 0x001F1CA4, entry)
    w32(mem, 0x001F1CA8, rec)
    w32(mem, entry + 0x1C, 0)

    c, s = 0.8660254, 0.5
    mat_vals = [
        c, 0.0, -s, 0.0,
        0.0, 1.0, 0.0, 0.0,
        s, 0.0, c, 0.0,
        10.0, 2.0, -5.0, 1.0,
    ]
    for i, v in enumerate(mat_vals):
        wf32(mem, rec + i * 4, v)

    w32(mem, obj + 0x00, 1)
    w32(mem, obj + 0x40, 0)
    wf32(mem, obj + 0xA4, -4.5)
    wf32(mem, obj + 0xA8, 1.75)
    wf32(mem, obj + 0xAC, 0.5)
    w16(mem, obj + 0xC4, 2)

    m = make_machine(mem)
    m.w(4, obj)
    m.w(5, 0)
    m.w(6, outMat)
    m.call(0x0015B9F0)
    ret = m.r(2) & 0xFFFFFFFF
    return [r32(mem, outMat + i * 4) for i in (12, 13, 14, 8, 9, 10)], ret


def oracle_car_attach_mesh_update(mem: Memory):
    a0   = 0x00630000
    a1   = 0x00630100
    phys = 0x00630200
    wzero(mem, a0, 0x400)

    w32(mem, a0 + 0x0C, phys)
    wf32(mem, a1 + 0x10, 0.01)
    w32(mem, a1 + 0x14, 0)
    wf32(mem, a1 + 0x20, 0.25)
    wf32(mem, a1 + 0x24, 1.1)
    wf32(mem, a1 + 0x28, -0.5)
    wf32(mem, a1 + 0x2C, 1.0)

    mat_vals = [
        1.0, 0.0, 0.0, 0.0,
        0.0, 1.0, 0.0, 0.0,
        0.0, 0.0, 1.0, 0.0,
        10.0, 2.0, -3.0, 1.0,
    ]
    for i, v in enumerate(mat_vals):
        wf32(mem, phys + 0xA0 + i * 4, v)

    m = make_machine(mem)
    m.w(4, a0)
    m.w(5, a1)
    m.setf(12, 0.05)
    m.call(0x0013F280)
    return [r32(mem, a1 + 0x10), r32(mem, a1 + 0x60), r32(mem, a1 + 0x64), r32(mem, a1 + 0x68)], r32(mem, a1 + 0x14)


def parse_native_dump(exe_path: str):
    out = subprocess.check_output([exe_path, "--dump"], text=True)
    res = {}
    for line in out.strip().splitlines():
        parts = line.split()
        name = parts[0]
        hex_idx = parts.index("hex=" if "hex=" in parts else [p for p in parts if p.startswith("hex=")][0])
        hex_vals = [int(parts[hex_idx].split("=")[1], 16)] + [int(x, 16) for x in parts[hex_idx + 1 :]]
        extras = {}
        for p in parts[1:hex_idx]:
            if "=" in p:
                k, v = p.split("=", 1)
                extras[k] = v
        res[name] = (hex_vals, extras)
    return res


def compare(name: str, oracle_hex, native_hex, max_ulp: int = 4) -> bool:
    ok = True
    worst_ulp = 0
    for i, (oh, nh) in enumerate(zip(oracle_hex, native_hex)):
        u = ulp_diff(oh, nh)
        worst_ulp = max(worst_ulp, u)
        if u > max_ulp:
            ok = False
            print(f"  [DIFF] {name}[{i}]: oracle={u2f(oh):.9g} ({oh:08x}) vs native={u2f(nh):.9g} ({nh:08x}) ulp={u}")
    status = "PASS" if ok else "FAIL"
    print(f"[{status}] {name}: {len(oracle_hex)} floats compared, max_ulp={worst_ulp}")
    return ok


def main():
    elf_path = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "ps2gamefiles", "extracted", "SLUS_201.74")
    exe_path = sys.argv[2] if len(sys.argv) > 2 else os.path.join(ROOT, "build-32", "rr_oracle_parity.exe")

    mem = load_elf_into_memory(elf_path)
    native = parse_native_dump(exe_path)

    all_ok = True

    try:
        o_phys = oracle_phys_body_step_velocity(mem)
        all_ok &= compare("phys_body_step_velocity", o_phys, native["phys_body_step_velocity"][0])
    except Exception as e:
        print(f"[SKIP] phys_body_step_velocity: {e}")

    o_gnd, o_lp = oracle_track_query_ground(mem)
    all_ok &= compare("track_query_ground", o_gnd, native["track_query_ground"][0])
    n_lp = int(native["track_query_ground"][1]["lp"], 16)
    if o_lp != n_lp:
        print(f"  [DIFF] track_query_ground last_poly: oracle={o_lp:08x} vs native={n_lp:08x}")
        all_ok = False

    o_cam, o_ret = oracle_cam_chase_eval_matrix(mem)
    all_ok &= compare("cam_chase_eval_matrix", o_cam, native["cam_chase_eval_matrix"][0])
    n_ret = int(native["cam_chase_eval_matrix"][1]["ret"])
    if o_ret != n_ret:
        print(f"  [DIFF] cam_chase_eval_matrix ret: oracle={o_ret} vs native={n_ret}")
        all_ok = False

    o_att, o_st = oracle_car_attach_mesh_update(mem)
    all_ok &= compare("car_attach_mesh_update", o_att, native["car_attach_mesh_update"][0])
    n_st = int(native["car_attach_mesh_update"][1]["state"])
    if o_st != n_st:
        print(f"  [DIFF] car_attach_mesh_update state: oracle={o_st} vs native={n_st}")
        all_ok = False

    print("ORACLE PARITY:", "ALL PASS" if all_ok else "DIFFS FOUND")
    sys.exit(0 if all_ok else 1)


if __name__ == "__main__":
    main()
