"""Compare native vs PCSX2 audio of a parity scenario (numpy + PIL only).

Inputs
  native dir: audio.f32 (interleaved stereo float32, what the miniaudio device played) + timeline.csv
              (`mark` events carry audio_frames = sample index in audio.f32)
  ps2 dir:    audio.wav (16-bit stereo, WASAPI process loopback of PCSX2) + marks.json (mark events with `sample`)
Both sides are 48 kHz.

Per segment (scenario `mark` NAME .. next mark / end; the whole file when there are no common marks):
  lag       envelope cross-correlation (10 ms hop, +-10 s) refines the mark alignment (PS2 marks are wall-clock)
  env_corr  Pearson correlation of the aligned log-RMS envelopes (shape similarity)
  level_db  native - PS2 RMS level
  cents     pitch shift native vs PS2: cross-correlation of the long-term log-frequency spectra (1/96 octave bins,
            60 Hz..10 kHz). +100 cents = native one semitone higher (e.g. a 22050 Hz voice played as 23.4 kHz).
            Only measured when env_corr >= 0.5 (unaligned or different content gives meaningless cents).
  dropouts  native runs >= 20 ms of near-silence (< -60 dBFS) while the aligned PS2 envelope is > -35 dBFS,
            plus exact-zero runs inside otherwise audible native audio (device underruns)
Verdict flags: PITCH (|cents| > 25), DROPOUT (> 60 ms total), LEVEL (|level_db| > 6), SHAPE (env_corr < 0.6),
SILENT (one side silent, the other not). Writes audio.json and one spectrogram PNG per segment (native top, PS2
bottom, same scale).

  python tools/parity/compare_audio.py <native_dir> <ps2_dir> --out <dir>
"""
from __future__ import annotations

import argparse
import csv
import json
import sys
import wave
from pathlib import Path

import numpy as np
from PIL import Image

RATE = 48000
HOP = 480            # 10 ms envelope hop
SIL_DB = -60.0
LOUD_DB = -35.0


