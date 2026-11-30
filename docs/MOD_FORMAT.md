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
* `preview.png` / `preview.t3x` (optional for local mods, required for the store): 128x64 picture. `sdmod pack` converts the png into `preview.t3x` (a tex3ds atlas, RGB565; needs devkitPro's tex3ds), the app shows it next to the mod.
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
* `{"replace_code": {"find": [cells], "with": [cells], "occurrence": 0}}` (app 1.7.1+) swaps a run of code cells of the same length
  (Pawn 3 opcodes, see `tools/sdmod/amxfile.py`; jumps are relative, so the run can move with the code). Example: Keep Sub Unlocks
  (`tools/gen_unlock_mod.py`) stops the title screen from locking submarines above your level again.

## Options

A mod can let the player choose between variants (the app shows them with `Y` on the mod, with a preview on a random submarine).

```json
"options": [ { "id": "emblem", "name": "Emblem", "choices": [ { "id": "star", "name": "Star" }, { "id": "gear", "name": "Gear" } ] } ]
```

* Up to 3 options of up to 48 choices (app 1.7.0 and later; older apps accept 12). The first choice is the default.
* The files of a choice live in `options/<option id>/<choice id>/romfs/...`; they are added to the overlay like `romfs/` files when
  the choice is selected. `options/<option>/<choice>/thumb.png` (32x32, converted to `thumb.t3x` by `sdmod pack` / `build_store.py`)
  is the picture shown in the chooser.
* The selection is stored in `state.json` (`"opts": { "emblem": "gear" }`) and used by the next apply.
* A mod with only options (no `romfs/`, no `patches/`) is valid, as long as every choice has files.
* An option can set `"hull": false` when its picture is not an emblem: the chooser then does not draw it on the submarine.
* `options/<option>/<choice>/hull.png` (optional): how the choice looks on the hull (the game draws the emblem slots in grey
  shades); the chooser's big preview uses it, the grid uses `thumb.png`.

### The game's own emblems (`"game"` choices)

The game has 31 emblem pictures it never uses (`textures/decal_01.bxml` .. `decal_31.bxml`, 32x32). A choice can point at one of
them instead of bringing files; the option then needs an `emblem` block saying where the two 16x32 halves go and which game
texture they are shaped like:

```json
{ "id": "emblem", "name": "Emblem",
  "emblem": { "left": "textures/embl.bxml", "right": "textures/embr.bxml", "template": "textures/decal_0.bxml" },
  "choices": [ { "id": "mario", "name": "Mario", "game": "textures/decal_30.bxml" } ] }
```

Nothing of the game is shipped: the app (and `sdmod build`) read the picture from the player's own game files when the chooser
opens and when the mod is applied. With the SD folder fallback, copy those textures with `sdmod gamedata` (it now includes
`textures/decal_*`).
* `tools/gen_emblem_mods.py` and `tools/gen_title_music.py` build the two store mods that use options.
* Your own song: `tools/make_music_mod.py "song.mp3" --name "..." --update-romfs ... --base-romfs ...` makes a personal mod folder for
  `sd:/3ds/SDSWModManager/mods/` (needs ffmpeg). Do not publish songs you did not write.

### Choices that are downloaded on demand, or empty

A choice does not have to ship its files inside the mod:

```json
{ "id": "original", "name": "Game's own music", "empty": true }
{ "id": "sonar", "name": "Sonar synthwave",
  "remote": { "path": "audiores/stream/Title_lr.n.327.dspadpcm.bcstm", "url": "https://.../sonar-8e7d963a8c7f.bcstm",
              "sha256": "...", "size": 1078144 } }
```

* `empty`: the choice adds nothing (the game's own files stay).
* `remote`: one file, fetched only when the user picks the choice in the chooser (the mod itself stays tiny). The app checks size and
  SHA-256, keeps it in `3ds/SDSWModManager/downloads/` and writes it to `path` of the overlay when the mods are applied. Put the hash in
  the file name so a CDN can never serve an older copy. Applying a mod whose chosen remote file is not downloaded yet fails with a clear message.
