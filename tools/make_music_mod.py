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


def tags(path):
    """title / artist / album from the file's tags."""
    r = subprocess.run(["ffprobe", "-v", "error", "-show_entries", "format_tags=title,artist,album", "-of", "json", str(path)], capture_output=True)
    try:
        t = json.loads(r.stdout or b"{}").get("format", {}).get("tags", {})
    except ValueError:
        t = {}
    t = {k.lower(): v for k, v in t.items()}
    return t.get("title", ""), t.get("artist", ""), t.get("album", "")


def pretty_name(path, title, album):
    base = title or re.sub(r"^[0-9\-\. ]+", "", Path(path).stem) or Path(path).stem
    short = re.split(r" - |:", album)[0].strip() if album else ""
    name = f"{base} ({short})" if short and len(base) + len(short) + 3 <= 38 else base
    while len(name.encode("utf-8")) > 39:
        name = name[:-1]
    return name


def title_card(title, album, size=64):
    """A small original picture for a file without cover art: colour from the album, the title written on it."""
    import hashlib
    h = hashlib.sha256((album or title).encode("utf-8")).digest()
    top, bot = tuple(40 + h[i] % 140 for i in range(3)), tuple(15 + h[3 + i] % 70 for i in range(3))
    im = Image.new("RGBA", (size, size))
    d = ImageDraw.Draw(im)
    for y in range(size):
        k = y / (size - 1)
        d.line([(0, y), (size, y)], fill=tuple(int(top[i] + (bot[i] - top[i]) * k) for i in range(3)) + (255,))
    d.rounded_rectangle([0, 0, size - 1, size - 1], radius=6, outline=(240, 240, 255, 255))
    words, lines, cur = (title or "?").split(), [], ""
    for w in words:
        if len(cur) + len(w) + 1 <= 9:
            cur = (cur + " " + w).strip()
        else:
            lines.append(cur)
            cur = w[:9]
    lines.append(cur)
    for i, ln in enumerate(lines[:4]):
        d.text((size // 2, 10 + i * 13), ln, fill=(255, 255, 255, 255), anchor="mt")
    d.text((size // 2, size - 6), "♪", fill=(255, 255, 255, 200), anchor="mb")
    return im


def decode(path, seconds):
    cmd = ["ffmpeg", "-v", "error", "-i", str(path), "-vn", "-af", "loudnorm=I=-16:TP=-1.5:LRA=11", "-ac", "2", "-ar", str(RATE), "-f", "s16le", "-"]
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
        title, artist, album = tags(f)
        art = cover(f)
        if not art:
            art = title_card(title or Path(f).stem, album)
        tracks.append((tid, pretty_name(f, title, album), pcm, data, art))
        print(f"  '{tracks[-1][1]}'  cover: {'from the file' if cover(f) else 'drawn title card'}")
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
        d = out / "options" / "track" / "original"                     # the default: the game's own music, nothing added
        d.mkdir(parents=True)
        (d / "thumb.t3x").write_bytes(preview.to_t3x(title_card("Game's own", "original"), "rgba8888"))
        meta["options"] = [{"id": "track", "name": "Track", "hull": False,
                            "choices": [{"id": "original", "name": "Game's own music", "empty": True}] + [{"id": t[0], "name": t[1]} for t in tracks]}]
    (out / "mod.json").write_text(json.dumps(meta, indent=2) + "\n", encoding="utf-8")
    print(f"{out}  -> copy to sd:/3ds/SDSWModManager/mods/{mid}/")


if __name__ == "__main__":
    main()
