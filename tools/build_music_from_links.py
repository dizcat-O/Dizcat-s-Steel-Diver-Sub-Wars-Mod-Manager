"""Build the personal music mod so that the 3DS downloads each song from a link YOU host (nothing goes to the community store).

  1. python tools/make_music_mod.py <your audio files> --name "My Title Music" --out local_mods/my-title-music ...   (done once)
  2. upload the converted files (Downloads/Audio/converted/*.bcstm) wherever you like and write the direct https links in links.txt
  3. python tools/build_music_from_links.py links.txt [--mod local_mods/my-title-music] [--package-url https://.../my-title-music.sdmod]

Every link is downloaded once and compared with the converted file (so a link that serves a web page, or a changed file, is caught here and not
on the console). Result in local_store_online/: my-title-music.sdmod (a few KB: covers and the links) and index.json (a one-mod store index).
Upload those two as well, then on the 3DS: Tools > Add a local store, type the link of index.json.
"""
import argparse
import hashlib
import json
import shutil
import sys
import urllib.request
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
from sdmod import package  # noqa: E402


def read_links(path):
    links = {}
    for line in Path(path).read_text(encoding="utf-8").splitlines():
        line = line.strip()
        if not line or line.startswith("#") or "=" not in line:
            continue
        name, _, url = line.partition("=")
        if url.strip():
            links[name.strip()] = url.strip()
    return links


def fetch(url):
    req = urllib.request.Request(url, headers={"User-Agent": "SDSWModManager-check/1.0"})
    with urllib.request.urlopen(req, timeout=120) as r:
        return r.read()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("links")
    ap.add_argument("--mod", default=str(ROOT / "local_mods" / "my-title-music"))
    ap.add_argument("--package-url", default="https://CHANGE-ME/my-title-music.sdmod")
    ap.add_argument("--out", default=str(ROOT / "local_store_online"))
    a = ap.parse_args()
    links = read_links(a.links)
    mod = Path(a.mod)
    meta = json.loads((mod / "mod.json").read_text(encoding="utf-8"))
    out = Path(a.out)
    shutil.rmtree(out, ignore_errors=True)
    work = out / "_work"
    shutil.copytree(mod, work)
    bad = 0
    for ch in meta["options"][0]["choices"]:
        if ch.get("empty"):
            continue
        fname = f"{ch['id']}.bcstm"
        url = links.get(fname)
        if not url:
            print(f"MISSING link for {fname}")
            bad += 1
            continue
        if not url.startswith("https://"):
            print(f"{fname}: the link must start with https://")
            bad += 1
            continue
        rom = work / "options" / "track" / ch["id"] / "romfs"
        local = next(rom.rglob("*.bcstm"))
        want = local.read_bytes()
        try:
            got = fetch(url)
        except Exception as e:                              # noqa: BLE001
            print(f"{fname}: cannot download ({e})")
            bad += 1
            continue
        if got != want:
            print(f"{fname}: the link does not serve the converted file ({len(got)} bytes instead of {len(want)}): is it a web page, or another file?")
            bad += 1
            continue
        ch["remote"] = {"path": local.relative_to(rom).as_posix(), "url": url, "sha256": hashlib.sha256(want).hexdigest(), "size": len(want)}
        shutil.rmtree(rom)
        print(f"{fname}: ok ({len(want) / 1e6:.2f} MB)")
    if bad:
        sys.exit(f"{bad} problem(s): nothing built")
    (work / "mod.json").write_text(json.dumps(meta, indent=2) + "\n", encoding="utf-8")
    pkg = out / "my-title-music.sdmod"
    with zipfile.ZipFile(pkg, "w", zipfile.ZIP_DEFLATED) as z:
        for p in sorted(work.rglob("*")):
            if p.is_file():
                z.write(p, p.relative_to(work).as_posix())
    package.Mod(pkg).validate()
    data = pkg.read_bytes()
    shutil.rmtree(work)
    entry = {"id": meta["id"], "name": meta["name"], "version": meta["version"], "author": meta.get("author", "me"), "description": meta["description"],
             "tags": meta.get("tags", []), "size": len(data), "sha256": hashlib.sha256(data).hexdigest(), "url": a.package_url}
    if isinstance(meta.get("icon"), int):
        entry["icon"] = meta["icon"]
    (out / "index.json").write_text(json.dumps({"schema": 1, "mods": [entry]}, indent=2) + "\n", encoding="utf-8")
    print(f"\n{pkg}  ({len(data) / 1024:.0f} KB)\n{out / 'index.json'}")
    if "CHANGE-ME" in a.package_url:
        print("\nNext: upload my-title-music.sdmod, then run this again with --package-url <its direct link>, then upload index.json.")


if __name__ == "__main__":
    main()
