"""Generates the two content mods of the store from scratch (all artwork and music are original):

  store/src/purple-fleet-decals/   six new decals for the paint screen (replace decal_01/02/03/07/17/19)
  store/src/sonar-title-theme/     a new title screen music (replaces the title stream)

Needs your own game files for the *container* formats only (the decal .bxml wrapper, the BCSTM header template):
  python tools/gen_store_mods.py --update-romfs <dir> --base-romfs <dir>
"""
import argparse
import json
import math
import sys
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageFont

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
from sdmod import bcstm, lmxb, pica5551  # noqa: E402

PURPLE, DEEP, LIGHT, GOLD, DARK = (182, 116, 255), (110, 60, 190), (232, 214, 255), (255, 200, 64), (36, 12, 72)


def font(size, bold=True):
    for name in ("arialbd.ttf" if bold else "arial.ttf", "DejaVuSans-Bold.ttf"):
        for base in ("C:/Windows/Fonts/", ""):
            try:
                return ImageFont.truetype(base + name, size)
            except OSError:
                pass
    return ImageFont.load_default()


# ------------------------------------------------------------------ decals (32x32, 1 bit alpha, outlined pixel art)
def sprite(draw_layers):
    """draw_layers(draw, mask_draw): colour layers (list of (colour, mask Image)) -> RGBA with a dark outline."""
    layers = draw_layers()
    union = Image.new("L", (32, 32), 0)
    for _, m in layers:
        union.paste(255, mask=m)
    outline = union.filter(ImageFilter.MaxFilter(3))
    img = Image.new("RGBA", (32, 32), (0, 0, 0, 0))
    img.paste(DARK + (255,), mask=outline.point(lambda v: 255 if v > 127 else 0))
    for col, m in layers:
        img.paste(col + (255,), mask=m.point(lambda v: 255 if v > 127 else 0))
    a = img.getchannel("A").point(lambda v: 255 if v > 127 else 0)
    img.putalpha(a)
    return img


def layer(fn):
    m = Image.new("L", (32, 32), 0)
    fn(ImageDraw.Draw(m))
    return m


def star():
    pts = []
    for i in range(10):
        r = 13 if i % 2 == 0 else 5.5
        a = -math.pi / 2 + i * math.pi / 5
        pts.append((16 + r * math.cos(a), 17 + r * math.sin(a)))
    return [(GOLD, layer(lambda d: d.polygon(pts, fill=255))),
            (LIGHT, layer(lambda d: d.polygon([(16, 9), (18, 14), (14, 14)], fill=255)))]


def rings():
    def a(d):
        for r in (13, 8):
            d.ellipse([16 - r, 16 - r, 16 + r, 16 + r], outline=255, width=2)
        d.ellipse([14, 14, 18, 18], fill=255)
    return [(PURPLE, layer(a)), (LIGHT, layer(lambda d: d.line([(16, 16), (26, 8)], fill=255, width=2)))]


def submarine():
    hull = layer(lambda d: (d.rounded_rectangle([3, 13, 29, 24], radius=5, fill=255), d.rectangle([13, 8, 20, 14], fill=255)))
    scope = layer(lambda d: (d.rectangle([17, 4, 18, 9], fill=255), d.rectangle([17, 4, 22, 5], fill=255)))
    ports = layer(lambda d: [d.ellipse([7 + 6 * k, 17, 10 + 6 * k, 20], fill=255) for k in range(4)])
    return [(DEEP, hull), (PURPLE, scope), (LIGHT, ports)]


def gear():
    def g(d):
        for k in range(8):
            a = k * math.pi / 4
            x, y = 16 + math.cos(a) * 11, 16 + math.sin(a) * 11
            d.ellipse([x - 3.5, y - 3.5, x + 3.5, y + 3.5], fill=255)
        d.ellipse([6, 6, 26, 26], fill=255)
    hole = layer(lambda d: d.ellipse([12, 12, 20, 20], fill=255))
    base = layer(g)
    base.paste(0, mask=hole)
    return [(GOLD, base)]


def moon():
    def m(d):
        d.ellipse([5, 5, 27, 27], fill=255)
        d.ellipse([11, 2, 31, 24], fill=0)
    return [(PURPLE, layer(m)), (LIGHT, layer(lambda d: (d.rectangle([22, 18, 24, 20], fill=255), d.rectangle([26, 10, 27, 11], fill=255))))]


def bubbles():
    def b(d):
        for x, y, r in ((10, 21, 7), (21, 13, 5), (13, 7, 3), (24, 24, 3)):
            d.ellipse([x - r, y - r, x + r, y + r], outline=255, width=2)
    return [(PURPLE, layer(b)), (LIGHT, layer(lambda d: (d.rectangle([7, 18, 8, 19], fill=255), d.rectangle([19, 11, 20, 11], fill=255))))]


