"""Generates the "Title Music" store mod: one mod with an option that picks the title screen music (all tracks are original,
synthesized here; nothing of the game's audio is kept except the BCSTM container header used as a template).

  python tools/gen_title_music.py --update-romfs <dir> --base-romfs <dir>

Want your own song instead? tools/make_music_mod.py turns any audio file into a mod for personal use.
"""
import argparse
import hashlib
import json
import math
import shutil
import sys
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
from sdmod import bcstm  # noqa: E402
import gen_store_mods as g  # noqa: E402

RATE = g.RATE
STREAM = "Title_lr.n.327.dspadpcm.bcstm"


class Track:
    def __init__(self, seconds):
        self.total = int(seconds * RATE)
        self.L = np.zeros(self.total)
        self.R = np.zeros(self.total)

    def put(self, start, sig, gain=1.0, pan=0.5):
        i = int(start * RATE)
        n = min(len(sig), self.total - i)
        if n > 0:
            self.L[i:i + n] += sig[:n] * gain * (1 - pan) * 2 * 0.5
            self.R[i:i + n] += sig[:n] * gain * pan * 2 * 0.5

    def finish(self, echo=0.0, delay=0.3):
        if echo:
            d = int(delay * RATE)
            for buf in (self.L, self.R):
                tail = np.zeros_like(buf)
                tail[d:] = buf[:-d] * echo
                tail[2 * d:] += buf[:-2 * d] * echo * 0.45
                buf += tail
        pcm = np.stack([self.L, self.R], axis=1)
        pcm /= np.abs(pcm).max()
        return (pcm * 0.72 * 32767).astype(np.int16)


def t(n):
    return np.arange(n) / RATE


def square(f, tt, duty=0.5):
    return np.where((tt * f) % 1.0 < duty, 1.0, -1.0)


def tri(f, tt):
    return 2 * np.abs(2 * ((tt * f) % 1.0) - 1) - 1


def saw(f, tt):
    return 2 * ((tt * f) % 1.0) - 1


def hz(n):
    return g.note_hz(n)


def env(n, a, d, s, r):
    return g.adsr(n, a, d, s, r)


# ------------------------------------------------------------------ the tracks
def chiptune():
    bpm = 140
    beat = 60 / bpm
    bar = 4 * beat
    bars = 16
    tr = Track(bars * bar)
    prog = [(48, (60, 64, 67)), (45, (57, 60, 64)), (41, (53, 57, 60)), (43, (55, 59, 62))]       # C Am F G
    melody = [  # 8 eighth notes per bar, semitone offsets over the chord's top note (None = rest)
        [12, 7, 12, 14, 12, 7, 4, 7], [12, 9, 12, 16, 14, 12, 9, 12], [12, 9, 12, 14, 16, 14, 12, 9], [14, 11, 14, 17, 16, 14, 11, 7],
    ]
    for b in range(bars):
        root, triad = prog[b % 4]
        t0 = b * bar
        lead = melody[b % 4]
        for k, off in enumerate(lead):
            if off is None:
                continue
            n = int(beat / 2 * RATE * 0.9)
            tt = t(n)
            sig = square(hz(triad[2] + off - 12 + 12), tt, 0.25) * env(n, 0.002, 0.04, 0.55, 0.03)
            tr.put(t0 + k * beat / 2, sig, 0.30, 0.42)
        for k in range(8):                                       # triangle bass, root / fifth
            n = int(beat / 2 * RATE)
            tt = t(n)
            note = root if k % 2 == 0 else root + 7
            tr.put(t0 + k * beat / 2, tri(hz(note), tt) * env(n, 0.003, 0.05, 0.7, 0.04), 0.55, 0.5)
        for k in range(8):                                       # noise hat
            n = int(0.05 * RATE)
            rng = np.random.default_rng(b * 8 + k)
            tr.put(t0 + k * beat / 2, rng.uniform(-1, 1, n) * np.exp(-t(n) * 60), 0.16 if k % 2 else 0.1, 0.62)
        for k in (0, 2):                                         # kick
            n = int(0.14 * RATE)
            tt = t(n)
            tr.put(t0 + k * beat, np.sin(2 * np.pi * (45 + 100 * np.exp(-tt * 30)) * tt) * np.exp(-tt * 16), 0.7)
        n = int(0.09 * RATE)                                     # snare on 2 and 4
        for k in (1, 3):
            rng = np.random.default_rng(1000 + b * 4 + k)
            tr.put(t0 + k * beat, rng.uniform(-1, 1, n) * np.exp(-t(n) * 30), 0.3)
    return tr.finish(0.12, 0.21)


