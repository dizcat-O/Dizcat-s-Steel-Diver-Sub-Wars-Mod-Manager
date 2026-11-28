"""Publish the built CIA for the in-app updater: copies it to store/app/ and writes store/app.json.

  python tools/publish_app.py "Short release notes"

The version is read from app/Makefile (VERSION_MAJOR/MINOR/MICRO); bump it before every release, the console refuses to
install a CIA that is not newer than the installed one.
"""
import hashlib, json, re, shutil, sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
RAW = "https://raw.githubusercontent.com/dizcat-O/Dizcat-s-Steel-Diver-Sub-Wars-Mod-Manager/main/"

mk = (ROOT / "app" / "Makefile").read_text()
ver = ".".join(re.search(rf"VERSION_{p}\s*:=\s*(\d+)", mk).group(1) for p in ("MAJOR", "MINOR", "MICRO"))
cia = ROOT / "app" / "SDSW-Mod-Manager.cia"
dst = ROOT / "store" / "app" / f"SDSW-Mod-Manager-{ver}.cia"      # a new file name per release: the CDN caches each URL for minutes
dst.parent.mkdir(parents=True, exist_ok=True)
elf = ROOT / "app/SDSW-Mod-Manager.elf"
if elf.is_file() and ("v" + ver).encode() not in elf.read_bytes() and ver.encode() not in elf.read_bytes():
    sys.exit("the built program does not contain version " + ver + ": rebuild it first (clean the build folder)")
shutil.copyfile(cia, dst)
data = dst.read_bytes()
manifest = {"schema": 1, "version": ver, "size": len(data), "sha256": hashlib.sha256(data).hexdigest(),
            "url": RAW + f"store/app/SDSW-Mod-Manager-{ver}.cia", "notes": sys.argv[1] if len(sys.argv) > 1 else ""}
(ROOT / "store" / "app.json").write_text(json.dumps(manifest, indent=2) + "\n", newline="\n")
for old in sorted(dst.parent.glob("SDSW-Mod-Manager*.cia"), key=lambda f: f.stat().st_mtime)[:-2]:
    old.unlink()                                                     # keep this release and the previous one
print("published", ver, len(data), "bytes")
