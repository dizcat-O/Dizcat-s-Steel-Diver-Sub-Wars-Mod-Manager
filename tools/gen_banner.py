"""Restyle the game's own Home-menu icon and banner: same pictures, recolored purple, with "Dizcat's" lettering.

  python gen/gen_banner.py --exefs <dir with banner.bin and icon.bin from your own copy of the game>

Writes assets/icon.png (48x48) and assets/banner.bnr (3D banner, CBMD). The Makefile uses app/assets/banner.bnr when present.
Needs app/assets/audio.wav (app/gen_assets.py) and tools/bannertool for the banner jingle. These outputs contain the game's
artwork and are git-ignored.
"""
import argparse
import colorsys
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

sys.path.insert(0, str(Path(__file__).resolve().parent))
import pica_tex  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
ASSETS = ROOT / "app" / "assets"
BANNERTOOL = ROOT / "tools" / "bin" / "bannertool" / "bannertool-1.2.3-windows" / "bannertool.exe"
TARGET_HUE = 272.0
TEXT = "DIZCAT'S SDSW MOD MANAGER"


def font(size, bold=True):
    for name in ("arialbd.ttf" if bold else "arial.ttf", "DejaVuSans-Bold.ttf"):
        for base in ("C:/Windows/Fonts/", ""):
            try:
                return ImageFont.truetype(base + name, size)
            except OSError:
                pass
    return ImageFont.load_default()


# ---------------------------------------------------------------- LZ11
def lz11_decompress(d):
    assert d[0] == 0x11
    n = d[1] | d[2] << 8 | d[3] << 16
    p, out = 4, bytearray()
    while len(out) < n:
        flags = d[p]
        p += 1
        for i in range(8):
            if len(out) >= n:
                break
            if flags & (0x80 >> i):
                a = d[p]
                t = a >> 4
                if t == 0:
                    cnt, disp, p = ((a & 15) << 4 | d[p + 1] >> 4) + 0x11, ((d[p + 1] & 15) << 8 | d[p + 2]) + 1, p + 3
                elif t == 1:
                    cnt, disp, p = ((a & 15) << 12 | d[p + 1] << 4 | d[p + 2] >> 4) + 0x111, ((d[p + 2] & 15) << 8 | d[p + 3]) + 1, p + 4
                else:
                    cnt, disp, p = t + 1, ((a & 15) << 8 | d[p + 1]) + 1, p + 2
                for _ in range(cnt):
                    out.append(out[-disp])
            else:
                out.append(d[p])
                p += 1
    return bytes(out)


def lz11_compress(data):
    n = len(data)
    out = bytearray([0x11, n & 255, (n >> 8) & 255, (n >> 16) & 255])
    table = {}
    pos = 0
    while pos < n:
        flag_pos = len(out)
        out.append(0)
        flags = 0
        for i in range(8):
            if pos >= n:
                break
            best_len, best_disp = 0, 0
            if pos + 3 <= n:
                key = data[pos:pos + 3]
                for cand in reversed(table.get(key, [])[-24:]):
                    disp = pos - cand
                    if disp > 4096:
                        break
                    l = 3
                    maxl = min(0x10110, n - pos)
                    while l < maxl and data[cand + l] == data[pos + l]:
                        l += 1
                    if l > best_len:
                        best_len, best_disp = l, disp
                        if l >= 0x110:
                            break
            if best_len >= 3:
                flags |= 0x80 >> i
                d1 = best_disp - 1
                if best_len <= 16:
                    out += bytes([((best_len - 1) << 4) | (d1 >> 8), d1 & 255])
                elif best_len <= 0x110:
                    c = best_len - 0x11
                    out += bytes([c >> 4, ((c & 15) << 4) | (d1 >> 8), d1 & 255])
                else:
                    c = best_len - 0x111
                    out += bytes([0x10 | (c >> 12), (c >> 4) & 255, ((c & 15) << 4) | (d1 >> 8), d1 & 255])
                step = best_len
            else:
                out.append(data[pos])
                step = 1
            for k in range(pos, min(pos + step, n - 2)):
                lst = table.setdefault(data[k:k + 3], [])
                lst.append(k)
                if len(lst) > 48:
                    del lst[:24]
            pos += step
        out[flag_pos] = flags
    return bytes(out)


