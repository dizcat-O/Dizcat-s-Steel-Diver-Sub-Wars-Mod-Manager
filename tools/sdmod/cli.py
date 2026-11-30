"""sdmod command line: dump / validate / pack / build / install.

  sdmod dump <file.bxml>                         print a .bxml as readable XML
  sdmod validate <mod> [--romfs DIR ...]         check a mod folder or .sdmod (patches are dry-run when --romfs is given)
  sdmod pack <mod folder> -o <file.sdmod>        zip a mod
  sdmod build <mod> ... --romfs DIR ... -o OUT   apply mods (in order) to your game files; OUT is a luma romfs overlay
  sdmod install <mod> ... --romfs DIR ... --sd H:\\   build straight into <sd>/luma/titles/<id>/romfs and record the mods
"""
import argparse
import json
import shutil
import sys
import tempfile
import xml.etree.ElementTree as ET
from pathlib import Path

from . import lmxb, package


def cmd_dump(a):
    doc = lmxb.parse(Path(a.file).read_bytes())

    def conv(node, parent):
        tag = node.tag or "node"
        el = ET.SubElement(parent, tag if tag[0].isalpha() or tag[0] == "_" else "_" + tag)
        for t, name, v in node.attrs:
            if t == lmxb.T_TAG:
                continue
            el.set(name, f"[blob {len(v)} bytes]" if t == lmxb.T_BLOB else lmxb.decode_value(t, v))
        for c in node.children:
            conv(c, el)

    root = ET.Element("bxml")
    for r in doc.roots:
        conv(r, root)
    ET.indent(root)
    sys.stdout.write(ET.tostring(root, encoding="unicode") + "\n")


def cmd_validate(a):
    mod = package.Mod(a.mod)
    warnings = mod.validate(a.romfs or None)
    print(f"ok: {mod.manifest['name']} {mod.manifest['version']} ({len(mod.romfs_files())} files, {len(mod.patch_files())} patches)")
    for w in warnings:
        print("warning:", w)


def cmd_pack(a):
    out = package.pack(a.folder, a.out)
    print("wrote", out, out.stat().st_size, "bytes")


def _build(mods, romfs, out):
    owner = {}
    for m in mods:
        for rel in m.build(romfs, out):
            if rel in owner and owner[rel] != m.id:
                print(f"note: {rel} changed by {owner[rel]} and {m.id} (the later one wins)")
            owner[rel] = m.id
    return owner


def cmd_build(a):
    out = Path(a.out)
    if out.exists():
        shutil.rmtree(out)
    owner = _build([package.Mod(m) for m in a.mods], a.romfs, out)
    print(f"built {len(owner)} files into {out}")


def cmd_install(a):
    """Build the mods into the SD card and register them the way the 3DS manager does (mods/ + state.json)."""
    mods = [package.Mod(m) for m in a.mods]
    for m in mods:
        m.validate()
    sd = Path(a.sd)
    target = sd / "luma" / "titles" / package.TITLE_ID / "romfs"
    state = sd / "3ds" / "SDSWModManager"
    old = state / "state.json"
    if old.is_file():                                   # take back only what the manager wrote before
        for rel in json.loads(old.read_text(encoding="utf-8")).get("files", {}):
            f = target / rel
            if f.is_file():
                f.unlink()
    owner = _build(mods, a.romfs, target)
    (state / "mods").mkdir(parents=True, exist_ok=True)
    for m, src in zip(mods, a.mods):
        dst = state / "mods" / f"{m.id}.sdmod"
        m.close()
        package.pack(src, dst) if Path(src).is_dir() else shutil.copyfile(src, dst)
    old.write_text(json.dumps({
        "schema": 1,
        "mods": [{"id": m.id, "enabled": True} for m in mods],
        "files": owner}, indent=1), encoding="utf-8")
    print(f"installed {len(mods)} mod(s), {len(owner)} files -> {target}")


def cmd_gamedata(a):
    """Copy the data files patches work on (merged: update over base) to <sd>/3ds/SDSWModManager/game."""
    out = Path(a.sd) / "3ds" / "SDSWModManager" / "game"
    folders = a.folders or ["text", "bxml", "worlds", "amx", "textures/decal_*"]     # decal_*: the game's emblems (Hull Emblem)
    seen = {}
    for root in a.romfs:                                  # earlier roots win (update first)
        for folder in folders:
            found = Path(root).glob(folder) if "*" in folder else (Path(root) / folder).rglob("*")
            for p in sorted(found):
                if p.is_file():
                    seen.setdefault(p.relative_to(root).as_posix(), p)
    total = 0
    for rel, src in seen.items():
        dst = out / rel
        dst.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(src, dst)
        total += src.stat().st_size
    print(f"copied {len(seen)} files ({total / 1e6:.1f} MB) to {out}")


def main(argv=None):
    ap = argparse.ArgumentParser(prog="sdmod", description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("dump"); p.add_argument("file"); p.set_defaults(fn=cmd_dump)
    p = sub.add_parser("validate"); p.add_argument("mod"); p.add_argument("--romfs", action="append"); p.set_defaults(fn=cmd_validate)
    p = sub.add_parser("pack"); p.add_argument("folder"); p.add_argument("-o", "--out", required=True); p.set_defaults(fn=cmd_pack)
    p = sub.add_parser("build"); p.add_argument("mods", nargs="+"); p.add_argument("--romfs", action="append", required=True)
    p.add_argument("-o", "--out", required=True); p.set_defaults(fn=cmd_build)
    p = sub.add_parser("gamedata"); p.add_argument("--romfs", action="append", required=True); p.add_argument("--sd", required=True)
    p.add_argument("--folders", nargs="*"); p.set_defaults(fn=cmd_gamedata)
    p = sub.add_parser("install"); p.add_argument("mods", nargs="+"); p.add_argument("--romfs", action="append", required=True)
    p.add_argument("--sd", required=True); p.set_defaults(fn=cmd_install)
    a = ap.parse_args(argv)
    try:
        a.fn(a)
    except (package.ModError, package.patchmod.PatchError) as e:
        print("error:", e, file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
