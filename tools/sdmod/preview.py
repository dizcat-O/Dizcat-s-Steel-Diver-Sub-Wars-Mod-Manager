"""Mod preview image: a 128x64 picture stored as 'preview.t3x', a one image tex3ds atlas (RGB565) that the app loads with the
same library call as its own sprite sheets, so the orientation is the one the console expects.

Authors only write preview.png (any size, it is cropped to the 2:1 frame); the packer converts it. Needs tex3ds (devkitPro).
"""
import os
import shutil
import subprocess
import tempfile
from pathlib import Path

from PIL import Image

W, H = 128, 64


def find_tex3ds():
    for c in (os.environ.get("TEX3DS"), shutil.which("tex3ds"), "C:/devkitPro/tools/bin/tex3ds.exe", "/opt/devkitpro/tools/bin/tex3ds"):
        if c and Path(c).is_file():
            return c
    raise RuntimeError("tex3ds not found (install devkitPro 'Nintendo 3DS' tools or set TEX3DS)")


def to_t3x(img, fmt="rgb565"):
    """PIL image (already the right size) -> t3x bytes."""
    with tempfile.TemporaryDirectory() as td:
        td = Path(td)
        img.convert("RGBA").save(td / "p.png")
        (td / "p.t3s").write_text(f"--atlas -f {fmt} -z auto\np.png\n")
        subprocess.run([find_tex3ds(), "-i", str(td / "p.t3s"), "-o", str(td / "p.t3x")], check=True, cwd=td, capture_output=True)
        return (td / "p.t3x").read_bytes()


def png_to_tex(img):
    img = img.convert("RGB")
    sw, sh = img.size
    scale = max(W / sw, H / sh)                          # cover the frame, then crop the centre
    img = img.resize((max(W, round(sw * scale)), max(H, round(sh * scale))), Image.LANCZOS)
    left, top = (img.width - W) // 2, (img.height - H) // 2
    return to_t3x(img.crop((left, top, left + W, top + H)))
