"""Builds the tempo-change test samples from the generated steady ones (Eleven Music keeps one tempo per song, so
ramps and switches are made here): ffmpeg atempo (time-stretch, pitch kept) and short crossfades. No API credits.

Each output gets <name>.mp3 and <name>.plan.json (the exact tempo of every part, the ground truth for the logs).
Usage: python derive.py
"""
import json
import os
import subprocess

from tempo_curve import FFMPEG

HERE = os.path.dirname(os.path.abspath(__file__))
S = os.path.join(HERE, "samples")
XF = 2.0   # crossfade seconds between parts

# name: [(source, source start s, part length s at the target tempo, source bpm, target bpm, filter or None)]
DERIVED = {
    "10-ramp-steps-100-110-120-130": [
        ("01-house-124", 2, 20, 124, 100, None), ("01-house-124", 12, 20, 124, 110, None),
        ("01-house-124", 22, 20, 124, 120, None), ("01-house-124", 32, 20, 124, 130, None)],
    "11-switch-house124-to-hiphop92": [
        ("01-house-124", 2, 30, 124, 124, None), ("03-hiphop-92", 2, 30, 92, 92, None)],
    "12-switch-house124-to-trance138": [
        ("01-house-124", 2, 30, 124, 124, None), ("05-trance-138", 4, 30, 138, 138, None)],
    "13-breakdown-silence-drop-124": [
        ("01-house-124", 2, 24, 124, 124, None),
        ("01-house-124", 26, 14, 124, 124, "highpass=f=500,volume=0.5"),   # breakdown: no kick, no bass
        ("01-house-124", 40, 3, 124, 124, "volume=0.0"),                  # 3 s of silence
        ("01-house-124", 43, 16, 124, 124, "volume=1.3")],                # the drop, louder
    "14-slowdown-130-to-90": [
        ("01-house-124", 2, 15, 124, 130, None), ("01-house-124", 17, 15, 124, 115, None),
        ("03-hiphop-92", 2, 15, 92, 100, None), ("03-hiphop-92", 17, 15, 92, 90, None)],
}


def main():
    for name, parts in DERIVED.items():
        out = os.path.join(S, name + ".mp3")
        args = [FFMPEG, "-y", "-v", "error"]
        chains, plan, t = [], [], 0.0
        for i, (src, start, length, sbpm, tbpm, filt) in enumerate(parts):
            ratio = tbpm / sbpm
            src_len = (length + XF) * ratio                      # source seconds that become length + XF after atempo
            args += ["-ss", str(start), "-t", "%.3f" % src_len, "-i", os.path.join(S, src + ".mp3")]
            f = "[%d:a]aresample=44100,atempo=%.6f" % (i, ratio)
            if filt:
                f += "," + filt
            chains.append(f + "[p%d]" % i)
            plan.append({"part": i + 1, "from_s": round(t, 1), "to_s": round(t + length, 1), "bpm": tbpm,
                         "source": src, "effect": filt or ""})
            t += length
        # chain the crossfades: p0 x p1 -> x1, x1 x p2 -> x2 ...
        last = "p0"
        for i in range(1, len(parts)):
            chains.append("[%s][p%d]acrossfade=d=%.1f:c1=tri:c2=tri[x%d]" % (last, i, XF, i))
            last = "x%d" % i
        args += ["-filter_complex", ";".join(chains), "-map", "[%s]" % last, "-ac", "2", "-b:a", "128k", out]
        subprocess.run(args, check=True)
        with open(os.path.join(S, name + ".plan.json"), "w") as fp:
            json.dump({"name": name, "crossfade_s": XF, "parts": plan}, fp, indent=1)
        print("built %s: %s" % (name, " | ".join("%g-%gs %g BPM%s" % (p["from_s"], p["to_s"], p["bpm"],
                                                                     " (" + p["effect"] + ")" if p["effect"] else "")
                                                    for p in plan)))


if __name__ == "__main__":
    main()
