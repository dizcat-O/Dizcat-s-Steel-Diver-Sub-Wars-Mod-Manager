# Game data that mods can touch

Everything below is in the game's romfs (update v5.5.0 overrides the base game file by file).

| Folder | Content | Mod type |
|---|---|---|
| `bxml/` | `pscope_plyNN.bxml` (submarine model / animation names, collision), `pscope_plyNN_stats.bxml` (stats), `level_data.bxml` (XP table), explosions, morse, buildinfo | patch |
| `text/` | one `.bxml` per language (`US_English`, `EU_French` ...): every string of the game | patch |
| `worlds/` | stage definitions, crew stats (`crew_stats.bxml`), menu 3D scenes | patch |
| `textures/` | `plymsk_*` paint masks (`.bxml` with a texture blob), standalone texture `.bin` files | replacement file |
| `models/` | `.bcmdl` (CGFX) models | replacement file (new models need an exporter) |
| `audiores/` | `sound_data.bcsar` and its map | replacement file |
| `amx/` | the 124 Pawn game scripts | replacement file |
| `layouts/`, `fonts/`, `banner/`, `shaders/`, `hmaps/` | UI layouts, fonts, banner, shaders, height maps | replacement file |

## Submarine stats (`pscope_plyNN_stats.bxml`)

One `<actor>` element; the interesting attributes: `torpedoMax`, `torpedoReplenishTime`, `maxTurn`, `aboveAccel`,
`belowAccel`, `damageRate`, `diveRate` (levels 1 to 10, converted to physical values by the game, see the crew notes in the
[reverse engineering project](https://github.com/dizcat-O/Steel-Diver-Sub-Wars-Save-Editor-3DS/blob/main/docs/SAVE_FORMAT.md)),
`crewCount`, `waterline`, drag values and the torpedo timings.

Submarine names live in the text files: `mode_sub_nameNN` (menus) and `lobby_sub_nameNN` (lobby), `NN` starting at 01
(the lobby also has a `00`).

## The `.bxml` format (LMXB)

```text
header   'LMXB' | u32 version = 1 | u32 offset of the document node (0x0C)
node     20 bytes: parent, next sibling, first child, attribute count, attribute table offset (absolute offsets)
attr     24 bytes: type, crc32(name), name offset, name length (with NUL), value offset, value length
         type 1 = element tag (the name is the tag), 2 = blob, 3 = string (with NUL), 5 = int32[], 7 = float32[]
layout   document node, nodes in pre-order, attribute tables in the same order, then the string pool
pool     per attribute: name, then value; items are 4-byte aligned; an item whose length needs no padding is stored once
         and shared; empty values point at the start of the pool; a zero word reuses the latest all-zero word;
         strings with padding are stored every time; files with a blob start the pool and the blob on 128-byte boundaries
```

`tools/sdmod/lmxb.py` implements this and reproduces 707 of 709 game files byte for byte.