DECALS = {"decal_01": star, "decal_02": rings, "decal_03": submarine, "decal_07": gear, "decal_17": moon, "decal_19": bubbles}


def find(romfs_dirs, rel):
    for d in romfs_dirs:
        p = Path(d) / rel
        if p.is_file():
            return p
    raise SystemExit(f"game file not found: {rel}")


def make_decals(roms):
    out = ROOT / "store" / "src" / "purple-fleet-decals"
    (out / "romfs" / "textures").mkdir(parents=True, exist_ok=True)
    images = []
    for name, fn in DECALS.items():
        img = sprite(fn)
        images.append(img)
        doc = lmxb.parse(find(roms, f"textures/{name}.bxml").read_bytes())
        node = doc.roots[0]
        node.attrs = [(t, n, pica5551.encode_rgba5551(img) if n == "data" else v) for t, n, v in node.attrs]
        (out / "romfs" / "textures" / f"{name}.bxml").write_bytes(lmxb.serialize(doc))
    (out / "mod.json").write_text(json.dumps({
        "schema": 1, "id": "purple-fleet-decals", "name": "Purple Fleet Decals", "version": "1.0.0", "author": "Dizcat",
        "description": "Six new decals for your submarine: star, sonar rings, submarine, gear, crescent moon and bubbles. They take the place of six of the stock decals (01, 02, 03, 07, 17, 19) in the paint screen.",
        "game": {"title_ids": ["00040000000D7E00"]}, "tags": ["paint", "decals"], "icon": 11}, indent=2) + "\n", encoding="utf-8")
    # preview: the six decals on a purple strip
    prev = Image.new("RGB", (128, 64), (30, 12, 62))
    d = ImageDraw.Draw(prev)
    for y in range(64):
        d.line([0, y, 128, y], fill=(int(30 + y * 0.6), int(12 + y * 0.3), int(62 + y * 1.0)))
    for k, im in enumerate(images):
        big = im.resize((40, 40), Image.NEAREST)
        prev.paste(big, (4 + k * 20 if False else 4 + (k % 3) * 41, 2 + (k // 3) * 31), big.resize((40, 40)).getchannel("A")) if False else None
    for k, im in enumerate(images):
        big = im.resize((30, 30), Image.NEAREST)
        prev.paste(big, (6 + (k % 3) * 40, 2 + (k // 3) * 31), big.getchannel("A"))
    prev.paste(Image.new("RGB", (128, 1), PURPLE), (0, 63))
    prev.save(out / "preview.png")
    return out


# ------------------------------------------------------------------ music
RATE = 32728


def adsr(n, a, d, s, r):
    e = np.ones(n)
    na, nd, nr = int(a * RATE), int(d * RATE), int(r * RATE)
    e[:na] = np.linspace(0, 1, na, endpoint=False)
    e[na:na + nd] = np.linspace(1, s, nd, endpoint=False)
    e[na + nd:n - nr] = s
    e[n - nr:] = np.linspace(s, 0, nr)
    return e


def note_hz(n):
    return 440.0 * 2 ** ((n - 69) / 12)


def compose():
    bpm = 100
    beat = 60.0 / bpm
    bar = 4 * beat
    chords = [(57, (57, 60, 64)), (53, (53, 57, 60)), (48, (60, 64, 67)), (55, (55, 59, 62))]       # Am F C G
    bars = 12
    total = int(bars * bar * RATE)
    L = np.zeros(total)
    R = np.zeros(total)
    t_all = np.arange(total) / RATE

    def put(buf, start, sig, gain):
        i = int(start * RATE)
        n = min(len(sig), total - i)
        if n > 0:
            buf[i:i + n] += sig[:n] * gain

    for b in range(bars):
        bass, triad = chords[b % 4]
        t0 = b * bar
        # pad: three detuned saws per note, slow swell
        n = int(bar * RATE)
        tt = np.arange(n) / RATE
        pad = np.zeros(n)
        for nn in triad:
            for det in (-0.004, 0.0, 0.004):
                f = note_hz(nn) * (1 + det)
                pad += 2 * ((tt * f) % 1.0) - 1
        pad *= adsr(n, 0.5, 0.3, 0.8, 0.4) / 9.0
        put(L, t0, pad, 0.55)
        put(R, t0, np.roll(pad, 40), 0.55)
        # bass: root every beat, sine + sub
        for k in range(4):
            nb = int(beat * RATE)
            tb = np.arange(nb) / RATE
            sig = np.sin(2 * np.pi * note_hz(bass - 12) * tb) * adsr(nb, 0.005, 0.1, 0.5, 0.15)
            put(L, t0 + k * beat, sig, 0.5)
            put(R, t0 + k * beat, sig, 0.5)
        # arpeggio: eighth notes up and down the triad, plucky square
        seq = [triad[0] + 12, triad[1] + 12, triad[2] + 12, triad[1] + 24, triad[2] + 12, triad[1] + 12, triad[0] + 12, triad[2]]
        for k, nn in enumerate(seq):
            na = int(beat / 2 * RATE * 1.4)
            ta = np.arange(na) / RATE
            f = note_hz(nn)
            sig = np.sign(np.sin(2 * np.pi * f * ta)) * 0.5 + np.sin(2 * np.pi * f * 2 * ta) * 0.2
            sig *= adsr(na, 0.003, 0.08, 0.25, 0.1)
            pan = 0.5 + 0.35 * math.sin(k * 0.9 + b)
            put(L, t0 + k * beat / 2, sig, 0.22 * (1 - pan) * 1.6)
            put(R, t0 + k * beat / 2, sig, 0.22 * pan * 1.6)
        # kick on 1 and 3, soft sonar ping on the first beat of every second bar
        for k in (0, 2):
            nk = int(0.18 * RATE)
            tk = np.arange(nk) / RATE
            sig = np.sin(2 * np.pi * (50 + 90 * np.exp(-tk * 28)) * tk) * np.exp(-tk * 14)
            put(L, t0 + k * beat, sig, 0.7)
            put(R, t0 + k * beat, sig, 0.7)
        if b % 2 == 0:
            npg = int(1.6 * RATE)
            tp = np.arange(npg) / RATE
            ping = np.sin(2 * np.pi * 1175 * tp) * np.exp(-tp * 3.2)
            put(L, t0, ping, 0.18)
            put(R, t0 + 0.012, ping, 0.18)
    # simple echo for space, then fold the tail back so the loop is seamless
    delay = int(0.375 * RATE)
    for buf in (L, R):
        tail = np.zeros_like(buf)
        tail[delay:] = buf[:-delay] * 0.28
        tail[delay * 2:] += buf[:-delay * 2] * 0.12
        buf += tail
        wrap = buf[-delay * 2:].copy()                      # echoes that run past the end start the loop again
        buf[:0] += 0
    pcm = np.stack([L, R], axis=1)
    pcm /= np.abs(pcm).max()
    pcm *= 0.72
    return (pcm * 32767).astype(np.int16), t_all


def make_music(roms):
    out = ROOT / "store" / "src" / "sonar-title-theme"
    (out / "romfs" / "audiores" / "stream").mkdir(parents=True, exist_ok=True)
    name = "Title_lr.n.327.dspadpcm.bcstm"
    template = bcstm.Template(find(roms, f"audiores/stream/{name}").read_bytes())
    pcm, _ = compose()
    data = bcstm.build(template, pcm, RATE, loop_start=0)
    (out / "romfs" / "audiores" / "stream" / name).write_bytes(data)
    (out / "mod.json").write_text(json.dumps({
        "schema": 1, "id": "sonar-title-theme", "name": "Sonar Title Theme", "version": "1.0.0", "author": "Dizcat",
        "description": "A new title screen music: a 29 second synthwave loop in A minor with a sonar ping, written for this manager. Replaces the original title theme.",
        "game": {"title_ids": ["00040000000D7E00"]}, "tags": ["music", "title"], "icon": 20}, indent=2) + "\n", encoding="utf-8")
    # preview: sonar rings and a waveform
    prev = Image.new("RGB", (128, 64), (20, 8, 42))
    d = ImageDraw.Draw(prev)
    for y in range(64):
        d.line([0, y, 128, y], fill=(int(20 + y * 0.5), int(8 + y * 0.25), int(42 + y * 0.9)))
    for r in (10, 20, 30):
        d.ellipse([96 - r, 32 - r, 96 + r, 32 + r], outline=(182, 116, 255), width=1)
    mono = np.abs(pcm[:, 0].astype(float))
    cols = 70
    for k in range(cols):
        seg = mono[k * len(mono) // cols:(k + 1) * len(mono) // cols]
        h = int(min(26, (seg.mean() / 9000.0) * 26)) + 2
        d.rectangle([8 + k, 32 - h, 8 + k, 32 + h], fill=(220, 190, 255) if k % 2 else (182, 116, 255))
    d.text((8, 3), "SONAR TITLE THEME", font=font(10), fill=(244, 238, 255))
    d.text((8, 52), "synthwave loop - 29 s", font=font(8, False), fill=(190, 150, 255))
    prev.save(out / "preview.png")
    return out, pcm


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--update-romfs", required=True)
    ap.add_argument("--base-romfs", required=True)
    a = ap.parse_args()
    roms = [a.update_romfs, a.base_romfs]
    print("decals ->", make_decals(roms))
    out, pcm = make_music(roms)
    print("music  ->", out, f"{len(pcm) / RATE:.1f} s")


if __name__ == "__main__":
    main()