def harbor():
    bpm = 72
    beat = 60 / bpm
    bar = 4 * beat
    bars = 8
    tr = Track(bars * bar)
    prog = [(38, (62, 66, 69, 73)), (35, (59, 62, 66, 69)), (43, (59, 62, 67, 71)), (33, (57, 61, 64, 68))]       # D, Bm7, G, A
    for b in range(bars):
        root, notes = prog[b % 4]
        t0 = b * bar
        n = int(bar * RATE * 1.15)
        tt = t(n)
        pad = np.zeros(n)
        for nn in notes:
            for det in (-0.003, 0.003):
                pad += np.sin(2 * np.pi * hz(nn) * (1 + det) * tt)
        pad *= env(n, 1.2, 0.6, 0.75, 1.2) / 8.0
        tr.put(t0, pad, 0.9, 0.5)
        n = int(bar * RATE)
        tr.put(t0, np.sin(2 * np.pi * hz(root) * t(n)) * env(n, 0.3, 0.4, 0.7, 0.6), 0.45)
        pattern = [0, 1, 2, 3, 2, 1, 2, 3]                       # bell arpeggio, one note per half beat
        for k, idx in enumerate(pattern):
            nb = int(2.2 * RATE)
            tb = t(nb)
            f = hz(notes[idx] + 12)
            sig = (np.sin(2 * np.pi * f * tb) + 0.35 * np.sin(2 * np.pi * f * 2.76 * tb) * np.exp(-tb * 5)) * np.exp(-tb * 1.7)
            tr.put(t0 + k * beat / 2, sig, 0.26, 0.3 + 0.4 * ((k % 4) / 3))
        if b % 2 == 0:                                           # slow wave swell
            nw = int(bar * 2 * RATE)
            rng = np.random.default_rng(7 + b)
            sw = rng.uniform(-1, 1, nw) * np.sin(np.pi * np.arange(nw) / nw) ** 2
            tr.put(t0, np.convolve(sw, np.ones(60) / 60, mode="same"), 0.22, 0.5)
    return tr.finish(0.35, 0.55)


def deep():
    bpm = 90
    beat = 60 / bpm
    bar = 4 * beat
    bars = 12
    tr = Track(bars * bar)
    prog = [(40, (52, 55, 59)), (36, (48, 52, 55)), (38, (50, 54, 57)), (40, (52, 55, 59))]       # Em C D Em
    for b in range(bars):
        root, notes = prog[b % 4]
        t0 = b * bar
        n = int(bar * RATE * 1.1)
        tt = t(n)
        pad = np.zeros(n)
        for nn in notes:
            pad += tri(hz(nn), tt) + 0.5 * saw(hz(nn) * 1.003, tt) * 0.4
        pad *= env(n, 0.8, 0.4, 0.8, 0.6) / 6.0
        tr.put(t0, pad, 0.8, 0.5)
        for k in range(4):                                       # low pulse, every beat
            nb = int(beat * RATE * 0.9)
            tb = t(nb)
            tr.put(t0 + k * beat, np.sin(2 * np.pi * hz(root - 12) * tb) * env(nb, 0.01, 0.12, 0.45, 0.2), 0.7)
        if b >= 2:                                               # a hanging fifth that drifts left and right
            nb = int(bar * RATE)
            tb = t(nb)
            sig = np.sin(2 * np.pi * hz(root + 19) * tb) * env(nb, 0.4, 0.3, 0.5, 0.5)
            tr.put(t0, sig, 0.16, 0.5 + 0.4 * math.sin(b))
        if b % 2 == 1:                                           # ping from far away
            np_ = int(2.4 * RATE)
            tp = t(np_)
            ping = np.sin(2 * np.pi * 988 * tp) * np.exp(-tp * 2.6)
            tr.put(t0 + beat, ping, 0.2, 0.25)
            tr.put(t0 + beat + 0.05, ping, 0.08, 0.8)
    return tr.finish(0.3, 0.5)


def sonar():
    pcm, _ = g.compose()
    return pcm


TRACKS = {
    "sonar": ("Sonar synthwave", sonar), "chiptune": ("Chiptune quest", chiptune),
    "harbor": ("Calm harbor", harbor), "deep": ("Deep pressure", deep),
}


