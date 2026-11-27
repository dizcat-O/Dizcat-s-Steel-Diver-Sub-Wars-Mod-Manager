"""Local test: show an emblem on the hull instead of the win-streak digits (output is NOT for the repo: it contains game scripts).

  python tools/gen_emblem_test.py <out_mod_dir> [emblem: star|rings|submarine|gear|moon|bubbles]

The two digit textures of a submarine (decal_0 / decal_1, 16x32 luminance+alpha) are the two halves of a 32x32 emblem.
The scripts build the texture name with the format "decal_%d"; the two formats are rewritten to e1l / e1r (no %d, so the digit
is ignored) and textures/e1l.bxml, e1r.bxml hold the left and right halves.
"""
import glob
import json
import sys
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
sys.path.insert(0, str(ROOT / "tools" / "amx"))
from sdmod import lmxb  # noqa: E402
from amxfile import Amx  # noqa: E402
import gen_store_mods as g  # noqa: E402

GAME = ROOT.parent / "02_Unpacked"
UPD = GAME / "update_0004000E000D7E00" / "content0" / "romfs"
BASE = GAME / "base_00040000000D7E00" / "content0" / "romfs"
NAMES = ("e1l", "e1r")


def morton(i):
    return (i & 1) | ((i & 4) >> 1) | ((i & 16) >> 2), ((i & 2) >> 1) | ((i & 8) >> 2) | ((i & 32) >> 3)


def encode_la(alpha, lum):
    """alpha, lum: (32,16) uint8, top row first -> PICA 8x8 tiled LA8 (byte0 alpha, byte1 luminance), rows bottom-up."""
    a, l = alpha[::-1], lum[::-1]
    out = bytearray()
    for ty in range(0, 32, 8):
        for tx in range(0, 16, 8):
            for i in range(64):
                x, y = morton(i)
                out += bytes((int(a[ty + y, tx + x]), int(l[ty + y, tx + x])))
    return bytes(out)


def emblem_halves(name):
    img = g.sprite(getattr(g, name))
    rgba = np.asarray(img)
    alpha = rgba[..., 3]
    lum = (rgba[..., :3].astype(int).sum(axis=2) // 3).astype(np.uint8)
    return [(alpha[:, :16], lum[:, :16]), (alpha[:, 16:], lum[:, 16:])]


def patch_script(path):
    a = Amx(path.read_bytes())
    pos, cur, start = [], [], 0
    for k, c in enumerate(a.data):
        if 32 <= c < 127:
            if not cur:
                start = k
            cur.append(chr(c))
        else:
            if "".join(cur) == "decal_%d":
                pos.append(start)
            cur = []
    if len(pos) != 2:
        return None
    for p, new in zip(pos, NAMES):
        for k in range(9):
            a.data[p + k] = ord(new[k]) if k < len(new) else 0
    return a.to_bytes()


def main():
    out = Path(sys.argv[1])
    emblem = sys.argv[2] if len(sys.argv) > 2 else "star"
    (out / "romfs" / "amx").mkdir(parents=True, exist_ok=True)
    (out / "romfs" / "textures").mkdir(parents=True, exist_ok=True)
    patched = []
    for p in sorted(glob.glob(str(UPD / "amx" / "*.amx"))):
        data = patch_script(Path(p))
        if data:
            (out / "romfs" / "amx" / Path(p).name).write_bytes(data)
            patched.append(Path(p).name)
    tpl = lmxb.parse((BASE / "textures" / "decal_0.bxml").read_bytes())
    for name, (alpha, lum) in zip(NAMES, emblem_halves(emblem)):
        doc = lmxb.parse((BASE / "textures" / "decal_0.bxml").read_bytes())
        node = doc.roots[0]
        node.attrs = [(t, n, encode_la(alpha, lum) if n == "data" else v) for t, n, v in node.attrs]
        (out / "romfs" / "textures" / f"{name}.bxml").write_bytes(lmxb.serialize(doc))
    (out / "mod.json").write_text(json.dumps({
        "schema": 1, "id": "emblem-test", "name": f"Hull emblem test ({emblem})", "version": "0.1.0", "author": "Dizcat",
        "description": "TEST: shows an emblem on the hull instead of the win streak number.",
        "game": {"title_ids": ["00040000000D7E00"]}, "tags": ["test"]}, indent=2) + "\n", encoding="utf-8")
    print("patched scripts:", patched)


if __name__ == "__main__":
    main()
