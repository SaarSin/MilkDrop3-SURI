"""Generates the music test samples listed in samples.json with the ElevenLabs Music API (POST /v1/music).

The key is read from ~/.elevenlabs_key (never printed or written elsewhere; it needs the music_generation
permission). The samples live in samples/ next to this script, listed by samples/samples.json; existing files are
skipped.
Usage: python generate.py [sample name ...]
"""
import json
import os
import sys
import urllib.error
import urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "samples")
URL = "https://api.elevenlabs.io/v1/music?output_format=mp3_44100_128"


def main():
    key = open(os.path.expanduser("~/.elevenlabs_key"), encoding="utf-8").read().strip()
    spec = json.load(open(os.path.join(OUT, "samples.json"), encoding="utf-8"))
    os.makedirs(OUT, exist_ok=True)
    only = set(sys.argv[1:])
    total_ms = 0
    for s in spec["samples"]:
        if only and s["name"] not in only:
            continue
        mp3 = os.path.join(OUT, s["name"] + ".mp3")
        if os.path.exists(mp3):
            print("skip (exists):", s["name"])
            continue
        if "plan" in s:
            body = {"composition_plan": s["plan"], "model_id": "music_v1", "respect_sections_durations": True}
            length = sum(x["duration_ms"] for x in s["plan"]["sections"])
        else:
            body = {"prompt": s["prompt"], "music_length_ms": s["length_ms"], "force_instrumental": True}
            length = s["length_ms"]
        req = urllib.request.Request(URL, data=json.dumps(body).encode(), method="POST",
                                     headers={"xi-api-key": key, "Content-Type": "application/json"})
        print("generating %s (%d s) ..." % (s["name"], length // 1000), flush=True)
        try:
            with urllib.request.urlopen(req, timeout=600) as r:
                data = r.read()
        except urllib.error.HTTPError as e:
            print("  FAILED http %d: %s" % (e.code, e.read().decode(errors="replace")[:400]), flush=True)
            continue
        with open(mp3, "wb") as f:
            f.write(data)
        total_ms += length
        print("  ok: %d bytes" % len(data), flush=True)
    print("generated %.1f min of music (about %d credits at 900 per minute)" % (total_ms / 60000, total_ms / 60000 * 900))


if __name__ == "__main__":
    main()