def thumb(pcm, color):
    im = Image.new("RGBA", (32, 32), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    d.rounded_rectangle([0, 0, 31, 31], radius=5, fill=(20, 8, 42, 255), outline=color + (255,))
    mono = np.abs(pcm[:, 0].astype(float))
    step = max(1, len(mono) // 28)
    for x in range(28):
        seg = mono[x * step:(x + 1) * step]
        h = int(min(12, seg.mean() / 9000.0 * 12)) + 1
        d.line([2 + x, 16 - h, 2 + x, 16 + h], fill=color + (255,))
    return im


REPO_RAW = "https://raw.githubusercontent.com/dizcat-O/Dizcat-s-Steel-Diver-Sub-Wars-Mod-Manager/main"


def original_thumb():
    im = Image.new("RGBA", (32, 32), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    d.rounded_rectangle([0, 0, 31, 31], radius=5, fill=(20, 8, 42, 255), outline=(190, 190, 190, 255))
    d.text((16, 16), "GAME", font=g.font(9), fill=(230, 230, 230, 255), anchor="mm")
    return im


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--update-romfs", required=True)
    ap.add_argument("--base-romfs", required=True)
    a = ap.parse_args()
    template = bcstm.Template(g.find([a.update_romfs, a.base_romfs], f"audiores/stream/{STREAM}").read_bytes())
    out = ROOT / "store" / "src" / "title-music"
    assets = ROOT / "store" / "assets" / "title-music"
    shutil.rmtree(out, ignore_errors=True)
    shutil.rmtree(assets, ignore_errors=True)
    assets.mkdir(parents=True)
    colors = {"sonar": g.PURPLE, "chiptune": g.GOLD, "harbor": (120, 200, 255), "deep": (255, 120, 160)}
    previews = []
    choices = [{"id": "original", "name": "Game's own music", "empty": True}]
    d = out / "options" / "track" / "original"
    d.mkdir(parents=True)
    original_thumb().save(d / "thumb.png")
    for key, (name, fn) in TRACKS.items():
        pcm = fn()
        data = bcstm.build(template, pcm, RATE, loop_start=0)
        sha = hashlib.sha256(data).hexdigest()
        fname = f"{key}-{sha[:12]}.bcstm"                     # the hash in the name: a CDN can never serve an older copy
        (assets / fname).write_bytes(data)
        d = out / "options" / "track" / key
        d.mkdir(parents=True)
        thumb(pcm, colors[key]).save(d / "thumb.png")
        choices.append({"id": key, "name": name, "remote": {"path": f"audiores/stream/{STREAM}", "url": f"{REPO_RAW}/store/assets/title-music/{fname}",
                                                           "sha256": sha, "size": len(data)}})
        previews.append((key, name, pcm))
        print(key, f"{len(pcm) / RATE:.1f} s, {len(data) / 1e6:.2f} MB")
    (out / "mod.json").write_text(json.dumps({
        "schema": 1, "id": "title-music", "name": "Title Music", "version": "1.1.0", "author": "Dizcat",
        "description": "Pick the music of the title screen (Y on the mod): sonar synthwave, chiptune quest, calm harbor or deep pressure. "
                       "A track is only downloaded (about 1 MB) when you pick it. All tracks are original. For your own songs see tools/make_music_mod.py.",
        "game": {"title_ids": ["00040000000D7E00"]}, "tags": ["music", "title"], "icon": 20,
        "options": [{"id": "track", "name": "Track", "hull": False, "choices": choices}]}, indent=2) + "\n", encoding="utf-8")
    prev = Image.new("RGB", (128, 64), (20, 8, 42))
    dr = ImageDraw.Draw(prev)
    for k, (key, name, pcm) in enumerate(previews):
        th = thumb(pcm, colors[key]).resize((28, 28))
        prev.paste(th, (6 + k * 30, 6), th.getchannel("A"))
    dr.text((8, 40), "TITLE MUSIC", font=g.font(12), fill=(244, 238, 255))
    dr.text((8, 54), "4 original tracks, downloaded on pick", font=g.font(8, False), fill=(190, 150, 255))
    prev.paste(Image.new("RGB", (128, 1), g.PURPLE), (0, 63))
    prev.save(out / "preview.png")
    print(out)


if __name__ == "__main__":
    main()
