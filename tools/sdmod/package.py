"""The .sdmod package: a zip with mod.json, optional romfs/ (raw replacement files) and patches/*.json (bxml patches)."""
import json
import re
import zipfile
from pathlib import Path

from . import patch as patchmod

TITLE_ID = "00040000000D7E00"
ID_RE = re.compile(r"^[a-z0-9][a-z0-9\-]{1,47}$")
VER_RE = re.compile(r"^\d+\.\d+\.\d+$")
SCHEMA = 1
LAN_HTTP = re.compile(r"^http://(10\.\d+\.\d+\.\d+|192\.168\.\d+\.\d+|172\.(1[6-9]|2\d|3[01])\.\d+\.\d+)(:\d+)?/")   # a local store on your own network


class ModError(Exception):
    pass


def _safe_rel(rel):
    p = Path(rel)
    if p.is_absolute() or ".." in p.parts or rel.startswith(("/", "\\")):
        raise ModError(f"unsafe path in mod: {rel}")
    return p.as_posix()


class Mod:
    """A mod opened from a folder or from an .sdmod file."""

    def __init__(self, source):
        self.source = Path(source)
        self._zip = None
        if self.source.is_file():
            self._zip = zipfile.ZipFile(self.source)
            names = self._zip.namelist()
            self._read = lambda n: self._zip.read(n)
        elif self.source.is_dir():
            names = [p.relative_to(self.source).as_posix() for p in self.source.rglob("*") if p.is_file()]
            self._read = lambda n: (self.source / n).read_bytes()
        else:
            raise ModError(f"no such mod: {source}")
        self.names = sorted(_safe_rel(n) for n in names)
        if "mod.json" not in self.names:
            raise ModError("mod.json missing")
        self.manifest = json.loads(self._read("mod.json").decode("utf-8"))

    def read(self, name):
        return self._read(name)

    def close(self):
        if self._zip:
            self._zip.close()
            self._zip = None

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.close()

    @property
    def id(self):
        return self.manifest["id"]

    def romfs_files(self):
        return [n for n in self.names if n.startswith("romfs/")]

    def patch_files(self):
        return [n for n in self.names if n.startswith("patches/") and n.endswith(".json")]

    def validate(self, game_romfs=None):
        """Raise ModError on a problem; returns a list of warnings. With game_romfs the patches are dry-run."""
        m, warnings = self.manifest, []
        if m.get("schema") != SCHEMA:
            raise ModError(f"schema must be {SCHEMA}")
        for key in ("id", "name", "version", "author", "description"):
            if not isinstance(m.get(key), str) or not m[key].strip():
                raise ModError(f"mod.json: '{key}' is required")
        if not ID_RE.match(m["id"]):
            raise ModError("mod.json: id must be lowercase letters, digits and '-' (2-48 chars)")
        if not VER_RE.match(m["version"]):
            raise ModError("mod.json: version must look like 1.2.3")
        tids = m.get("game", {}).get("title_ids", [TITLE_ID])
        if TITLE_ID not in tids:
            raise ModError(f"mod.json: game.title_ids must include {TITLE_ID}")
        for o in m.get("options", []):
            if not ID_RE.match(str(o.get("id", ""))) or not o.get("name") or not 1 <= len(o.get("choices", [])) <= 48:
                raise ModError("mod.json: bad option (id, name, 1 to 48 choices)")
            em = o.get("emblem")
            if em is not None:
                if not isinstance(em, dict) or not all(isinstance(em.get(k), str) and em[k] for k in ("left", "right", "template")):
                    raise ModError(f"option {o['id']}: an emblem block needs 'left', 'right' and 'template'")
                for k in ("left", "right", "template"):
                    _safe_rel(em[k])
            for c in o["choices"]:
                if not ID_RE.match(str(c.get("id", ""))) or not c.get("name"):
                    raise ModError("mod.json: bad choice (id, name)")
                rem = c.get("remote")
                if rem is not None:
                    ok = (isinstance(rem, dict) and (str(rem.get("url", "")).startswith("https://") or LAN_HTTP.match(str(rem.get("url", ""))))
                          and re.fullmatch(r"[0-9a-f]{64}", str(rem.get("sha256", "")))
                          and isinstance(rem.get("size"), int) and 0 < rem["size"] <= 32 * 1024 * 1024 and isinstance(rem.get("path"), str))
                    if not ok:
                        raise ModError(f"option {o['id']}/{c['id']}: a remote choice needs url (https), sha256, size and path")
                    _safe_rel(rem["path"])
                elif c.get("game") is not None:
                    if not isinstance(c["game"], str) or not em:
                        raise ModError(f"option {o['id']}/{c['id']}: a 'game' choice needs a path and the option's emblem block")
                    _safe_rel(c["game"])
                    if game_romfs:
                        from . import emblem as emb
                        src = emb.find_game_file(game_romfs, c["game"])
                        try:
                            emb.rgba_from_bxml(src.read_bytes()) if src else None
                        except ValueError as e:
                            raise ModError(f"option {o['id']}/{c['id']}: {e}")
                        if src is None:
                            raise ModError(f"option {o['id']}/{c['id']}: game file not found: {c['game']}")
                elif not c.get("empty") and not any(n.startswith(f"options/{o['id']}/{c['id']}/") for n in self.names):
                    raise ModError(f"option {o['id']}/{c['id']} has no files")
        if len(m.get("options", [])) > 3:
            raise ModError("mod.json: at most 3 options")
        if not self.romfs_files() and not self.patch_files() and not m.get("options"):
            raise ModError("a mod needs romfs/ files, patches/*.json or options")
        for n in self.patch_files():
            try:
                p = json.loads(self.read(n).decode("utf-8"))
            except ValueError as e:
                raise ModError(f"{n}: invalid JSON ({e})")
            if not isinstance(p.get("file"), str) or not isinstance(p.get("ops"), list) or not p["ops"]:
                raise ModError(f"{n}: needs 'file' and a non-empty 'ops' list")
            if game_romfs:
                import tempfile
                with tempfile.TemporaryDirectory() as td:
                    try:
                        patchmod.apply_patch_file(p, game_romfs, td)
                    except patchmod.PatchError as e:
                        raise ModError(f"{n}: {e}")
        for n in self.romfs_files():
            if len(n) > 200:
                warnings.append(f"long path: {n}")
        return warnings

    def build(self, romfs_dirs, out_root, choices=None):
        """Write this mod's effect into out_root (a luma romfs overlay folder). Returns the list of files written.
        choices: {option id: choice id}; the first choice of every option by default."""
        out_root = Path(out_root)
        written = []
        for o in self.manifest.get("options", []):
            pick = (choices or {}).get(o["id"], o["choices"][0]["id"])
            chosen = next((c for c in o["choices"] if c["id"] == pick), o["choices"][0])
            if chosen.get("remote") or chosen.get("empty"):
                continue                                              # downloaded by the app / nothing to add
            if chosen.get("game"):                                    # one of the game's emblems, cut in two for the hull
                from . import emblem as emb
                em = o["emblem"]
                src, tpl = emb.find_game_file(romfs_dirs, chosen["game"]), emb.find_game_file(romfs_dirs, em["template"])
                if src is None or tpl is None:
                    raise ModError(f"game file not found: {chosen['game'] if src is None else em['template']}")
                left, right = emb.halves(emb.rgba_from_bxml(src.read_bytes()), tpl.read_bytes())
                for rel, data in ((em["left"], left), (em["right"], right)):
                    dst = out_root / rel
                    dst.parent.mkdir(parents=True, exist_ok=True)
                    dst.write_bytes(data)
                    written.append(rel)
                continue
            prefix = f"options/{o['id']}/{pick}/romfs/"
            for n in self.names:
                if n.startswith(prefix):
                    dst = out_root / n[len(prefix):]
                    dst.parent.mkdir(parents=True, exist_ok=True)
                    dst.write_bytes(self.read(n))
                    written.append(n[len(prefix):])
        for n in self.romfs_files():
            rel = n[len("romfs/"):]
            dst = out_root / rel
            dst.parent.mkdir(parents=True, exist_ok=True)
            dst.write_bytes(self.read(n))
            written.append(rel)
        for n in self.patch_files():
            written += patchmod.apply_patch_file(json.loads(self.read(n).decode("utf-8")), romfs_dirs, out_root)
        return sorted(set(written))


def pack(folder, out_file):
    folder = Path(folder)
    Mod(folder).validate()
    from . import preview
    with zipfile.ZipFile(out_file, "w", zipfile.ZIP_DEFLATED) as z:
        for p in sorted(folder.rglob("*")):
            if p.is_file():
                rel = p.relative_to(folder).as_posix()
                if rel == "preview.png":                      # the console reads preview.t3x
                    from PIL import Image
                    z.writestr("preview.t3x", preview.png_to_tex(Image.open(p)))
                elif rel.startswith("options/") and (rel.endswith("/thumb.png") or rel.endswith("/hull.png")):
                    from PIL import Image
                    z.writestr(rel[:-4] + ".t3x", preview.to_t3x(Image.open(p), "rgba8888"))
                else:
                    z.write(p, rel)
    return Path(out_file)
