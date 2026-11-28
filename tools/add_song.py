"""Add a title screen song to a store mod and publish it: one command.

  python tools/add_song.py <song.bcstm> <picture.png> "Song name" [--mod my-music] [--mod-name "My Music"] [--no-push]

What it does (everything of docs/ADD_MUSIC.md):
  1. checks that the file is a BCSTM the game can play (DSP-ADPCM, stereo) and not too big for the app (32 MB),
  2. makes the picture of the song (square crop, 64x64 PNG),
  3. copies the song to store/assets/<mod>/<id>-<sha256 start>.bcstm (the hash in the name defeats GitHub's cache),
  4. adds the song as a choice of the mod's "Track" option in store/src/<mod>/mod.json (creates the mod the first time, with the
     "Game's own music" default choice, and raises the mod's version so the app offers it as an update),
  5. runs tools/build_store.py (packages, previews, store/index.json), commits and pushes to GitHub,
  6. waits until GitHub serves the song and checks its hash.

The song file must already be converted: tools/make_music_mod.py makes the BCSTM files (see docs/ADD_MUSIC.md).
Publish only songs you have the right to publish. For your own console only, use a local store instead (docs/STORE.md).
"""
import argparse
import hashlib
import json
import re
import shutil
import subprocess
import sys
import time
import urllib.request
from pathlib import Path

from PIL import Image, ImageDraw

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
from sdmod import bcstm  # noqa: E402

MAX_CHOICES = 12
MAX_SIZE = 32 * 1024 * 1024
STREAM = "audiores/stream/Title_lr.n.327.dspadpcm.bcstm"


def slug(text, fallback, limit):
    s = re.sub(r"[^a-z0-9]+", "-", text.lower()).strip("-")[:limit].strip("-")
    return s if len(s) >= 2 else fallback


def run(cmd, **kw):
    return subprocess.run(cmd, cwd=ROOT, check=True, capture_output=True, text=True, **kw).stdout.strip()


def raw_base(branch):
    url = run(["git", "remote", "get-url", "origin"])
    m = re.search(r"github\.com[:/]+([^/]+)/(.+?)(?:\.git)?$", url)
    if not m:
        sys.exit(f"cannot read the GitHub repository from the git remote ({url})")
    return f"https://raw.githubusercontent.com/{m.group(1)}/{m.group(2)}/{branch}"


