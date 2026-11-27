"""Generates the "Hull Emblem" store mods (original pixel art, patches only, nothing of the game's scripts is shipped).

The game shows the win streak on the hull as two 16x32 digit textures (decal_0, decal_1) and builds their file names with the
format "decal_%d". Each emblem mod rewrites those two formats to its own texture names (no %d, so the digit is ignored) with
script patches, and ships the left / right halves of a 32x32 emblem as textures. Enable only one emblem at a time.

  python tools/gen_emblem_mods.py --base-romfs <dir>      (only needed for the container format of decal_0.bxml)
"""
import argparse
import json
import sys
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
from sdmod import lmxb  # noqa: E402
import gen_store_mods as g  # noqa: E402
from gen_emblem_test import encode_la  # noqa: E402

EMBLEMS = {   # id suffix: (sprite function, short texture prefix, display name, game sub icon)
    "star": ("star", "star", "Star", 3),
    "rings": ("rings", "ring", "Sonar Rings", 5),
    "submarine": ("submarine", "sub", "Submarine", 7),
    "gear": ("gear", "gear", "Gear", 9),
    "moon": ("moon", "moon", "Crescent Moon", 11),
    "bubbles": ("bubbles", "bub", "Bubbles", 13),
}
# scripts that build the hull number texture names (customize, shop, title, periscope view, menus, other players' subs)
SCRIPTS = ("amx/mode_*.amx", "amx/pscope_player.amx", "amx/netplay_dummy_sub.amx")


def make(base, key):
    fn, pre, title, icon = EMBLEMS[key]
    mid = f"hull-emblem-{key}"
    out = ROOT / "store" / "src" / mid
    (out / "romfs" / "textures").mkdir(parents=True, exist_ok=True)
    (out / "patches").mkdir(parents=True, exist_ok=True)
    img = g.sprite(getattr(g, fn))
    rgba = np.asarray(img)
    alpha = rgba[..., 3]
    lum = (rgba[..., :3].astype(int).sum(axis=2) // 3).astype(np.uint8)
    for side, sl in (("l", slice(0, 16)), ("r", slice(16, 32))):
        doc = lmxb.parse((Path(base) / "textures" / "decal_0.bxml").read_bytes())
        node = doc.roots[0]
        node.attrs = [(t, n, encode_la(alpha[:, sl], lum[:, sl]) if n == "data" else v) for t, n, v in node.attrs]
        (out / "romfs" / "textures" / f"{pre}{side}.bxml").write_bytes(lmxb.serialize(doc))
    ops = [{"replace_string": {"find": "decal_%d", "with": f"{pre}l", "occurrence": 0}, "optional": True},
           {"replace_string": {"find": "decal_%d", "with": f"{pre}r", "occurrence": 0}, "optional": True}]
    for i, pat in enumerate(SCRIPTS):
        (out / "patches" / f"scripts{i}.json").write_text(json.dumps({"file": pat, "kind": "amx", "ops": ops}, indent=2) + "\n", encoding="utf-8")
    (out / "mod.json").write_text(json.dumps({
        "schema": 1, "id": mid, "name": f"Hull Emblem: {title}", "version": "1.0.0", "author": "Dizcat",
        "description": f"Shows a {title.lower()} emblem on your submarine's hull instead of the win streak number. One colour (grey shades), "
                       "seen in the customize screen, the periscope and by other players. Turn on only one Hull Emblem mod at a time.",
        "game": {"title_ids": ["00040000000D7E00"]}, "tags": ["hull", "emblem", "decals"], "icon": icon}, indent=2) + "\n", encoding="utf-8")
    prev = Image.new("RGB", (128, 64))
    d = ImageDraw.Draw(prev)
    for y in range(64):
        d.line([0, y, 128, y], fill=(int(30 + y * 0.6), int(12 + y * 0.3), int(62 + y * 1.0)))
    big = img.resize((48, 48), Image.NEAREST)
    prev.paste(big, (8, 8), big.getchannel("A"))
    d.text((64, 14), "HULL", font=g.font(12), fill=(244, 238, 255))
    d.text((64, 28), "EMBLEM", font=g.font(12), fill=(182, 116, 255))
    d.text((64, 46), title.upper(), font=g.font(8, False), fill=(190, 150, 255))
    prev.paste(Image.new("RGB", (128, 1), g.PURPLE), (0, 63))
    prev.save(out / "preview.png")
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--base-romfs", required=True)
    a = ap.parse_args()
    for k in EMBLEMS:
        print(make(a.base_romfs, k))


if __name__ == "__main__":
    main()
