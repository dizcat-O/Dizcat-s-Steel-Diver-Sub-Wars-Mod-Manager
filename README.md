# Dizcat's Steel Diver: Sub Wars Mod Manager

A mod manager and community store for **Steel Diver: Sub Wars** (Nintendo 3DS): install, enable, disable and share mods
such as new submarine stats and names, paint patterns, texts and sounds, without touching the game's files.

> Status: **milestone 0**. The mod format, the `.bxml` codec, the patch engine and the PC packaging tool are done and
> tested. The 3DS app and the store are next (see the roadmap). Unofficial fan project, not affiliated with Nintendo or Vitei.

## How it works

Mods are applied with **Luma3DS LayeredFS**: files placed in `sd:/luma/titles/00040000000D7E00/romfs/` replace the
game's files of the same path at launch, and removing them restores the original game. Nothing is written to the game
install, so mods are safe to add and remove. You need Luma3DS with **Enable game patching** turned on.

Most of the game's data is not code but small binary XML files (`.bxml`): submarine stats, texts, level and crew
definitions, paint patterns. A mod therefore ships **patches** ("set `maxTurn` of the Garfish to 10") instead of copies
of those files. The manager applies the patches to *your own* game data, so:

* a mod never redistributes Nintendo / Vitei files,
* several mods can change different values of the same file,
* mods stay tiny and easy to review.

Mods that bring new content (a texture, a sound) simply carry the replacement files.

## What mods can change

| Area | How | Status |
|---|---|---|
| Submarine stats (speed, turn, torpedoes, dive, crew slots) | `.bxml` patch | works (codec + patch engine tested) |
| Names and any text, in every language | `.bxml` patch | works |
| Level / world / crew definitions | `.bxml` patch | works |
| Paint patterns and decals | replacement files (texture blobs) | tooling in progress |
| Sounds and music | replacement `.bcsar` / streams | planned |
| "New" submarines | reuse one of the 39 slots: new name + stats + paint + reused or swapped model | possible with the above |
| New 3D submarine models | needs a CGFX exporter (GLB to 3DS) | research |
| Gameplay scripts (Pawn `.amx`) | replacement scripts + a Pawn toolchain | research |

Limits worth knowing: the game has a fixed number of submarine types (39, the save format reserves room for exactly
that), so new submarines replace an existing slot. Mods that change gameplay data must also be installed on the other
console in local multiplayer.

## Try it on a console (milestone 0 test)

The two example mods rename the Garfish to "Dizcat Sub" and max its stats. Build them against your own game dump
(romfs folders of the update and of the base game):

```powershell
python tools/sdmod.py install examples/dizcat-sub-name examples/turbo-garfish `
  --romfs <update romfs> --romfs <base romfs> --sd H:\
```

(`H:\` is your SD card; use a folder to stage the files first.) Start the game: the first submarine is called
"Dizcat Sub" and handles much better. To remove the mods, delete `sd:/luma/titles/00040000000D7E00/romfs`.

## Tools

```text
python tools/sdmod.py dump <file.bxml>                        print a .bxml as readable XML
python tools/sdmod.py validate <mod> [--romfs DIR ...]        check a mod (patches are dry-run against your game files)
python tools/sdmod.py pack <mod folder> -o mod.sdmod          zip a mod for sharing
python tools/sdmod.py build <mod> ... --romfs DIR -o OUT      apply mods to your game files
python tools/sdmod.py install <mod> ... --romfs DIR --sd H:\  build straight onto the SD card
```

Requires Python 3.9+, no extra packages. Format details: [`docs/MOD_FORMAT.md`](docs/MOD_FORMAT.md),
game data: [`docs/GAME_DATA.md`](docs/GAME_DATA.md), store design: [`docs/STORE.md`](docs/STORE.md).

## Tests

```powershell
python tests/test_lmxb.py <romfs> ...     # every .bxml of the game: parse + serialize gives the identical bytes
python tests/test_mods.py                 # example mods change exactly the intended values
```

The `.bxml` writer reproduces 707 of the game's 709 files byte for byte (the other two only use a more compact but
equivalent layout), which is how the file format was verified.

## Roadmap

1. **Format + PC tool** (done): `.sdmod` packages, patch engine, bxml codec.
2. **3DS manager** (`app/`): list installed mods, enable / disable with conflict warnings, apply patches on the console
   from the game's own romfs, same touch UI as the [save editor](https://github.com/dizcat-O/Steel-Diver-Sub-Wars-Save-Editor-3DS).
3. **Community store**: a GitHub-hosted index (`store/index.json`) the app downloads, browse / search / install in one tap.
4. **Paint and texture tooling**: PNG to the game's texture blobs, ready-made paint mod templates.
5. **Audio, new models, scripts**: the harder content types listed above.

## License

GPL-3.0-or-later, see `LICENSE`.
