# The `.sdmod` format (schema 1)

A mod is a folder, or the same folder zipped as `name.sdmod`:

```text
mod.json                 required
patches/*.json           bxml patches (stats, texts, definitions)
romfs/<path>             raw replacement files, copied as they are to the game's romfs
preview.png              optional, shown in the store (max 256x128)
README.md                optional
```

At least one of `patches/` or `romfs/` is needed. Paths are relative, never absolute, never contain `..`.

## mod.json

```json
{
  "schema": 1,
  "id": "turbo-garfish",
  "name": "Turbo Garfish",
  "version": "1.0.0",
  "author": "Dizcat",
  "description": "Maxes the stats of the Garfish.",
  "game": { "title_ids": ["00040000000D7E00"] },
  "tags": ["stats"],
  "icon": 3,
  "requires": [],
  "conflicts": []
}
```

* `id`: lowercase letters, digits and `-`, 2 to 48 characters, unique in the store.
* `version`: `major.minor.patch`.
* `game.title_ids`: must contain `00040000000D7E00` (the game's title id, the same for the update).
* `preview.png` / `preview.tex` (optional for local mods, required for the store): 128x64 picture. `sdmod pack` converts the png into `preview.tex` (SDPV header + RGB565, Morton tiled), the app shows it next to the mod.
* `icon` (optional): 0 to 35, the game's submarine icon shown for the mod in the manager. Default: one derived from the id.
* `requires` / `conflicts`: ids of other mods (used by the manager, informational for now).

## Patches

`patches/*.json`, applied in file name order, each one on top of the previous result.

```json
{
  "file": "text/*_English.bxml",
  "ops": [
    { "match": { "tag": "string", "key": "mode_sub_name01" },
      "set":   { "text": "Dizcat Sub" } }
  ]
}
```

* `file`: romfs path, `*` allowed. The game's own file is looked up in the update romfs first, then in the base game.
* `match`: the node's tag and any attribute values (compared as text). Every matching node is touched. A patch whose
  `match` finds nothing is an error, unless the op has `"optional": true`.
* `set`: attribute to value. The attribute keeps its type (string, integer array, float array); write `name:int`,
  `name:float` or `name:str` to create an attribute or change its type. Arrays are space separated (`"26.6 2 32"`).
* `delete`: list of attribute names to remove.
* `remove`: `true` removes the matching nodes.
* `add_child`: `{ "tag": "string", "attrs": { "key": "k", "text": "t" } }` appends a child element.

Binary attributes (texture data) cannot be patched: ship the replacement file under `romfs/` instead.

## Installing

The manager builds the effect of all enabled mods, in order, into `sd:/luma/titles/00040000000D7E00/romfs/` and records
which mod wrote which file in `sd:/3ds/SDSWModManager/installed.json`. When two mods write the same file, the later one
wins and the manager warns. Patches stack: two mods that patch different values of one file both apply.

## Script patches (`"kind": "amx"`)

The game logic lives in Pawn scripts (`amx/*.amx`). A patch file with `"kind": "amx"` rewrites text constants of their data
section, so a mod never ships the scripts themselves:

```json
{ "file": "amx/mode_*.amx", "kind": "amx",
  "ops": [ { "replace_string": { "find": "decal_%d", "with": "starl", "occurrence": 0 }, "optional": true } ] }
```

* `find` is the whole string, `occurrence` (default 0) counts the matches in that script, `with` must be printable ASCII and
  not longer than `find`. `optional` skips scripts that do not contain it; the patch fails if no script changed.
* Example: the Hull Emblem mods (`tools/gen_emblem_mods.py`) point the hull number texture names at their own textures.