def card(text, size, colour=(182, 116, 255)):
    im = Image.new("RGBA", size, (20, 8, 42, 255))
    d = ImageDraw.Draw(im)
    d.rounded_rectangle([0, 0, size[0] - 1, size[1] - 1], radius=6, outline=colour + (255,))
    d.text((size[0] // 2, size[1] // 2), text, fill=(240, 235, 255, 255), anchor="mm")
    return im


def title_card(name, size=64):
    """No picture given: a small card with the name, colour taken from the name."""
    h = hashlib.sha256(name.encode("utf-8")).digest()
    top, bot = tuple(50 + h[i] % 130 for i in range(3)), tuple(15 + h[3 + i] % 60 for i in range(3))
    im = Image.new("RGBA", (size, size))
    d = ImageDraw.Draw(im)
    for y in range(size):
        k = y / (size - 1)
        d.line([(0, y), (size, y)], fill=tuple(int(top[i] + (bot[i] - top[i]) * k) for i in range(3)) + (255,))
    d.rounded_rectangle([0, 0, size - 1, size - 1], radius=6, outline=(240, 240, 255, 255))
    words, lines, cur = name.split(), [], ""
    for w in words:
        if len(cur) + len(w) + 1 <= 9:
            cur = (cur + " " + w).strip()
        else:
            lines.append(cur)
            cur = w[:9]
    lines.append(cur)
    for i, ln in enumerate(lines[:4]):
        d.text((size // 2, 10 + i * 13), ln, fill=(255, 255, 255, 255), anchor="mt")
    return im


def square_thumb(path, size=64):
    im = Image.open(path).convert("RGBA")
    w, h = im.size
    side = min(w, h)
    im = im.crop(((w - side) // 2, (h - side) // 2, (w - side) // 2 + side, (h - side) // 2 + side))
    return im.resize((size, size), Image.LANCZOS)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("bcstm")
    ap.add_argument("picture", help='a picture file, or "none" for a small generated card with the name')
    ap.add_argument("name", help="name shown in the list, 39 characters at most")
    ap.add_argument("--mod", default="my-music", help="id of the mod that receives the song (created if missing)")
    ap.add_argument("--mod-name", help="display name when the mod is created")
    ap.add_argument("--author", default="me")
    ap.add_argument("--no-push", action="store_true", help="do everything except git commit / push")
    ap.add_argument("--base-url", help="override the raw GitHub url of the repository (tests)")
    a = ap.parse_args()

    data = Path(a.bcstm).read_bytes()
    if len(data) > MAX_SIZE:
        sys.exit(f"{a.bcstm}: {len(data) / 1e6:.1f} MB, the app accepts 32 MB at most")
    try:
        t = bcstm.Template(data)
    except Exception as e:                                          # noqa: BLE001
        sys.exit(f"{a.bcstm} is not a BCSTM the game can play ({e}). Convert it with tools/make_music_mod.py first.")
    if t.channels != 2:
        sys.exit(f"{a.bcstm}: {t.channels} channel(s); the title music is stereo")
    if len(a.name.encode("utf-8")) > 39:
        sys.exit("the name is too long (39 bytes at most)")
    if not re.fullmatch(r"[a-z0-9][a-z0-9\-]{1,47}", a.mod):
        sys.exit("--mod must be lowercase letters, digits and '-' (2 to 48 characters)")

    src = ROOT / "store" / "src" / a.mod
    meta_path = src / "mod.json"
    sha = hashlib.sha256(data).hexdigest()
    branch = "main" if a.base_url else run(["git", "rev-parse", "--abbrev-ref", "HEAD"])
    base = a.base_url or raw_base(branch)

    if meta_path.is_file():
        meta = json.loads(meta_path.read_text(encoding="utf-8"))
        track = next((o for o in meta.get("options", []) if o["id"] == "track"), None)
        if not track:
            sys.exit(f"{meta_path} has no 'track' option")
    else:
        (src / "options" / "track" / "original").mkdir(parents=True)
        card("Game's own", (64, 64)).save(src / "options" / "track" / "original" / "thumb.png")
        card((a.mod_name or a.mod).upper()[:14], (128, 64)).save(src / "preview.png")
        track = {"id": "track", "name": "Track", "hull": False, "choices": [{"id": "original", "name": "Game's own music", "empty": True}]}
        meta = {"schema": 1, "id": a.mod, "name": a.mod_name or a.mod, "version": "1.0.0", "author": a.author,
                "description": "Pick the music of the title screen (Y on the mod). A song is downloaded only when you pick it.",
                "game": {"title_ids": ["00040000000D7E00"]}, "tags": ["music", "title"], "icon": 20, "options": [track]}
        first = True
    if len(track["choices"]) >= MAX_CHOICES:
        sys.exit(f"the mod already has {MAX_CHOICES} choices (the app shows 12 at most): use --mod with another id")
    cid = slug(a.name, "song", 23)
    n = 2
    while any(c["id"] == cid for c in track["choices"]):
        cid = f"{cid[:20]}-{n}"
        n += 1

    fname = f"{cid}-{sha[:12]}.bcstm"
    asset_dir = ROOT / "store" / "assets" / a.mod
    asset_dir.mkdir(parents=True, exist_ok=True)
    (asset_dir / fname).write_bytes(data)
    thumb_dir = src / "options" / "track" / cid
    thumb_dir.mkdir(parents=True, exist_ok=True)
    (title_card(a.name) if a.picture.lower() in ("none", "-", "") else square_thumb(a.picture)).save(thumb_dir / "thumb.png")
    url = f"{base}/store/assets/{a.mod}/{fname}"
    track["choices"].append({"id": cid, "name": a.name, "remote": {"path": STREAM, "url": url, "sha256": sha, "size": len(data)}})
    if not locals().get("first"):                                   # a new song in an existing mod: the app must offer an update
        major, minor, micro = (int(x) for x in meta["version"].split("."))
        meta["version"] = f"{major}.{minor}.{micro + 1}"
    meta_path.write_text(json.dumps(meta, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    print(f"song '{a.name}' -> choice '{cid}' of mod '{a.mod}' (version {meta['version']}), {len(data) / 1e6:.2f} MB")

    out = subprocess.run([sys.executable, str(ROOT / "tools" / "build_store.py")], cwd=ROOT, capture_output=True, text=True)
    if out.returncode:
        sys.exit("build_store.py failed:\n" + out.stdout + out.stderr)
    print(out.stdout.strip().splitlines()[-1])
    if a.no_push:
        print("--no-push: nothing committed. The link will be", url)
        return

    run(["git", "add", "store"])
    run(["git", "-c", "user.name=" + (run(["git", "config", "user.name"]) or "me"), "-c", "user.email=" + (run(["git", "config", "user.email"]) or "me@users.noreply.github.com"),
         "commit", "-m", f"store: add song '{a.name}' to {a.mod}"])
    run(["git", "push", "origin", branch])
    print("pushed. Waiting for GitHub to serve the song...")
    for _ in range(40):
        try:
            got = urllib.request.urlopen(urllib.request.Request(url, headers={"User-Agent": "add_song"}), timeout=60).read()
            if hashlib.sha256(got).hexdigest() == sha:
                print("online and identical:", url)
                break
        except Exception:                                           # noqa: BLE001
            pass
        time.sleep(5)
    else:
        print("GitHub does not serve it yet (its cache takes a few minutes): check", url)
    print("On the 3DS: Store > Refresh (Tools), then install / update the mod, Y, pick the song.")


if __name__ == "__main__":
    main()