# ---------------------------------------------------------------- recoloring
def dominant_hue(img):
    sx = sy = 0.0
    import math
    for r, g, b, a in img.convert("RGBA").getdata():
        if a < 128:
            continue
        h, s, v = colorsys.rgb_to_hsv(r / 255, g / 255, b / 255)
        if s > 0.3 and v > 0.25:
            sx += math.cos(h * 6.2832) * s
            sy += math.sin(h * 6.2832) * s
    if sx == sy == 0:
        return TARGET_HUE
    return (math.degrees(math.atan2(sy, sx)) + 360) % 360


def to_purple(img):
    """Move every colored pixel to the purple hue; black, white and grey stay as they are."""
    img = img.convert("RGBA")
    shift = TARGET_HUE - dominant_hue(img)
    px = img.load()
    for y in range(img.height):
        for x in range(img.width):
            r, g, b, a = px[x, y]
            h, s, v = colorsys.rgb_to_hsv(r / 255, g / 255, b / 255)
            if s > 0.08:
                h = ((h * 360 + shift) % 360) / 360
                r2, g2, b2 = colorsys.hsv_to_rgb(h, s, v)
                px[x, y] = (round(r2 * 255), round(g2 * 255), round(b2 * 255), a)
    return img


def duotone(img):
    """Luminance -> dark violet / violet / pale lavender (strong purple look for the small icon)."""
    img = img.convert("RGBA")
    px = img.load()
    stops = [(0.0, (14, 5, 34)), (0.5, (118, 58, 196)), (1.0, (244, 230, 255))]
    for y in range(img.height):
        for x in range(img.width):
            r, g, b, a = px[x, y]
            l = (0.3 * r + 0.59 * g + 0.11 * b) / 255
            for (t0, c0), (t1, c1) in zip(stops, stops[1:]):
                if l <= t1:
                    t = (l - t0) / (t1 - t0)
                    px[x, y] = tuple(round(c0[i] + (c1[i] - c0[i]) * t) for i in range(3)) + (a,)
                    break
    return img


# ---------------------------------------------------------------- icon
def morton(x, y):
    r = 0
    for i in range(3):
        r |= ((x >> i) & 1) << (2 * i) | ((y >> i) & 1) << (2 * i + 1)
    return r


def smdh_icon(data, n=48):
    off = 0x24C0 if n == 48 else 0x2040
    t = n // 8
    im = Image.new("RGB", (n, n))
    for ty in range(t):
        for tx in range(t):
            for y in range(8):
                for x in range(8):
                    v = struct.unpack_from("<H", data, off + ((ty * t + tx) * 64 + morton(x, y)) * 2)[0]
                    r, g, b = (v >> 11) & 31, (v >> 5) & 63, v & 31
                    im.putpixel((tx * 8 + x, ty * 8 + y), (r << 3 | r >> 2, g << 2 | g >> 4, b << 3 | b >> 2))
    return im


def make_icon(icon_bin):
    big = duotone(smdh_icon(icon_bin.read_bytes(), 48)).resize((192, 192), Image.NEAREST).convert("RGBA")
    d = ImageDraw.Draw(big, "RGBA")
    d.rectangle([0, 132, 191, 191], fill=(20, 6, 46, 215))
    d.rectangle([0, 130, 191, 133], fill=(190, 120, 255, 255))
    f = font(34)
    d.text((96, 150), "DIZCAT'S", font=f, fill=(255, 255, 255, 255), anchor="mm", stroke_width=2, stroke_fill=(30, 8, 70, 255))
    d.text((96, 178), "MOD MANAGER", font=font(17), fill=(214, 170, 255, 255), anchor="mm")
    out = big.resize((48, 48), Image.LANCZOS).convert("RGB")
    ASSETS.mkdir(exist_ok=True)
    out.save(ASSETS / "icon.png")
    return out


