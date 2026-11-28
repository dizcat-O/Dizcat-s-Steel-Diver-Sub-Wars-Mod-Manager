"""Generates the "Hull Emblem" store mod (original pixel art, patches only, nothing of the game's scripts is shipped).

The game shows the win streak on the hull as two 16x32 digit textures (decal_0, decal_1) and builds their file names with the
format "decal_%d". The mod rewrites those two formats to its own texture names (no %d, so the digit is ignored) with
script patches, and ships the left / right halves of a 32x32 emblem as textures.

  python tools/gen_emblem_mods.py --base-romfs <dir>      (only needed for the container format of decal_0.bxml)
"""
import argparse
import json
import shutil
import sys
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
from sdmod import lmxb  # noqa: E402
import gen_store_mods as g  # noqa: E402
from gen_emblem_test import encode_la  # noqa: E402

def heart():
    def h(d):
        d.ellipse([4, 6, 16, 18], fill=255)
        d.ellipse([15, 6, 27, 18], fill=255)
        d.polygon([(4.5, 14), (27.5, 14), (16, 28)], fill=255)
    return [(g.PURPLE, g.layer(h)), (g.LIGHT, g.layer(lambda d: d.ellipse([7, 8, 10, 11], fill=255)))]


def bolt():
    pts = [(18, 3), (7, 18), (14, 18), (11, 29), (25, 12), (17, 12), (21, 3)]
    return [(g.GOLD, g.layer(lambda d: d.polygon(pts, fill=255))), (g.LIGHT, g.layer(lambda d: d.polygon([(18, 5), (12, 15), (16, 15)], fill=255)))]


def fish():
    def body(d):
        d.ellipse([4, 9, 24, 23], fill=255)
        d.polygon([(22, 16), (30, 8), (30, 24)], fill=255)
    return [(g.PURPLE, g.layer(body)), (g.LIGHT, g.layer(lambda d: d.ellipse([8, 13, 11, 16], fill=255)))]


def anchor():
    def a(d):
        d.ellipse([13, 2, 19, 8], outline=255, width=2)
        d.rectangle([15, 8, 17, 25], fill=255)
        d.rectangle([9, 11, 23, 13], fill=255)
        d.arc([5, 12, 27, 30], 0, 180, fill=255, width=3)
    return [(g.PURPLE, g.layer(a))]


g.heart, g.bolt, g.fish, g.anchor = heart, bolt, fish, anchor
# id: (sprite function name, display name)
EMBLEMS = {
    "star": ("star", "Star"), "rings": ("rings", "Sonar rings"), "submarine": ("submarine", "Submarine"), "gear": ("gear", "Gear"),
    "moon": ("moon", "Crescent moon"), "bubbles": ("bubbles", "Bubbles"), "heart": ("heart", "Heart"), "bolt": ("bolt", "Lightning"),
    "fish": ("fish", "Fish"), "anchor": ("anchor", "Anchor"),
}
# scripts that build the hull number texture names (customize, shop, title, periscope view, menus, other players' subs)
SCRIPTS = ("amx/mode_*.amx", "amx/pscope_player.amx", "amx/netplay_dummy_sub.amx")


def make(base):
    out = ROOT / "store" / "src" / "hull-emblem"
    shutil.rmtree(out, ignore_errors=True)
    (out / "patches").mkdir(parents=True)
    tpl = (Path(base) / "textures" / "decal_0.bxml").read_bytes()
    for key, (fn, title) in EMBLEMS.items():
        img = g.sprite(getattr(g, fn))
        rgba = np.asarray(img)
        alpha = rgba[..., 3]
        lum = (rgba[..., :3].astype(int).sum(axis=2) // 3).astype(np.uint8)
        d = out / "options" / "emblem" / key
        (d / "romfs" / "textures").mkdir(parents=True)
        for side, sl in (("l", slice(0, 16)), ("r", slice(16, 32))):
            doc = lmxb.parse(tpl)
            node = doc.roots[0]
            node.attrs = [(t, n, encode_la(alpha[:, sl], lum[:, sl]) if n == "data" else v) for t, n, v in node.attrs]
            (d / "romfs" / "textures" / f"emb{side}.bxml").write_bytes(lmxb.serialize(doc))
        grey = np.stack([lum, lum, lum, alpha], axis=2)          # how the game draws it: white shades
        Image.fromarray(grey, "RGBA").save(d / "thumb.png")
    ops = [{"replace_string": {"find": "decal_%d", "with": "embl", "occurrence": 0}, "optional": True},
           {"replace_string": {"find": "decal_%d", "with": "embr", "occurrence": 0}, "optional": True}]
    for i, pat in enumerate(SCRIPTS):
        (out / "patches" / f"scripts{i}.json").write_text(json.dumps({"file": pat, "kind": "amx", "ops": ops}, indent=2) + "\n", encoding="utf-8")
    (out / "mod.json").write_text(json.dumps({
        "schema": 1, "id": "hull-emblem", "name": "Hull Emblem", "version": "1.0.0", "author": "Dizcat",
        "description": "Puts an emblem of your choice on your submarine's hull instead of the win streak number: customize screen, periscope and "
                       "other players' screens. Press Y on the mod to pick the emblem. The game draws it in white shades and only shows it while your Best win streak is 0 to 99.",
        "game": {"title_ids": ["00040000000D7E00"]}, "tags": ["hull", "emblem", "decals"], "icon": 3,
        "options": [{"id": "emblem", "name": "Emblem", "choices": [{"id": k, "name": v[1]} for k, v in EMBLEMS.items()]}]}, indent=2) + "\n", encoding="utf-8")
    prev = Image.new("RGB", (128, 64))
    dr = ImageDraw.Draw(prev)
    for y in range(64):
        dr.line([0, y, 128, y], fill=(int(30 + y * 0.6), int(12 + y * 0.3), int(62 + y * 1.0)))
    for k, key in enumerate(list(EMBLEMS)[:8]):
        im = g.sprite(getattr(g, EMBLEMS[key][0])).resize((26, 26), Image.NEAREST)
        prev.paste(im, (6 + (k % 4) * 30, 4 + (k // 4) * 28), im.getchannel("A"))
    dr.text((8, 52), "HULL EMBLEM - pick yours (X)", font=g.font(8, False), fill=(190, 150, 255))
    prev.paste(Image.new("RGB", (128, 1), g.PURPLE), (0, 63))
    prev.save(out / "preview.png")
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--base-romfs", required=True)
    a = ap.parse_args()
    print(make(a.base_romfs))


if __name__ == "__main__":
    main()
