"""The game's own emblems (textures/decal_NN.bxml, 32x32 RGBA5551) -> the two 16x32 LA8 hull textures. Same rules as
app/source/core/emblem.c: nothing of the game is shipped, the pictures are read from the player's own game files."""
from pathlib import Path

import numpy as np

from . import lmxb, pica5551


def _texture_node(nodes):
    for n in nodes:
        if any(name == "data" for _, name, _ in n.attrs):
            return n
        k = _texture_node(n.children)
        if k is not None:
            return k
    return None


def rgba_from_bxml(data):
    """bxml bytes -> 32x32 RGBA numpy array (top row first)."""
    node = _texture_node(lmxb.parse(data).roots)
    a = {name: v for _, name, v in node.attrs} if node else {}
    if not a.get("format", b"").startswith(b"rgba") or len(a.get("data", b"")) != 32 * 32 * 2:
        raise ValueError("not a 32x32 RGBA5551 emblem texture")
    return np.asarray(pica5551.decode_rgba5551(a["data"], 32, 32))


def _morton(i):
    return (i & 1) | ((i & 4) >> 1) | ((i & 16) >> 2), ((i & 2) >> 1) | ((i & 8) >> 2) | ((i & 32) >> 3)


def encode_la(alpha, lum):
    """alpha, lum: (32,16) uint8, top row first -> the game's LA8 layout (byte 0 alpha, byte 1 luminance, rows bottom first)."""
    a, l = alpha[::-1], lum[::-1]
    out = bytearray()
    for ty in range(0, 32, 8):
        for tx in range(0, 16, 8):
            for i in range(64):
                x, y = _morton(i)
                out += bytes((int(a[ty + y, tx + x]), int(l[ty + y, tx + x])))
    return bytes(out)


def halves(rgba, template_bxml):
    """32x32 RGBA (numpy) + the game's digit texture -> (left bxml bytes, right bxml bytes)."""
    rgba = np.asarray(rgba)
    alpha = rgba[..., 3].astype(np.uint8)
    lum = (rgba[..., :3].astype(int).sum(axis=2) // 3).astype(np.uint8)
    out = []
    for sl in (slice(0, 16), slice(16, 32)):
        doc = lmxb.parse(template_bxml)
        node = _texture_node(doc.roots)
        node.attrs = [(t, n, encode_la(alpha[:, sl], lum[:, sl]) if n == "data" else v) for t, n, v in node.attrs]
        out.append(lmxb.serialize(doc))
    return out[0], out[1]


def find_game_file(romfs_dirs, rel):
    for d in romfs_dirs:
        p = Path(d) / rel
        if p.is_file():
            return p
    return None
