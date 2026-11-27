"""RGBA5551 (and the other 16 bit PICA formats) with the 8x8 Morton tiling, the way the game's decal textures are stored."""
import struct

from PIL import Image


def morton8(i):
    x = y = 0
    for b in range(3):
        x |= ((i >> (2 * b)) & 1) << b
        y |= ((i >> (2 * b + 1)) & 1) << b
    return x, y


def decode_rgba5551(data, w, h, flip=False):
    img = Image.new("RGBA", (w, h))
    px = img.load()
    pos = 0
    for ty in range(0, h, 8):
        for tx in range(0, w, 8):
            for i in range(64):
                x, y = morton8(i)
                v = struct.unpack_from("<H", data, pos)[0]
                pos += 2
                r, g, b, a = (v >> 11) & 31, (v >> 6) & 31, (v >> 1) & 31, v & 1
                px[tx + x, ty + y] = ((r << 3) | (r >> 2), (g << 3) | (g >> 2), (b << 3) | (b >> 2), 255 if a else 0)
    return img.transpose(Image.FLIP_TOP_BOTTOM) if flip else img


def encode_rgba5551(img, flip=False):
    img = img.convert("RGBA")
    if flip:
        img = img.transpose(Image.FLIP_TOP_BOTTOM)
    w, h = img.size
    px = img.load()
    out = bytearray()
    for ty in range(0, h, 8):
        for tx in range(0, w, 8):
            for i in range(64):
                x, y = morton8(i)
                r, g, b, a = px[tx + x, ty + y]
                v = ((r >> 3) << 11) | ((g >> 3) << 6) | ((b >> 3) << 1) | (1 if a >= 128 else 0)
                out += struct.pack("<H", v)
    return bytes(out)
