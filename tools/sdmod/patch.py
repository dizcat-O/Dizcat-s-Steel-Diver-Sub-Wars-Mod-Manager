"""Patch descriptions for .bxml game data (stats, names, text ...).

A mod ships *patches*, not modified copies of the game's files: the manager applies them to the player's own game data,
so a mod never redistributes Nintendo / Vitei files and several mods can change different values of the same file.

Patch file (JSON):
  {
    "file": "text/*_English.bxml",                 romfs path, '*' allowed; looked up in the update, then the base game
    "ops": [
      {"match": {"tag": "string", "key": "mode_sub_name01"},      all nodes with this tag and these attribute values
       "set":    {"text": "Dizcat Sub", "scaleH:float": "0.3"},   attribute -> value ("name:type" creates / retypes,
                                                                   type = str | int | float; arrays: "1 2 3")
       "delete": ["unused_attribute"],                            remove attributes
       "remove": false,                                           true = remove the node itself
       "add_child": {"tag": "string", "attrs": {"key": "k", "text": "t"}}   append a child element
      }
    ]
  }
"""
import fnmatch
import json
from pathlib import Path

from . import lmxb

TYPE_NAMES = {"str": lmxb.T_STR, "int": lmxb.T_INT, "float": lmxb.T_FLOAT}


class PatchError(Exception):
    pass


def _walk(nodes):
    for n in nodes:
        yield n
        yield from _walk(n.children)


def _attr_map(node):
    return {name: (t, v) for t, name, v in node.attrs}


def _matches(node, match):
    if "tag" in match and node.tag != match["tag"]:
        return False
    am = _attr_map(node)
    for k, want in match.items():
        if k == "tag":
            continue
        if k not in am or lmxb.decode_value(*am[k]) != str(want):
            return False
    return True


def _set_attr(node, spec_name, value):
    name, _, tname = spec_name.partition(":")
    for i, (t, n, v) in enumerate(node.attrs):
        if n == name:
            nt = TYPE_NAMES[tname] if tname else t
            if nt == lmxb.T_BLOB:
                raise PatchError(f"attribute {name} is binary data, replace it with a file mod")
            node.attrs[i] = (nt, name, lmxb.encode_value(nt, str(value)))
            return
    if not tname:
        raise PatchError(f"attribute {name!r} does not exist; write {name}:str / :int / :float to create it")
    node.attrs.append((TYPE_NAMES[tname], name, lmxb.encode_value(TYPE_NAMES[tname], str(value))))


def apply_ops(doc, ops):
    """Apply the ops to a parsed document; returns the number of nodes touched."""
    touched = 0
    for op in ops:
        match = op.get("match", {})
        found = [n for n in _walk(doc.roots) if _matches(n, match)]
        if not found and not op.get("optional"):
            raise PatchError(f"nothing matches {match}")
        for n in found:
            touched += 1
            for name, value in op.get("set", {}).items():
                _set_attr(n, name, value)
            for name in op.get("delete", []):
                n.attrs = [a for a in n.attrs if a[1] != name]
            if "add_child" in op:
                spec = op["add_child"]
                child = lmxb.Node()
                child.attrs.append((lmxb.T_TAG, spec["tag"], b""))
                for name, value in spec.get("attrs", {}).items():
                    nm, _, tname = name.partition(":")
                    t = TYPE_NAMES.get(tname, lmxb.T_STR)
                    child.attrs.append((t, nm, lmxb.encode_value(t, str(value))))
                n.children.append(child)
        if any(op.get("remove") for _ in [0]) and found:
            _remove(doc.roots, set(map(id, found)))
    return touched


def _remove(nodes, ids):
    nodes[:] = [n for n in nodes if id(n) not in ids]
    for n in nodes:
        _remove(n.children, ids)


def find_game_file(romfs_dirs, rel):
    """First existing romfs/<rel> among the given folders (update first, then base)."""
    for d in romfs_dirs:
        p = Path(d) / rel
        if p.is_file():
            return p
    return None


def expand_pattern(romfs_dirs, pattern):
    """All romfs-relative paths matching a (possibly wildcard) pattern, deduplicated."""
    seen = {}
    for d in romfs_dirs:
        base = Path(d)
        for p in base.rglob("*"):
            if p.is_file():
                rel = p.relative_to(base).as_posix()
                if fnmatch.fnmatch(rel, pattern):
                    seen.setdefault(rel, p)
    return seen


def apply_patch_file(patch, romfs_dirs, out_root):
    """Apply one patch description (dict) and write the patched files under out_root. Returns the written rel paths."""
    pattern = patch["file"]
    targets = expand_pattern(romfs_dirs, pattern)
    if not targets:
        raise PatchError(f"game file not found: {pattern}")
    written = []
    for rel, src in sorted(targets.items()):
        out = Path(out_root) / rel
        base = out.read_bytes() if out.is_file() else src.read_bytes()      # stack on top of earlier patches
        doc = lmxb.parse(base)
        apply_ops(doc, patch["ops"])
        out.parent.mkdir(parents=True, exist_ok=True)
        out.write_bytes(lmxb.serialize(doc))
        written.append(rel)
    return written


def load_patch(path):
    return json.loads(Path(path).read_text(encoding="utf-8"))
