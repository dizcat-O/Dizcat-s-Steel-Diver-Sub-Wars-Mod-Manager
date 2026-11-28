"""Serve your own mods to the 3DS over your home Wi-Fi: a private local store, nothing is published anywhere.

  python tools/serve_local_store.py local_mods/my-title-music [more mod folders] [--port 8000] [--ip 192.168.1.20] [--build-only]

For every mod folder it builds a small .sdmod, moves each big single-file choice (a song, for example) out of it into a download that the app
fetches only when you pick that choice, writes an index.json and starts a web server on your PC.
On the 3DS: Mod Manager > Tools > "Add a local store (PC)", type the PC's address printed below, then open the Store tab: your mods are
listed after the community ones. Keep this window open while you install / pick songs; the PC and the 3DS must be on the same Wi-Fi.
(Windows may ask to allow Python through the firewall for private networks: allow it.)
"""
import argparse
import functools
import hashlib
import http.server
import json
import shutil
import socket
import sys
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
from sdmod import package  # noqa: E402

BIG = 200 * 1024


def lan_ip():
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    try:
        s.connect(("10.255.255.255", 1))               # no packet is sent: it only picks the interface
        return s.getsockname()[0]
    except OSError:
        return "127.0.0.1"
    finally:
        s.close()


def build_mod(folder, out, base_url):
    folder = Path(folder)
    meta = json.loads((folder / "mod.json").read_text(encoding="utf-8"))
    work = out / "_work" / meta["id"]
    shutil.rmtree(work, ignore_errors=True)
    shutil.copytree(folder, work)
    moved = 0
    for opt in meta.get("options", []):
        for ch in opt["choices"]:
            rom = work / "options" / opt["id"] / ch["id"] / "romfs"
            files = [p for p in rom.rglob("*") if p.is_file()] if rom.is_dir() else []
            if len(files) == 1 and files[0].stat().st_size > BIG:
                data = files[0].read_bytes()
                sha = hashlib.sha256(data).hexdigest()
                name = f"{meta['id']}-{opt['id']}-{ch['id']}-{sha[:12]}.bin"
                (out / "files").mkdir(parents=True, exist_ok=True)
                (out / "files" / name).write_bytes(data)
                ch["remote"] = {"path": files[0].relative_to(rom).as_posix(), "url": f"{base_url}/files/{name}", "sha256": sha, "size": len(data)}
                shutil.rmtree(rom)
                moved += 1
    (work / "mod.json").write_text(json.dumps(meta, indent=2) + "\n", encoding="utf-8")
    pkg = out / "mods" / f"{meta['id']}.sdmod"
    pkg.parent.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(pkg, "w", zipfile.ZIP_DEFLATED) as z:
        for p in sorted(work.rglob("*")):
            if p.is_file():
                z.write(p, p.relative_to(work).as_posix())
    package.Mod(pkg).validate()
    data = pkg.read_bytes()
    entry = {"id": meta["id"], "name": meta["name"], "version": meta["version"], "author": meta.get("author", "me"),
             "description": meta["description"], "tags": meta.get("tags", []),
             "size": len(data), "sha256": hashlib.sha256(data).hexdigest(), "url": f"{base_url}/mods/{meta['id']}.sdmod"}
    if isinstance(meta.get("icon"), int):
        entry["icon"] = meta["icon"]
    print(f"{meta['id']}: {len(data) / 1024:.0f} KB package, {moved} download(s) of {sum(f.stat().st_size for f in (out / 'files').glob('*')) / 1e6 if (out / 'files').is_dir() else 0:.1f} MB served")
    return entry


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("mods", nargs="+")
    ap.add_argument("--port", type=int, default=8000)
    ap.add_argument("--ip")
    ap.add_argument("--out", default=str(ROOT / "local_store"))
    ap.add_argument("--build-only", action="store_true")
    a = ap.parse_args()
    ip = a.ip or lan_ip()
    base = f"http://{ip}:{a.port}"
    out = Path(a.out)
    shutil.rmtree(out, ignore_errors=True)
    out.mkdir(parents=True)
    entries = [build_mod(m, out, base) for m in a.mods]
    shutil.rmtree(out / "_work", ignore_errors=True)
    (out / "index.json").write_text(json.dumps({"schema": 1, "mods": entries}, indent=2) + "\n", encoding="utf-8")
    print(f"\nindex: {base}/index.json")
    if a.build_only:
        return
    print(f"\nOn the 3DS: Mod Manager > Tools > Add a local store (PC) > type  {ip}   (the port {a.port} is added for you)")
    print("Ctrl+C here to stop.\n")
    handler = functools.partial(http.server.SimpleHTTPRequestHandler, directory=str(out))
    with http.server.ThreadingHTTPServer(("0.0.0.0", a.port), handler) as srv:
        try:
            srv.serve_forever()
        except KeyboardInterrupt:
            print("stopped")


if __name__ == "__main__":
    main()
