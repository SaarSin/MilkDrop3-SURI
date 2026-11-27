"""Independent tempo measurement for the music test samples (not the dance engine's tracker).

Decodes an audio file with ffmpeg to mono 22050 Hz, builds a spectral-flux onset envelope at 100 Hz from ALL the
audio, and estimates the tempo in sliding 8 s windows (every 1 s) by autocorrelation over 60..200 BPM with a
comb over the first beat multiples (so a 4/4 grid scores above its half or double). Also reports the RMS level per
window (breakdowns and drops) and the onset strength (how clear the beat is).

Usage: python tempo_curve.py <audio> [--json out.json]
"""
import glob
import json
import os
import shutil
import subprocess
import sys

import numpy as np


def find_ffmpeg():
    """ffmpeg from the FFMPEG environment variable, the PATH, or a winget install (any *FFmpeg* package)."""
    p = os.environ.get("FFMPEG") or shutil.which("ffmpeg")
    if p:
        return p
    pattern = os.path.join(os.environ.get("LOCALAPPDATA", ""), "Microsoft", "WinGet", "Packages", "*FFmpeg*", "*", "bin",
                           "ffmpeg.exe")
    hits = sorted(glob.glob(pattern))
    if hits:
        return hits[-1]
    raise SystemExit("ffmpeg not found: install it (winget install ffmpeg) or set FFMPEG to ffmpeg.exe")


FFMPEG = find_ffmpeg()
SR = 22050
HOP = SR // 100          # 10 ms
FRAME = 2048
WIN_S, STEP_S = 8.0, 1.0


def decode(path):
    raw = subprocess.run([FFMPEG, "-v", "error", "-i", path, "-ac", "1", "-ar", str(SR), "-f", "f32le", "-"],
                         capture_output=True, check=True).stdout
    return np.frombuffer(raw, dtype=np.float32)


def onset_envelope(x):
    n = 1 + max(0, (len(x) - FRAME) // HOP)
    win = np.hanning(FRAME).astype(np.float32)
    idx = np.arange(FRAME)[None, :] + HOP * np.arange(n)[:, None]
    frames = x[np.clip(idx, 0, len(x) - 1)] * win
    mag = np.abs(np.fft.rfft(frames, axis=1))
    logm = np.log1p(100.0 * mag)
    flux = np.maximum(np.diff(logm, axis=0, prepend=logm[:1]), 0).sum(axis=1)
    rms = np.sqrt((frames ** 2).mean(axis=1))
    return flux, rms


def tempo_at(env):
    e = env - env.mean()
    if not np.any(e):
        return 0.0, 0.0
    ac = np.correlate(e, e, "full")[len(e) - 1:]
    ac /= ac[0]
    best, best_s = 0.0, -1.0
    for bpm in np.arange(60.0, 200.0, 0.5):
        lag = 6000.0 / bpm                      # frames per beat at 100 Hz
        s = 0.0
        for k, w in ((1, 1.0), (2, 0.5), (4, 0.25)):
            L = int(round(lag * k))
            if L < len(ac):
                s += w * ac[L]
        if s > best_s:
            best, best_s = bpm, s
    return best, best_s


def main():
    path = sys.argv[1]
    x = decode(path)
    env, rms = onset_envelope(x)
    dur = len(x) / SR
    out = []
    w, st = int(WIN_S * 100), int(STEP_S * 100)
    for i0 in range(0, max(1, len(env) - w + 1), st):
        seg = env[i0:i0 + w]
        bpm, score = tempo_at(seg)
        out.append({"t": round((i0 + w / 2) / 100.0, 2), "bpm": bpm, "score": round(float(score), 3),
                    "rms_db": round(float(20 * np.log10(rms[i0:i0 + w].mean() + 1e-9)), 1),
                    "onset": round(float(seg.mean()), 2)})
    bpms = np.array([o["bpm"] for o in out])
    print("%s: %.1f s; tempo median %.1f BPM, range %.1f..%.1f" % (path, dur, np.median(bpms), bpms.min(), bpms.max()))
    for o in out:
        print("  t %6.1f  bpm %6.1f  score %.3f  level %6.1f dB  onset %.2f" % (o["t"], o["bpm"], o["score"],
                                                                             o["rms_db"], o["onset"]))
    if "--json" in sys.argv:
        with open(sys.argv[sys.argv.index("--json") + 1], "w") as f:
            json.dump({"file": path, "duration": dur, "windows": out}, f, indent=1)


if __name__ == "__main__":
    main()
