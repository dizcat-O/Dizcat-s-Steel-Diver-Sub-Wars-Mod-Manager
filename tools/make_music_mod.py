"""Turn any audio file into a title screen music mod for your own console (personal use).

  python tools/make_music_mod.py "my song.mp3" --name "My title theme" --update-romfs <dir> --base-romfs <dir> [--out <folder>] [--seconds 120]

The result is a mod folder (mod.json + the stream the game plays). Copy it to  sd:/3ds/SDSWModManager/mods/<id>/  and switch it on in
the Mod Manager. Needs ffmpeg (decodes mp3 / ogg / flac / wav / m4a ...). The game's title music is stereo; the song loops from the start.
Songs you did not make are your own business: do not publish them in the community store.
"""
import argparse
import json
import re
import shutil
import subprocess
import sys
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
from sdmod import bcstm  # noqa: E402

RATE = 32728
STREAM = "Title_lr.n.327.dspadpcm.bcstm"


def find(roms, rel):
    for d in roms:
        p = Path(d) / rel
        if p.is_file():
            return p
    sys.exit(f"game file not found: {rel}")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("audio")
    ap.add_argument("--name", default="My title theme")
    ap.add_argument("--update-romfs", required=True)
    ap.add_argument("--base-romfs", required=True)
    ap.add_argument("--out")
    ap.add_argument("--seconds", type=float, default=0, help="keep only the first N seconds (0 = whole file)")
    ap.add_argument("--loop-start", type=float, default=0, help="second where the loop starts again")
    a = ap.parse_args()
    cmd = ["ffmpeg", "-v", "error", "-i", a.audio, "-ac", "2", "-ar", str(RATE), "-f", "s16le"]
    if a.seconds:
        cmd[3:3] = ["-t", str(a.seconds)]
    cmd.append("-")
    raw = subprocess.run(cmd, check=True, capture_output=True).stdout
    pcm = np.frombuffer(raw, dtype=np.int16).reshape(-1, 2)
    if len(pcm) < RATE:
        sys.exit("the audio is shorter than one second")
    template = bcstm.Template(find([a.update_romfs, a.base_romfs], f"audiores/stream/{STREAM}").read_bytes())
    data = bcstm.build(template, pcm, RATE, loop_start=int(a.loop_start * RATE) // 14 * 14)
    mid = re.sub(r"[^a-z0-9]+", "-", a.name.lower()).strip("-")[:40] or "my-music"
    if len(mid) < 2:
        mid = "my-music"
    out = Path(a.out) if a.out else Path(mid)
    shutil.rmtree(out, ignore_errors=True)
    (out / "romfs" / "audiores" / "stream").mkdir(parents=True)
    (out / "romfs" / "audiores" / "stream" / STREAM).write_bytes(data)
    (out / "mod.json").write_text(json.dumps({
        "schema": 1, "id": mid, "name": a.name, "version": "1.0.0", "author": "me",
        "description": f"Title screen music: {Path(a.audio).name} ({len(pcm) / RATE:.0f} s).",
        "game": {"title_ids": ["00040000000D7E00"]}, "tags": ["music", "title"], "icon": 20}, indent=2) + "\n", encoding="utf-8")
    print(f"{out}  ({len(pcm) / RATE:.1f} s, {len(data) / 1e6:.2f} MB)  -> copy to sd:/3ds/SDSWModManager/mods/{mid}/")


if __name__ == "__main__":
    main()