def load_native(d: Path) -> tuple[np.ndarray, dict[str, int]]:
    raw = np.fromfile(d / "audio.f32", dtype="<f4")
    raw = raw[: len(raw) // 2 * 2].reshape(-1, 2)
    marks = {}
    tl = d / "timeline.csv"
    if tl.exists():
        for r in csv.DictReader(tl.open()):
            if r["event"] == "mark" and r["name"] not in marks:
                marks[r["name"]] = int(r["audio_frames"])
    return raw.astype(np.float32), marks


def load_ps2(d: Path) -> tuple[np.ndarray, dict[str, int]]:
    with wave.open(str(d / "audio.wav"), "rb") as w:
        n, ch = w.getnframes(), w.getnchannels()
        data = np.frombuffer(w.readframes(n), dtype="<i2").reshape(-1, ch).astype(np.float32) / 32768.0
    marks = {}
    mj = d / "marks.json"
    if mj.exists():
        for m in json.loads(mj.read_text())["marks"]:
            if m["event"] == "mark" and m["name"] not in marks:
                marks[m["name"]] = int(m["sample"])
    return data, marks


def mono(x: np.ndarray) -> np.ndarray:
    return x.mean(axis=1) if x.ndim == 2 else x


def env_db(x: np.ndarray) -> np.ndarray:
    n = len(x) // HOP
    if n == 0:
        return np.zeros(0, np.float32)
    f = x[: n * HOP].reshape(n, HOP)
    return 10 * np.log10((f * f).mean(axis=1) + 1e-12)


def xcorr_lag(a: np.ndarray, b: np.ndarray, max_lag: int) -> int:
    """Lag L (in hops) maximizing overlap Pearson corr(a[t], b[t+L]) with >=50% overlap (or >=200 ms on <0.8s clips)."""
    la, lb = len(a), len(b)
    sh = min(la, lb)
    min_ov = max(20, sh // 2) if sh >= 80 else min(20, sh // 2)
    max_pos = min(max_lag, lb - min_ov)
    max_neg = min(max_lag, la - min_ov)
    if max_pos < 0 and max_neg < 0:
        return 0
    af = a.astype(np.float64)
    bf = b.astype(np.float64)
    n = 1 << int(np.ceil(np.log2(la + lb + 1)))
    c = np.fft.irfft(np.conj(np.fft.rfft(af, n)) * np.fft.rfft(bf, n), n)
    pa = np.r_[0.0, np.cumsum(af)]
    pa2 = np.r_[0.0, np.cumsum(af * af)]
    pb = np.r_[0.0, np.cumsum(bf)]
    pb2 = np.r_[0.0, np.cumsum(bf * bf)]
    pos = np.arange(0, max(0, max_pos) + 1)
    neg = np.arange(-max(0, max_neg), 0)
    lags = np.r_[pos, neg]
    ab = np.r_[c[: len(pos)], c[n - len(neg):] if len(neg) else np.empty(0)]
    sa0 = np.where(lags >= 0, 0, -lags)
    sa1 = np.where(lags >= 0, np.minimum(la, lb - lags), np.minimum(la, lb - lags))
    sb0 = sa0 + lags
    sb1 = sa1 + lags
    ov = np.maximum(sa1 - sa0, 1)
    sum_a = pa[sa1] - pa[sa0]
    sum_a2 = pa2[sa1] - pa2[sa0]
    sum_b = pb[sb1] - pb[sb0]
    sum_b2 = pb2[sb1] - pb2[sb0]
    num = ab - (sum_a * sum_b) / ov
    va = np.maximum(sum_a2 - (sum_a * sum_a) / ov, 0.0)
    vb = np.maximum(sum_b2 - (sum_b * sum_b) / ov, 0.0)
    den = np.sqrt(va * vb)
    corr = np.divide(num, den, out=np.full_like(num, -2.0), where=den > 1e-9)
    return int(lags[int(np.argmax(corr))])


def log_spectrum(x: np.ndarray, nfft: int = 8192) -> np.ndarray:
    """Long-term magnitude spectrum on a log-frequency axis (1/96 octave, 60 Hz .. 10 kHz)."""
    hop = nfft // 2
    win = np.hanning(nfft).astype(np.float32)
    frames = [x[i:i + nfft] * win for i in range(0, max(0, len(x) - nfft), hop)]
    if not frames:
        return np.zeros(0)
    spec = np.abs(np.fft.rfft(np.stack(frames), axis=1)).mean(axis=0)
    freqs = np.fft.rfftfreq(nfft, 1 / RATE)
    grid = 60.0 * 2 ** (np.arange(0, int(96 * np.log2(10000 / 60))) / 96.0)
    return np.log(np.interp(grid, freqs, spec) + 1e-9)


def pitch_cents(a: np.ndarray, b: np.ndarray, max_bins: int = 96 * 2) -> float | None:
    sa, sb = log_spectrum(a), log_spectrum(b)
    if len(sa) == 0 or len(sb) == 0:
        return None
    sa, sb = sa - sa.mean(), sb - sb.mean()
    best, best_k = -1e30, 0
    n = len(sa)
    for k in range(-max_bins, max_bins + 1):
        if k >= 0:
            v = float(np.dot(sa[k:], sb[: n - k])) / (n - k)
        else:
            v = float(np.dot(sa[: n + k], sb[-k:])) / (n + k)
        if v > best:
            best, best_k = v, k
    return best_k * 1200.0 / 96.0   # positive: native spectrum sits higher


def runs(mask: np.ndarray) -> list[tuple[int, int]]:
    out, start = [], None
    for i, m in enumerate(mask):
        if m and start is None:
            start = i
        elif not m and start is not None:
            out.append((start, i))
            start = None
    if start is not None:
        out.append((start, len(mask)))
    return out


def zero_runs(x: np.ndarray, min_len: int) -> list[tuple[int, int]]:
    z = np.abs(x) < 1e-7
    if not z.any():
        return []
    d = np.diff(np.r_[0, z.astype(np.int8), 0])
    s, e = np.where(d == 1)[0], np.where(d == -1)[0]
    return [(int(a), int(b)) for a, b in zip(s, e) if b - a >= min_len]


def spectrogram_png(a: np.ndarray, b: np.ndarray, path: Path, nfft: int = 1024, width: int = 1200):
    def stft(x):
        hop = max(nfft // 4, len(x) // width) if len(x) > nfft else nfft
        win = np.hanning(nfft).astype(np.float32)
        fr = [x[i:i + nfft] * win for i in range(0, max(1, len(x) - nfft), hop)]
        if not fr:
            return np.zeros((nfft // 2 + 1, 1))
        return 20 * np.log10(np.abs(np.fft.rfft(np.stack(fr), axis=1)).T + 1e-6)
    sa, sb = stft(a), stft(b)
    w = max(sa.shape[1], sb.shape[1])

    def img(s):
        s = s[: nfft // 2 * 10 // 24][::-1]   # 0..10 kHz, low freqs at the bottom
        v = np.clip((s + 20) / 80.0, 0, 1)    # -20..60 dB
        rgb = np.stack([np.clip(v * 3 - 1, 0, 1), np.clip(v * 3 - 0.5, 0, 1) * v, np.clip(1.5 - v * 2, 0, 1) * v], axis=2)
        im = Image.fromarray((rgb * 255).astype(np.uint8)).resize((w if s.shape[1] == w else s.shape[1], 200))
        canvas = Image.new("RGB", (w, 200))
        canvas.paste(im, (0, 0))
        return canvas
    out = Image.new("RGB", (w, 404), (255, 255, 255))
    out.paste(img(sa), (0, 0))
    out.paste(img(sb), (0, 204))
    out.resize((min(w, width), 404)).save(path)


def compare_segment(name: str, nat: np.ndarray, ps2: np.ndarray, out: Path) -> dict:
    a, b = mono(nat), mono(ps2)
    ea, eb = env_db(a), env_db(b)
    r: dict = {"name": name, "native_s": round(len(a) / RATE, 2), "ps2_s": round(len(b) / RATE, 2)}
    loud_a, loud_b = (ea > LOUD_DB).mean() if len(ea) else 0, (eb > LOUD_DB).mean() if len(eb) else 0
    r["native_active"], r["ps2_active"] = round(float(loud_a), 3), round(float(loud_b), 3)
    flags = []
    if len(ea) < 20 or len(eb) < 20:
        r["flags"] = ["SHORT"]
        return r
    if ((loud_a < 0.01) != (loud_b < 0.01)) and max(loud_a, loud_b) >= 0.05:
        flags.append("SILENT")
    lag = xcorr_lag(np.maximum(ea, -80), np.maximum(eb, -80), min(1000, len(ea) - 1, len(eb) - 1))
    r["lag_ms"] = lag * 10
    # aligned views: native[t] <-> ps2[t + lag]
    if lag >= 0:
        a2, b2 = a, b[lag * HOP:]
    else:
        a2, b2 = a[-lag * HOP:], b
    n = min(len(a2), len(b2))
    a2, b2 = a2[:n], b2[:n]
    ea2, eb2 = env_db(a2), env_db(b2)
    # 100 ms envelope for SHAPE correlation (immune to +-50 ms PCSX2 SPU2 timestretcher drift on 50 s FMVs)
    h10 = 10
    k10 = len(ea2) // h10
    if k10 >= 2:
        ea10_full = 10 * np.log10((a2[: k10 * HOP * h10].reshape(k10, HOP * h10) ** 2).mean(axis=1) + 1e-12)
        eb10_full = 10 * np.log10((b2[: k10 * HOP * h10].reshape(k10, HOP * h10) ** 2).mean(axis=1) + 1e-12)
        m10 = (ea10_full > LOUD_DB) | (eb10_full > LOUD_DB)
        both_steady = (
            m10.sum() >= 2
            and float(np.maximum(ea10_full[m10], -80).std()) < 2.0
            and float(np.maximum(eb10_full[m10], -80).std()) < 2.0
            and loud_a >= 0.8 and loud_b >= 0.8
        )
    else:
        ea10_full, eb10_full = ea2, eb2
        both_steady = False
    if k10 > 10:
        ea10, eb10 = ea10_full, eb10_full
    else:
        ea10, eb10 = ea2, eb2
    m = (ea10 > LOUD_DB) | (eb10 > LOUD_DB)
    if m.sum() > 10:
        ea_m, eb_m = np.maximum(ea10[m], -80), np.maximum(eb10[m], -80)
        r["env_corr"] = round(float(np.corrcoef(ea_m, eb_m)[0, 1]), 3)
        # Pearson correlation is ill-conditioned when both active 100 ms envelopes are steady/flat (< 2 dB std, e.g. continuous engine roar).
        if r["env_corr"] < 0.6 and not both_steady:
            flags.append("SHAPE")
    rms = lambda x: 10 * np.log10(float((x * x).mean()) + 1e-12)  # noqa: E731
    r["level_db"] = round(rms(a2) - rms(b2), 2)
    if abs(r["level_db"]) > 6 and "SILENT" not in flags and (loud_a >= 0.01 or loud_b >= 0.01):
        flags.append("LEVEL")
    if loud_a > 0.05 and loud_b > 0.05 and r.get("env_corr", 0) >= 0.5 and not both_steady:   # pitch only once aligned
        c = pitch_cents(a2, b2)
        if c is not None:
            r["cents"] = round(c, 1)
            if abs(c) > 25:
                flags.append("PITCH")
    # dropouts: native silent while PS2 is loud (aligned), and exact-zero underrun gaps inside audible audio
    drop = runs((ea2 < SIL_DB) & (eb2 > LOUD_DB))
    drop = [(s, e) for s, e in drop if e - s >= 2]
    zr = [(s, e) for s, e in zero_runs(a, RATE // 100)
          if s > RATE // 10 and e < len(a) - RATE // 10
          and env_db(a[max(0, s - 4800):s]).mean() > LOUD_DB and env_db(a[e:e + 4800]).mean() > LOUD_DB]
    r["dropouts"] = [{"t_s": round(s * HOP / RATE, 2), "ms": (e - s) * 10} for s, e in drop[:20]]
    r["underruns"] = [{"t_s": round(s / RATE, 3), "ms": round((e - s) * 1000 / RATE, 1)} for s, e in zr[:20]]
    r["dropout_ms"] = sum((e - s) * 10 for s, e in drop) + round(sum((e - s) for s, e in zr) * 1000 / RATE)
    if r["dropout_ms"] > 60:
        flags.append("DROPOUT")
    png = out / f"spec_{name}.png"
    spectrogram_png(a2[: RATE * 60], b2[: RATE * 60], png)
    r["spectrogram"] = png.name
    r["flags"] = flags
    return r


def compare(native_dir: Path, ps2_dir: Path, out: Path) -> dict:
    out.mkdir(parents=True, exist_ok=True)
    nat, nm = load_native(native_dir)
    ps2, pm = load_ps2(ps2_dir)
    common = sorted((k for k in nm if k in pm), key=lambda k: nm[k])
    segs = []
    if common:
        for i, k in enumerate(common):
            ne = nm[common[i + 1]] if i + 1 < len(common) else len(nat)
            pe = pm[common[i + 1]] if i + 1 < len(common) else len(ps2)
            segs.append((k, nat[nm[k]:ne], ps2[pm[k]:pe]))
    else:
        segs.append(("all", nat, ps2))
    res = [compare_segment(k, a, b, out) for k, a, b in segs]
    # `stall_*` segments span PS2 disc-load stalls (wall-clock audio capture goes silent while the
    # native port loads instantly); keep the numbers but never flag them.
    for r in res:
        if str(r.get("name", "")).startswith("stall_") and r.get("flags"):
            r["ignored_flags"], r["flags"] = r["flags"], []
    rep = {"segments": res, "mismatches": sum(1 for r in res if r.get("flags")),
           "native_marks": nm, "ps2_marks": pm}
    (out / "audio.json").write_text(json.dumps(rep, indent=1))
    return rep


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("native_dir")
    ap.add_argument("ps2_dir")
    ap.add_argument("--out", required=True)
    a = ap.parse_args()
    rep = compare(Path(a.native_dir), Path(a.ps2_dir), Path(a.out))
    for r in rep["segments"]:
        print(f"{'MISMATCH' if r.get('flags') else 'ok':9} {r['name']:20} {','.join(r.get('flags', [])):18} "
              f"lag={r.get('lag_ms')}ms corr={r.get('env_corr')} level={r.get('level_db')}dB "
              f"cents={r.get('cents')} dropout={r.get('dropout_ms')}ms")
    return 1 if rep["mismatches"] else 0


if __name__ == "__main__":
    sys.exit(main())