# ---------------------------------------------------------------- banner
def tex_infos(c):
    """TXOB records of the decompressed CGFX: (base, w, h, fmt, size, data offset)."""
    res = []
    i = 0
    while True:
        i = c.find(b"TXOB", i)
        if i < 0:
            break
        base = i - 4
        h, w = struct.unpack_from("<II", c, base + 24)
        fmt = struct.unpack_from("<I", c, base + 52)[0]
        size = struct.unpack_from("<I", c, base + 68)[0]
        rel = struct.unpack_from("<I", c, base + 72)[0]
        off = base + 72 + rel
        if fmt in (5, 12, 13) and 0 < w <= 1024 and 0 < h <= 1024 and off + size <= len(c):
            res.append((base, w, h, fmt, size, off))
        i += 4
    return res


def make_banner(banner_bin):
    b = banner_bin.read_bytes()
    assert b[:4] == b"CBMD"
    common_off = struct.unpack_from("<I", b, 8)[0]
    cwav_off = struct.unpack_from("<I", b, 0x84)[0]
    c = bytearray(lz11_decompress(b[common_off:cwav_off or len(b)]))
    n_patched = 0
    for base, w, h, fmt, size, off in tex_infos(bytes(c)):
        if fmt not in (12, 13):
            continue
        im = pica_tex.decode(bytes(c[off:off + size]), w, h, fmt)
        if (w, h) == (512, 256):                    # the logo: purple sub + our lettering in the free strip
            im = to_purple(im)
            d = ImageDraw.Draw(im, "RGBA")
            f = font(27)
            d.text((256, 241), TEXT, font=f, fill=(255, 255, 255, 255), anchor="mm", stroke_width=3, stroke_fill=(10, 0, 24, 255))
        else:                                       # blue water gradient -> purple
            im = to_purple(im)
        c[off:off + size] = pica_tex.encode(im, fmt)
        n_patched += 1
    comp = lz11_compress(bytes(c))
    assert lz11_decompress(comp) == bytes(c), "LZ11 round trip failed"
    # jingle: take the CWAV bannertool makes from our audio
    with tempfile.TemporaryDirectory() as td:
        dummy = Path(td) / "d.png"
        Image.new("RGB", (256, 128), (60, 30, 120)).save(dummy)
        tmp = Path(td) / "b.bnr"
        subprocess.run([str(BANNERTOOL), "makebanner", "-i", str(dummy), "-a", str(ASSETS / "audio.wav"), "-o", str(tmp)], check=True, capture_output=True)
        tb = tmp.read_bytes()
        cwav = tb[struct.unpack_from("<I", tb, 0x84)[0]:]
    head = bytearray(0x88)
    head[0:4] = b"CBMD"
    struct.pack_into("<I", head, 8, 0x88)
    cw_off = (0x88 + len(comp) + 0xFFF) & ~0xFFF
    struct.pack_into("<I", head, 0x84, cw_off)
    out = bytes(head) + comp + b"\0" * (cw_off - 0x88 - len(comp)) + cwav
    (ASSETS / "banner.bnr").write_bytes(out)
    # a flat preview for the README / sanity check
    prev = pica_tex.decode(bytes(c[tex_infos(bytes(c))[0][5]:tex_infos(bytes(c))[0][5] + 131072]), 512, 256, 13)
    return len(out), n_patched, prev


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--exefs", type=Path, required=True, help="folder with banner.bin and icon.bin of the game")
    ap.add_argument("--preview", type=Path, help="write a PNG preview of the new logo texture here")
    a = ap.parse_args()
    make_icon(a.exefs / "icon.bin")
    size, n, prev = make_banner(a.exefs / "banner.bin")
    if a.preview:
        prev.save(a.preview)
    print("icon.png and banner.bnr written", size, "bytes,", n, "textures recolored")


if __name__ == "__main__":
    main()
