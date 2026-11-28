"""Turn your own audio files into a title screen music mod (personal use).

  one song:    python tools/make_music_mod.py "song.mp3" --name "My title theme" --update-romfs <dir> --base-romfs <dir>
  many songs:  python tools/make_music_mod.py a.mp3 b.ogg c.flac --name "My music" --update-romfs <dir> --base-romfs <dir>

With several files the mod has a "Track" option: press Y on the mod in the Mod Manager to pick the song. Copy the resulting folder to
sd:/3ds/SDSWModManager/mods/<id>/ and switch the mod on. Needs ffmpeg (mp3, ogg, flac, wav, m4a ...) and tex3ds (devkitPro) for the
chooser pictures. The game's title music is stereo and loops from the start (or from --loop-start seconds). The album cover embedded in each file (mp3 / m4a / flac
tags) becomes the picture of the track in the chooser; files without one get a waveform. Only the track you pick is copied to the game.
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
from PIL import Image, ImageDraw

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
from sdmod import bcstm, preview  # noqa: E402

RATE = 32728
STREAM = "Title_lr.n.327.dspadpcm.bcstm"


def find(roms, rel):
    for d in roms:
        p = Path(d) / rel
        if p.is_file():
            return p
    sys.exit(f"game file not found: {rel}")


def decode(path, seconds):
    cmd = ["ffmpeg", "-v", "error", "-i", str(path), "-ac", "2", "-ar", str(RATE), "-f", "s16le", "-"]
    if seconds:
        cmd[3:3] = ["-t", str(seconds)]
    raw = subprocess.run(cmd, check=True, capture_output=True).stdout
    pcm = np.frombuffer(raw, dtype=np.int16).reshape(-1, 2)
    if len(pcm) < RATE:
        sys.exit(f"{path}: shorter than one second")
    return pcm


def cover(path, size=64):
    """The picture embedded in the audio file (album cover), cropped square, or None."""
    import tempfile
    with tempfile.TemporaryDirectory() as td:
        out = Path(td) / "cover.png"
        r = subprocess.run(["ffmpeg", "-v", "error", "-i", str(path), "-an", "-frames:v", "1", "-vf",
                            f"scale={size}:{size}:force_original_aspect_ratio=increase,crop={size}:{size}", "-y", str(out)], capture_output=True)
        if r.returncode == 0 and out.is_file():
            return Image.open(out).convert("RGBA").copy()
    return None


def slug(text, fallback):
    s = re.sub(r"[^a-z0-9]+", "-", text.lower()).strip("-")[:40]
    return s if len(s) >= 2 else fallback


def thumb(pcm):
    im = Image.new("RGBA", (32, 32), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    d.rounded_rectangle([0, 0, 31, 31], radius=5, fill=(20, 8, 42, 255), outline=(182, 116, 255, 255))
    mono = np.abs(pcm[:, 0].astype(float))
    step = max(1, len(mono) // 28)
    for x in range(28):
        seg = mono[x * step:(x + 1) * step]
        h = int(min(12, seg.mean() / 9000.0 * 12)) + 1
        d.line([2 + x, 16 - h, 2 + x, 16 + h], fill=(182, 116, 255, 255))
    return im


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("audio", nargs="+")
    ap.add_argument("--name", default="My title music")
    ap.add_argument("--update-romfs", required=True)
    ap.add_argument("--base-romfs", required=True)
    ap.add_argument("--out")
    ap.add_argument("--seconds", type=float, default=0, help="keep only the first N seconds of each file (0 = whole file)")
    ap.add_argument("--loop-start", type=float, default=0, help="second where the loop starts again")
    a = ap.parse_args()
    template = bcstm.Template(find([a.update_romfs, a.base_romfs], f"audiores/stream/{STREAM}").read_bytes())
    mid = slug(a.name, "my-music")
    out = Path(a.out) if a.out else Path(mid)
    shutil.rmtree(out, ignore_errors=True)
    loop = int(a.loop_start * RATE) // 14 * 14
    tracks = []
    for n, f in enumerate(a.audio):
        pcm = decode(f, a.seconds)
        data = bcstm.build(template, pcm, RATE, loop_start=loop)
        tid = slug(Path(f).stem, f"track-{n + 1}")
        while any(t[0] == tid for t in tracks):
            tid += "-x"
        art = cover(f)
        tracks.append((tid, Path(f).stem[:38], pcm, data, art))
        print(f"  cover: {'from the file' if art else 'none, drawing a waveform'}")
        print(f"{Path(f).name}: {len(pcm) / RATE:.1f} s, {len(data) / 1e6:.2f} MB")
    meta = {"schema": 1, "id": mid, "name": a.name, "version": "1.0.0", "author": "me",
            "description": "Title screen music from my own audio files.", "game": {"title_ids": ["00040000000D7E00"]},
            "tags": ["music", "title"], "icon": 20}
    if len(tracks) == 1:
        d = out / "romfs" / "audiores" / "stream"
        d.mkdir(parents=True)
        (d / STREAM).write_bytes(tracks[0][3])
    else:
        for tid, name, pcm, data, art in tracks:
            d = out / "options" / "track" / tid
            (d / "romfs" / "audiores" / "stream").mkdir(parents=True)
            (d / "romfs" / "audiores" / "stream" / STREAM).write_bytes(data)
            (d / "thumb.t3x").write_bytes(preview.to_t3x(art if art else thumb(pcm), "rgba8888"))
        meta["options"] = [{"id": "track", "name": "Track", "hull": False, "choices": [{"id": t[0], "name": t[1]} for t in tracks]}]
    (out / "mod.json").write_text(json.dumps(meta, indent=2) + "\n", encoding="utf-8")
    print(f"{out}  -> copy to sd:/3ds/SDSWModManager/mods/{mid}/")


if __name__ == "__main__":
    main()
