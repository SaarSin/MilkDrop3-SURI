"""Adds the music runs to a dance preview folder (the one tools/dance-preview.ps1 builds).

For each samples/<name>.mp3 (next to this script): decodes the left channel (what MilkDrop analyses) to 32-bit float mono
44100 Hz, runs `unit_tests.exe --dance-music` (the engine fed exactly as MilkDrop feeds it) and writes
  <out>/preview-engine-music-<n>.json   one engine run per sample; "audio" = music/<name>.mp3, played in sync
  <out>/music/<name>.mp3                the music the viewer plays (Beat = Music)
  <out>/music-logs/<name>.engine-log.csv  per second: tracker tempo / confidence, clock mode / tempo, state, style, phrase
and appends the runs to <out>/preview-engines.json (the synthetic runs stay first).

Usage: python prepare.py [<repo root> [<out dir>]]   (defaults: this repo, <repo>/build/dance-preview)
"""
import glob
import json
import os
import shutil
import subprocess
import sys

from tempo_curve import FFMPEG

HERE = os.path.dirname(os.path.abspath(__file__))


def main():
    repo = os.path.abspath(sys.argv[1]) if len(sys.argv) > 1 else os.path.normpath(os.path.join(HERE, "..", "..", ".."))
    out = os.path.abspath(sys.argv[2]) if len(sys.argv) > 2 else os.path.join(repo, "build", "dance-preview")
    music = os.path.join(repo, "tools", "dance-lab", "music", "samples")
    exe = os.path.join(repo, "build", "tests", "Release", "unit_tests.exe")
    if not os.path.exists(exe):
        raise SystemExit("build the unit tests first: " + exe)
    os.makedirs(os.path.join(out, "music"), exist_ok=True)
    os.makedirs(os.path.join(out, "music-logs"), exist_ok=True)
    for old in glob.glob(os.path.join(out, "preview-engine-music-*.json")):
        os.remove(old)
    lst = os.path.join(out, "preview-engines.json")
    files = json.load(open(lst))["files"] if os.path.exists(lst) else []
    files = [f for f in files if not f.startswith("preview-engine-music-")]
    if not os.path.exists(os.path.join(out, "index.html")):
        shutil.copyfile(os.path.join(repo, "docs", "dance", "preview", "index.html"), os.path.join(out, "index.html"))
        shutil.copyfile(os.path.join(repo, "content", "models", "skeleton", "skeleton-30k-slim.glb"), os.path.join(out, "model.glb"))
    if not os.path.exists(os.path.join(out, "preview.json")):
        with open(os.path.join(out, "preview.json"), "w") as f:
            json.dump({"format": 2, "model": "skeleton-30k-slim.glb", "activity": 0.65, "clips": []}, f)
    names = sorted(os.path.basename(p)[:-4] for p in glob.glob(os.path.join(music, "*.mp3")))
    for n, name in enumerate(names):
        mp3 = os.path.join(music, name + ".mp3")
        f32 = os.path.join(out, name + ".f32")
        subprocess.run([FFMPEG, "-y", "-v", "error", "-i", mp3, "-af", "pan=mono|c0=c0", "-ar", "44100", "-f", "f32le", f32],
                       check=True)
        shutil.copyfile(mp3, os.path.join(out, "music", name + ".mp3"))
        run = "preview-engine-music-%d.json" % n
        r = subprocess.run([exe, "--dance-music", f32, os.path.join(out, run),
                            os.path.join(out, "music-logs", name + ".engine-log.csv"), "Music: " + name,
                            "music/" + name + ".mp3"], capture_output=True, text=True)
        os.remove(f32)
        if r.returncode != 0:
            print("FAILED", name, r.stdout, r.stderr)
            continue
        files.append(run)
        print("music run %-36s -> %s" % (name, run))
    with open(lst, "w") as f:
        json.dump({"files": files}, f)
    print("%s: %d runs (%d music)" % (out, len(files), sum(1 for f in files if "music" in f)))


if __name__ == "__main__":
    main()
