"""Shared helpers for the art generators: purple recoloring and gradients."""
import colorsys

from PIL import Image

PURPLE_SHIFT = 70.0   # degrees: game blue / teal (about 190-215) -> violet (about 260-285)


def hue_to_purple(img):
    """Rotate blue/teal pixels to violet, leave white / black / warm colors alone. Keeps alpha."""
    img = img.convert("RGBA")
    px = img.load()
    w, h = img.size
    for y in range(h):
        for x in range(w):
            r, g, b, a = px[x, y]
            hh, s, v = colorsys.rgb_to_hsv(r / 255, g / 255, b / 255)
            hd = hh * 360
            if s > 0.12 and 150 <= hd <= 250:
                hh = ((hd + PURPLE_SHIFT) % 360) / 360
                r2, g2, b2 = colorsys.hsv_to_rgb(hh, s, v)
                px[x, y] = (round(r2 * 255), round(g2 * 255), round(b2 * 255), a)
    return img


def tint_purple(img, strength=0.85):
    """Grey-scale then tint toward purple (for the neutral steel plate)."""
    img = img.convert("RGBA")
    px = img.load()
    w, h = img.size
    for y in range(h):
        for x in range(w):
            r, g, b, a = px[x, y]
            l = (0.3 * r + 0.59 * g + 0.11 * b) / 255
            pr, pg, pb = 0.62 * l + 0.05, 0.40 * l + 0.03, 1.0 * l
            px[x, y] = (
                round((r / 255 * (1 - strength) + min(1, pr * 1.15) * strength) * 255),
                round((g / 255 * (1 - strength) + min(1, pg * 1.15) * strength) * 255),
                round((b / 255 * (1 - strength) + min(1, pb) * strength) * 255),
                a,
            )
    return img


def gradient(w, h, top, bottom):
    img = Image.new("RGB", (w, h))
    px = img.load()
    for y in range(h):
        t = y / max(1, h - 1)
        c = tuple(int(top[i] + (bottom[i] - top[i]) * t) for i in range(3))
        for x in range(w):
            px[x, y] = c
    return img
