"""Mod preview image: a 128x64 picture stored as 'preview.tex' (RGB565, Morton tiled, rows bottom-up = what the 3DS GPU wants).

   'SDPV' | u16 width (128) | u16 height (64) | u32 reserved | 16384 bytes of pixels
Authors only write preview.png (any size, it is cropped to the 2:1 frame); the packer converts it.
"""
import struct

from PIL import Image

W, H = 128, 64
MAGIC = b"SDPV"
HEADER = 12
SIZE = HEADER + W * H * 2


def _morton(i):
    x = y = 0
    for b in range(3):
        x |= ((i >> (2 * b)) & 1) << b
        y |= ((i >> (2 * b + 1)) & 1) << b
    return x, y


def png_to_tex(img):
    img = img.convert("RGB")
    sw, sh = img.size
    scale = max(W / sw, H / sh)                          # cover the frame, then crop the centre
    img = img.resize((max(W, round(sw * scale)), max(H, round(sh * scale))), Image.LANCZOS)
    left, top = (img.width - W) // 2, (img.height - H) // 2
    img = img.crop((left, top, left + W, top + H)).transpose(Image.FLIP_TOP_BOTTOM)
    px = img.load()
    out = bytearray(MAGIC + struct.pack("<HHI", W, H, 0))
    for ty in range(0, H, 8):
        for tx in range(0, W, 8):
            for i in range(64):
                x, y = _morton(i)
                r, g, b = px[tx + x, ty + y]
                out += struct.pack("<H", ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3))
    assert len(out) == SIZE
    return bytes(out)


def tex_to_png(data):
    """Inverse, for tests and for looking at what the console will show."""
    if data[:4] != MAGIC or len(data) != SIZE:
        raise ValueError("not a preview.tex")
    img = Image.new("RGB", (W, H))
    px = img.load()
    pos = HEADER
    for ty in range(0, H, 8):
        for tx in range(0, W, 8):
            for i in range(64):
                x, y = _morton(i)
                v = struct.unpack_from("<H", data, pos)[0]
                pos += 2
                r, g, b = (v >> 11) & 31, (v >> 5) & 63, v & 31
                px[tx + x, ty + y] = ((r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2))
    return img.transpose(Image.FLIP_TOP_BOTTOM)
