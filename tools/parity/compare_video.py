"""Compare native vs PCSX2 screenshots of a parity scenario (numpy + PIL only).

PCSX2 shots are window captures (title bar + 4:3 letterboxed display); the display rect is located, cropped and
resized to the native 640x448. Each native shot NAME.png is compared with NAME@k.png (k = PS2 display lag
candidates) under small translations (the CRTC display offset differs); the best score wins.
Score: mean SSIM on 8x8 blocks of the luma at 320x224 + mean abs RGB diff. Writes side-by-side/diff PNGs.
"""
from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

import numpy as np
from PIL import Image

W, H = 640, 448


def ps2_display_rect(img: Image.Image) -> tuple[int, int, int, int]:
    """Locate the 4:3 display inside a PCSX2 window capture: below the title bar, centred horizontally."""
    w, h = img.size
    # Measured layout (Win10, PCSX2 Qt): title 38 px + bottom border 9 px at 2576x1223; scale with height.
    s = h / 1223.0
    top = round(38 * s)
    bottom = round(9 * s)
    ch = h - top - bottom
    cw = round(ch * 4 / 3)
    x0 = (w - cw) // 2
    return x0, top, x0 + cw, top + ch


def load_ps2(path: Path) -> np.ndarray:
    img = Image.open(path).convert("RGB")
    if img.size != (W, H):
        img = img.crop(ps2_display_rect(img)).resize((W, H), Image.LANCZOS)
    return np.asarray(img, dtype=np.float32)


def load_native(path: Path) -> np.ndarray:
    img = Image.open(path).convert("RGB")
    if img.size != (W, H):
        img = img.resize((W, H), Image.LANCZOS)
    return np.asarray(img, dtype=np.float32)


def _down(a: np.ndarray) -> np.ndarray:
    return a.reshape(a.shape[0] // 2, 2, a.shape[1] // 2, 2, -1).mean(axis=(1, 3))


def _luma(a: np.ndarray) -> np.ndarray:
    return a[..., 0] * 0.299 + a[..., 1] * 0.587 + a[..., 2] * 0.114


def ssim_blocks(x: np.ndarray, y: np.ndarray, b: int = 8) -> np.ndarray:
    hh, ww = (x.shape[0] // b) * b, (x.shape[1] // b) * b
    xb = x[:hh, :ww].reshape(hh // b, b, ww // b, b)
    yb = y[:hh, :ww].reshape(hh // b, b, ww // b, b)
    mx, my = xb.mean(axis=(1, 3)), yb.mean(axis=(1, 3))
    vx, vy = xb.var(axis=(1, 3)), yb.var(axis=(1, 3))
    cov = (xb * yb).mean(axis=(1, 3)) - mx * my
    c1, c2 = (0.01 * 255) ** 2, (0.03 * 255) ** 2
    return ((2 * mx * my + c1) * (2 * cov + c2)) / ((mx * mx + my * my + c1) * (vx + vy + c2))


def shift(a: np.ndarray, dx: int, dy: int) -> np.ndarray:
    out = np.zeros_like(a)
    hs, ws = a.shape[0], a.shape[1]
    out[max(0, dy):hs + min(0, dy), max(0, dx):ws + min(0, dx)] = a[max(0, -dy):hs + min(0, -dy),
                                                                      max(0, -dx):ws + min(0, -dx)]
    return out


def score(nat: np.ndarray, ps2: np.ndarray, search: int = 4) -> dict:
    n2, p2 = _down(nat), _down(ps2)
    nl = _luma(n2)
    best = None
    for dy in range(-search, search + 1, 1):
        for dx in range(-search, search + 1, 1):
            ps = shift(p2, dx, dy)
            m = 6   # ignore borders exposed by the shift
            s = ssim_blocks(nl[m:-m, m:-m], _luma(ps)[m:-m, m:-m])
            r = {"ssim": float(s.mean()), "mad": float(np.abs(n2[m:-m, m:-m] - ps[m:-m, m:-m]).mean()),
                 "dx": dx * 2, "dy": dy * 2, "ssim_map": s}
            if best is None or r["ssim"] > best["ssim"]:
                best = r
    return best


def heat(nat: np.ndarray, ps2: np.ndarray, r: dict, path: Path):
    ps = shift(ps2, r["dx"], r["dy"])
    d = np.abs(nat - ps).mean(axis=2)
    hm = np.clip(d * 3, 0, 255).astype(np.uint8)
    hm_rgb = np.stack([hm, np.zeros_like(hm), 255 - hm], axis=2) * (hm[..., None] > 20) + \
        (np.repeat(_luma(nat)[..., None], 3, axis=2) * 0.35).astype(np.uint8) * (hm[..., None] <= 20)
    row = np.concatenate([nat.astype(np.uint8), ps.astype(np.uint8), hm_rgb.astype(np.uint8)], axis=1)
    Image.fromarray(row).save(path)


def compare(native_dir: Path, ps2_dir: Path, out: Path, threshold: float) -> dict:
    out.mkdir(parents=True, exist_ok=True)
    results = []
    for nf in sorted((native_dir / "shots").glob("*.png")):
        name = nf.stem
        cands = sorted((ps2_dir / "shots").glob(f"{name}@*.png"))
        if not cands:
            results.append({"name": name, "status": "missing_ps2"})
            continue
        nat = load_native(nf)
        best, best_c, best_p = None, None, None
        for c in cands:
            p = load_ps2(c)
            r = score(nat, p)
            if best is None or r["ssim"] > best["ssim"]:
                best, best_c, best_p = r, c, p
        diff_png = out / f"{name}.png"
        heat(nat, best_p, best, diff_png)
        bad_blocks = float((best["ssim_map"] < 0.5).mean())
        results.append({"name": name, "ps2": best_c.name, "ssim": round(best["ssim"], 4), "mad": round(best["mad"], 2),
                        "dx": best["dx"], "dy": best["dy"], "bad_blocks": round(bad_blocks, 4),
                        "status": "ok" if best["ssim"] >= threshold else "MISMATCH", "diff": diff_png.name})
    rep = {"threshold": threshold, "shots": results,
           "mismatches": sum(r["status"] != "ok" for r in results)}
    (out / "video.json").write_text(json.dumps(rep, indent=1))
    return rep


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("native_dir")
    ap.add_argument("ps2_dir")
    ap.add_argument("--out", required=True)
    ap.add_argument("--threshold", type=float, default=0.80)
    a = ap.parse_args()
    rep = compare(Path(a.native_dir), Path(a.ps2_dir), Path(a.out), a.threshold)
    for r in rep["shots"]:
        print(f"{r['status']:10} {r['name']:24} ssim={r.get('ssim')} mad={r.get('mad')} "
              f"off=({r.get('dx')},{r.get('dy')}) {r.get('ps2', '')}")
    return 1 if rep["mismatches"] else 0


if __name__ == "__main__":
    sys.exit(main())
