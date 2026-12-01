# Dizcat's Steel Diver: Sub Wars Mod Manager

A mod manager and community store for **Steel Diver: Sub Wars** (Nintendo 3DS): install, enable, disable and share mods
such as new submarine stats and names, paint patterns, texts and sounds, without touching the game's files.

> Status: **milestone 1**. The 3DS manager (installed mods, store, apply) and the PC packaging tool both work with the
> same mod format. Unofficial fan project, not affiliated with Nintendo or Vitei.

## Install on your 3DS

Download `SDSW-Mod-Manager.cia` from the [latest release](https://github.com/dizcat-O/Dizcat-s-Steel-Diver-Sub-Wars-Mod-Manager/releases/latest),
or install it straight from the console with a QR code. In **FBI** open **Remote Install**, choose **Scan QR Code**
and scan this code:

<p align="center"><img src="docs/qr-fbi.png" alt="QR code: https://is.gd/sdsw_modmanager" width="300"></p>

The code holds the short link `https://is.gd/sdsw_modmanager`, which redirects to
`https://github.com/dizcat-O/Dizcat-s-Steel-Diver-Sub-Wars-Mod-Manager/releases/latest/download/SDSW-Mod-Manager.cia`
(always the newest release). The code is only 25x25 squares, so the low-resolution 3DS camera reads it easily.
Once installed, the app updates itself (Tools > Check for app updates). You need Luma3DS with game patching on.

Tips: show the code on a large bright screen, fill the camera view with it and hold the 3DS steady.

## How it works

Mods are applied with **Luma3DS LayeredFS**: files placed in `sd:/luma/titles/00040000000D7E00/romfs/` replace the
game's files of the same path at launch, and removing them restores the original game. Nothing is written to the game
install, so mods are safe to add and remove. You need Luma3DS with **Enable game patching** turned on.

Most of the game's data is not code but small binary XML files (`.bxml`): submarine stats, texts, level and crew
definitions, paint patterns. A mod therefore ships **patches** ("set `maxTurn` of the Garfish to 10") instead of copies
of those files. The manager applies the patches to *your own* game data (it reads the game's romfs on the console), so:

* a mod never redistributes Nintendo / Vitei files,
* several mods can change different values of the same file,
* mods stay tiny and easy to review.

Mods that bring new content (a texture, a sound) simply carry the replacement files.

## The 3DS app

Install `SDSW-Mod-Manager.cia` (built from `app/`) with FBI. Three tabs, switch with **L / R** or by touch:

| Tab | What it does |
|---|---|
| **Mods** | your installed mods (`sdmc:/3ds/SDSWModManager/mods/*.sdmod`): **A** switches one on or off, **X** removes it |
| **Store** | the community list (downloaded over HTTPS, certificates verified): **A** installs or updates a mod, the download is checked against the published SHA-256 before it is used |
| **Tools** | apply now, turn every mod off, refresh the store, reset the overlay folder |

**START** (or **Y**) applies the enabled mods: the manager removes what it wrote last time, builds every enabled mod in order
and records the result in `sdmc:/3ds/SDSWModManager/state.json`. Then start the game. If a mod cannot be applied (for
example a patch that matches nothing in your game version) nothing is left half applied and the reason is shown.

## What mods can change

| Area | How | Status |
|---|---|---|
| Submarine stats (speed, turn, torpedoes, dive, crew slots) | `.bxml` patch | works |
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

## Making and sharing mods

```text
python tools/sdmod.py dump <file.bxml>                        print a .bxml as readable XML
python tools/sdmod.py validate <mod> [--romfs DIR ...]        check a mod (patches are dry-run against your game files)
python tools/sdmod.py pack <mod folder> -o mod.sdmod          zip a mod for sharing
python tools/sdmod.py build <mod> ... --romfs DIR -o OUT      apply mods to your game files
python tools/sdmod.py install <mod> ... --romfs DIR --sd H:\  put mods on the SD card (same layout as the 3DS app)
```

Requires Python 3.9+, no extra packages. Start from `examples/`. Format: [`docs/MOD_FORMAT.md`](docs/MOD_FORMAT.md),
game data: [`docs/GAME_DATA.md`](docs/GAME_DATA.md), store: [`docs/STORE.md`](docs/STORE.md).

To publish a mod, add its folder to `store/src/<id>/` in a pull request. `python tools/build_store.py` packs every mod into
`store/mods/<id>.sdmod` and rewrites `store/index.json` (size + SHA-256); `--check` only validates and is what CI runs.

## Building the app

1. [devkitPro](https://github.com/devkitPro/installer/releases) with the Nintendo 3DS components, then in its MSYS2 shell:
   `pacman -S 3ds-curl 3ds-mbedtls 3ds-zlib`.
2. `python app/gen_assets.py` (icon, banner, jingle; needs Pillow), `python tools/gen_sprites.py --placeholder` (sprite sheets)
   and the official `makerom` / `bannertool` in `tools/bin/` (see `scripts/fetch_tools.ps1`).
3. `powershell -ExecutionPolicy Bypass -File app/build.ps1` builds `app/SDSW-Mod-Manager.cia` (`... all` for the `.3dsx`).

**Art.** The released look uses pictures from the game (logo, submarine icons, crew faces, backgrounds) recolored purple, and the
game's own Home icon and banner restyled. Those belong to their owners, so they are not in this repository: a clone builds with
generated placeholder art. If you own the game, extract its textures and run `python tools/gen_sprites.py --ui <UI textures>` and
`python tools/gen_banner.py --exefs <folder with the game's banner.bin and icon.bin>`.

**Game files.** The app reads the patches' source files from the installed game. If the console refuses that (the screen then shows
the error codes), copy them once from a PC: `python tools/sdmod.py gamedata --romfs <update romfs> --romfs <base romfs> --sd H:\`
puts `text`, `bxml`, `worlds`, `amx` (the game scripts) and `textures/decal_*` (the game's emblems), about 9 MB, in `3ds/SDSWModManager/game`, which the app uses automatically (indicator `READY*`).

`app/romfs/cacert.pem` is the Mozilla CA bundle from curl.se (SHA-256 `427c0642...8497285`).

## Tests

```powershell
python tests/test_lmxb.py <romfs> ...      # every .bxml of the game: parse + serialize gives the identical bytes
python tests/test_mods.py                  # example mods change exactly the intended values
tests\host\build_host.bat test_lmxb_c      # the C bxml writer, same check (MSVC)
tests\host\build_host.bat test_manager     # C core end to end: scan, apply, state, disable, clean, validation
tests\host\build_host.bat test_store       # SHA-256 vectors, store index parser, package verification
```

The C core (`app/source/core`) is the same code on the console and in the host tests. Its output is byte-identical to the
Python tool's: 707 of the game's 709 `.bxml` files are rewritten byte for byte (the other two use a more compact but
equivalent layout), which is how the file format was verified.

## Roadmap

1. **Format + PC tool** (done)
2. **3DS manager and store** (done, first version): needs real-world testing and more mods in the store
3. **Paint and texture tooling**: PNG to the game's texture blobs, ready-made paint mod templates
4. **Audio, new models, scripts**: the harder content types listed above

## License

GPL-3.0-or-later, see `LICENSE`.
