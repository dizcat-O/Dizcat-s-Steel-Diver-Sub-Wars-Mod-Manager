"""Build the two sprite sheets embedded in the app (data/*.t3x) with tex3ds.

Two modes:
  python gen/gen_sprites.py --ui <dir>      use the art of your own copy of the game
                                            (<dir> = extracted 'UI' textures folder: common_sub_icons/, common_crew_icons/, ...).
                                            Map, plate and logo are recolored to the purple theme.
  python gen/gen_sprites.py --placeholder   neutral generated art, no game assets needed (this is what a fresh clone uses)

Sheet layouts (indices used by source/art.h):
  icons : 0..35 submarine icons | 36..76 crew faces (36 = blank, id i -> 36 + i + 1) | 77..107 pattern icons | 108 logo
  bg    : 0 steel plate (320x240) | 1 world map (420x240)
"""
import argparse
import colorsys
import shutil
import subprocess
import sys
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

sys.path.insert(0, str(Path(__file__).resolve().parent))
from art_common import gradient, hue_to_purple, tint_purple  # noqa: E402

OUT = Path(__file__).resolve().parents[1] / "app"
WORK = OUT / "_sprites"
DATA = OUT / "data"
TEX3DS = Path("C:/devkitPro/tools/bin/tex3ds.exe")


def font(size, bold=False):
    for name in ("arialbd.ttf" if bold else "arial.ttf", "DejaVuSans.ttf"):
        for base in ("C:/Windows/Fonts/", ""):
            try:
                return ImageFont.truetype(base + name, size)
            except OSError:
                pass
    return ImageFont.load_default()


def stage(images, name, fmt):
    d = WORK / name
    shutil.rmtree(d, ignore_errors=True)
    d.mkdir(parents=True)
    lines = [f"--atlas -f {fmt} -z auto"]
    for i, im in enumerate(images):
        im.convert("RGBA").save(d / f"{i:03d}.png")
        lines.append(f"{name}/{i:03d}.png")
    t3s = WORK / f"{name}.t3s"
    t3s.write_text("\n".join(lines) + "\n")
    DATA.mkdir(exist_ok=True)
    subprocess.run([str(TEX3DS), "-i", str(t3s), "-o", str(DATA / f"{name}.t3x")], check=True, cwd=WORK)
    print(name, len(images), "images ->", (DATA / f"{name}.t3x").stat().st_size, "bytes")


def load(p):
    return Image.open(p).convert("RGBA")


def game_sheets(ui: Path):
    icons = [load(ui / "common_sub_icons" / f"sub_icon{i:02d}.png") for i in range(1, 37)]
    icons += [load(ui / "common_crew_icons" / f"crew_{i:02d}.png") for i in range(41)]
    icons += [load(ui / "common_pattern_icons" / f"pattern_{i:02d}.png") for i in range(31)]
    icons += [hue_to_purple(load(ui / "mode_title_u" / "logo.png"))]
    bg = [tint_purple(load(ui / "common_bg_l" / "title_bg_lower.png")), hue_to_purple(load(ui / "common_bg_u" / "bg_worldmap.png"))]
    return icons, bg


def placeholder_sheets():
    def hsv(h, s=0.55, v=0.9):
        r, g, b = colorsys.hsv_to_rgb(h, s, v)
        return (int(r * 255), int(g * 255), int(b * 255), 255)

    f12, f20 = font(11, True), font(30, True)
    icons = []
    for i in range(36):                      # submarines: a colored pill with the number
        im = Image.new("RGBA", (64, 22), (0, 0, 0, 0))
        d = ImageDraw.Draw(im)
        d.rounded_rectangle([2, 3, 61, 18], radius=8, fill=hsv(i / 36))
        d.text((32, 11), str(i + 1), font=f12, fill=(255, 255, 255, 255), anchor="mm")
        icons.append(im)
    for i in range(41):                      # crew faces: colored square with the id (0 = blank)
        im = Image.new("RGBA", (30, 30), (128, 128, 128, 255) if i == 0 else hsv(i / 41, 0.45, 0.85))
        if i:
            ImageDraw.Draw(im).text((15, 15), str(i), font=f12, fill=(255, 255, 255, 255), anchor="mm")
        icons.append(im)
    for i in range(31):                      # patterns: grey tiles with simple stripes
        im = Image.new("RGBA", (30, 30), (150, 150, 150, 255))
        d = ImageDraw.Draw(im)
        for k in range(-30, 30, 6 + i % 5):
            d.line([(k, 0), (k + 30, 30)], fill=(90, 90, 90, 255), width=2)
        icons.append(im)
    logo = Image.new("RGBA", (286, 120), (0, 0, 0, 0))
    d = ImageDraw.Draw(logo)
    d.text((143, 36), "DIZCAT'S", font=font(26, True), fill=(190, 130, 255, 255), anchor="mm")
    d.text((143, 84), "SDSW", font=font(58, True), fill=(244, 238, 255, 255), anchor="mm")
    icons.append(logo)
    metal = gradient(320, 240, (70, 52, 110), (38, 26, 66)).convert("RGBA")
    amap = gradient(420, 240, (40, 70, 130), (20, 30, 80)).convert("RGBA")
    d = ImageDraw.Draw(amap)
    for k in range(0, 420, 30):
        d.line([(k, 0), (k, 240)], fill=(80, 100, 170, 255))
    for k in range(0, 240, 30):
        d.line([(0, k), (420, k)], fill=(80, 100, 170, 255))
    return icons, [metal, hue_to_purple(amap)]


def main():
    ap = argparse.ArgumentParser()
    g = ap.add_mutually_exclusive_group(required=True)
    g.add_argument("--ui", type=Path, help="folder with the game's extracted UI textures")
    g.add_argument("--placeholder", action="store_true", help="generate neutral placeholder art")
    args = ap.parse_args()
    if not TEX3DS.exists():
        sys.exit("tex3ds not found (install devkitPro 'Nintendo 3DS' components)")
    icons, bg = placeholder_sheets() if args.placeholder else game_sheets(args.ui)
    stage(icons, "icons", "rgba8888")
    stage(bg, "bg", "rgb565")


if __name__ == "__main__":
    main()
