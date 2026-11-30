"""Build the community store: pack every mod folder into store/mods/<id>.sdmod and write store/index.json.

  python tools/build_store.py            sources: store/src/* and examples/*
  python tools/build_store.py --check    only validate the sources (what CI runs on pull requests)

Add --romfs <dir> (twice: update, base) to dry-run the patches against your own game files.
"""
import argparse
import datetime
import hashlib
import json
import sys
import zipfile

from PIL import Image
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
from sdmod import package, preview  # noqa: E402

REPO_RAW = "https://raw.githubusercontent.com/dizcat-O/Dizcat-s-Steel-Diver-Sub-Wars-Mod-Manager/main"


def deterministic_pack(folder, out, tex=None):
    """Zip with fixed timestamps so rebuilding an unchanged mod gives the same hash. preview.png becomes preview.t3x."""
    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
        for p in sorted(Path(folder).rglob("*")):
            if p.is_file():
                if p.name == "preview.png" and p.parent == Path(folder):
                    continue
                if p.name in ("thumb.png", "hull.png") and p.relative_to(folder).parts[0] == "options":
                    info = zipfile.ZipInfo(p.relative_to(folder).with_suffix(".t3x").as_posix(), date_time=(2026, 1, 1, 0, 0, 0))
                    info.compress_type = zipfile.ZIP_DEFLATED
                    z.writestr(info, preview.to_t3x(Image.open(p), "rgba8888"))
                    continue
                info = zipfile.ZipInfo(p.relative_to(folder).as_posix(), date_time=(2026, 1, 1, 0, 0, 0))
                info.compress_type = zipfile.ZIP_DEFLATED
                info.external_attr = 0o644 << 16
                z.writestr(info, p.read_bytes())
        if tex is not None:
            info = zipfile.ZipInfo("preview.t3x", date_time=(2026, 1, 1, 0, 0, 0))
            info.compress_type = zipfile.ZIP_DEFLATED
            z.writestr(info, tex)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--check", action="store_true")
    ap.add_argument("--romfs", action="append")
    a = ap.parse_args()
    sources = sorted(p for p in (ROOT / "store" / "src").iterdir() if (p / "mod.json").is_file()) if (ROOT / "store" / "src").is_dir() else []
    entries, seen = [], set()
    for src in sources:
        with package.Mod(src) as mod:
            mod.validate(a.romfs)
            m = mod.manifest
            if m["id"] in seen:
                sys.exit(f"duplicate id {m['id']}")
            seen.add(m["id"])
            if a.check:
                print("ok", m["id"])
                continue
            out = ROOT / "store" / "mods" / f"{m['id']}.sdmod"
            out.parent.mkdir(parents=True, exist_ok=True)
            png = src / "preview.png"
            if not png.is_file():
                sys.exit(f"{m['id']}: store mods need a preview.png")
            tex = preview.png_to_tex(Image.open(png))
            deterministic_pack(src, out, tex)
            pdir = ROOT / "store" / "previews"
            pdir.mkdir(parents=True, exist_ok=True)
            (pdir / f"{m['id']}.t3x").write_bytes(tex)
            data = out.read_bytes()
            entries.append({
                "id": m["id"], "name": m["name"], "version": m["version"], "author": m["author"],
                "description": m["description"], "tags": m.get("tags", []),
                **({"icon": m["icon"]} if isinstance(m.get("icon"), int) else {}),
                "size": len(data), "sha256": hashlib.sha256(data).hexdigest(),
                "url": f"{REPO_RAW}/store/mods/{m['id']}.sdmod",
                "preview": f"{REPO_RAW}/store/previews/{m['id']}.t3x",
            })
    if not a.check:
        index = {"schema": 1, "updated": datetime.date.today().isoformat(), "mods": entries}
        (ROOT / "store" / "index.json").write_text(json.dumps(index, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
        print(f"store/index.json: {len(entries)} mod(s)")


if __name__ == "__main__":
    main()
