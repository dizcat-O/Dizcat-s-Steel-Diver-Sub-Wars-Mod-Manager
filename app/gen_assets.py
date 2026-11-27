"""Original artwork for the manager: assets/icon.png (48x48), assets/banner.png (256x128), assets/audio.wav."""
import math
import random
import struct
import wave
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

OUT = Path(__file__).resolve().parent / "assets"
OUT.mkdir(exist_ok=True)
TOP, BOT, LIGHT, ACCENT = (74, 36, 140), (22, 8, 46), (244, 238, 255), (190, 130, 255)


def font(size, bold=True):
    for name in ("arialbd.ttf" if bold else "arial.ttf", "DejaVuSans-Bold.ttf"):
        for base in ("C:/Windows/Fonts/", ""):
            try:
                return ImageFont.truetype(base + name, size)
            except OSError:
                pass
    return ImageFont.load_default()


def gradient(w, h):
    im = Image.new("RGB", (w, h))
    px = im.load()
    for y in range(h):
        t = y / (h - 1)
        c = tuple(int(TOP[i] + (BOT[i] - TOP[i]) * t) for i in range(3))
        for x in range(w):
            px[x, y] = c
    return im


def sub(d, cx, cy, s):
    hull, hull2 = (182, 116, 255), (120, 66, 200)
    d.rounded_rectangle([cx - 60 * s, cy - 14 * s, cx + 60 * s, cy + 26 * s], radius=20 * s, fill=hull2)
    d.rounded_rectangle([cx - 60 * s, cy - 14 * s, cx + 60 * s, cy + 20 * s], radius=17 * s, fill=hull)
    d.rounded_rectangle([cx - 16 * s, cy - 36 * s, cx + 22 * s, cy - 8 * s], radius=8 * s, fill=hull)
    d.rectangle([cx + 10 * s, cy - 52 * s, cx + 14 * s, cy - 30 * s], fill=hull2)
    d.rectangle([cx + 10 * s, cy - 52 * s, cx + 26 * s, cy - 48 * s], fill=hull2)
    d.polygon([(cx - 60 * s, cy + 6 * s), (cx - 82 * s, cy - 12 * s), (cx - 82 * s, cy + 26 * s)], fill=hull2)
    for k in range(4):
        x = cx - 30 * s + k * 22 * s
        d.ellipse([x - 5.5 * s, cy + 4 * s - 5.5 * s, x + 5.5 * s, cy + 4 * s + 5.5 * s], fill=(20, 8, 42))
        d.ellipse([x - 3.8 * s, cy + 4 * s - 3.8 * s, x + 3.8 * s, cy + 4 * s + 3.8 * s], fill=(226, 200, 255))


def gear(d, cx, cy, r, fill, hole):
    for k in range(8):
        a = k * math.pi / 4
        x, y = cx + math.cos(a) * r, cy + math.sin(a) * r
        d.ellipse([x - r * 0.28, y - r * 0.28, x + r * 0.28, y + r * 0.28], fill=fill)
    d.ellipse([cx - r * 0.82, cy - r * 0.82, cx + r * 0.82, cy + r * 0.82], fill=fill)
    d.ellipse([cx - r * 0.38, cy - r * 0.38, cx + r * 0.38, cy + r * 0.38], fill=hole)


def bubbles(d, w, h, n, seed):
    r = random.Random(seed)
    for _ in range(n):
        x, y, rad = r.random() * w, r.random() * h, 1 + r.random() * 4
        d.ellipse([x - rad, y - rad, x + rad, y + rad], outline=(210, 180, 255), width=1)


icon = gradient(48, 48).convert("RGBA")
d = ImageDraw.Draw(icon)
bubbles(d, 48, 48, 5, 4)
sub(d, 26, 24, 0.27)
gear(d, 37, 36, 8, (255, 176, 46), (40, 16, 70))
d.text((24, 44), "MODS", font=font(9), fill=LIGHT, anchor="mm")
d.rectangle([0, 0, 47, 47], outline=(150, 100, 220))
icon.convert("RGB").save(OUT / "icon.png")

banner = gradient(256, 128).convert("RGBA")
d = ImageDraw.Draw(banner)
bubbles(d, 256, 128, 22, 9)
sub(d, 170, 66, 0.6)
gear(d, 222, 98, 14, (255, 176, 46), (40, 16, 70))
d.text((14, 20), "DIZCAT'S", font=font(20), fill=LIGHT)
d.text((14, 44), "SDSW Mod Manager", font=font(14), fill=ACCENT)
d.text((14, 66), "mods + community store", font=font(10, False), fill=LIGHT)
banner.convert("RGB").save(OUT / "banner.png")

rate, secs = 22050, 2.0
frames = bytearray()
for i in range(int(rate * secs)):
    t = i / rate
    v = (math.sin(2 * math.pi * 784 * t) + 0.6 * math.sin(2 * math.pi * 1175 * max(0.0, t - 0.15))) * math.exp(-3.0 * t) * 0.4
    fade = min(1.0, (secs - t) / 0.3)
    frames += struct.pack("<h", int(max(-1, min(1, v * fade)) * 20000))
with wave.open(str(OUT / "audio.wav"), "wb") as w:
    w.setnchannels(1)
    w.setsampwidth(2)
    w.setframerate(rate)
    w.writeframes(bytes(frames))
print("assets written")
