# Community store

No server to run: the store is this GitHub repository.

```text
store/src/<id>/        the source of a mod (mod.json, patches/, romfs/ ...), reviewed through pull requests
store/mods/<id>.sdmod  the packed mod, built by tools/build_store.py
store/index.json       the index the 3DS app downloads
store/previews/<id>.t3x  128x64 picture of each mod (url in the `preview` field of the index)
```

The app reads `https://raw.githubusercontent.com/dizcat-O/Dizcat-s-Steel-Diver-Sub-Wars-Mod-Manager/main/store/index.json`
and downloads each package from the `url` of its entry.

## index.json

```json
{
  "schema": 1,
  "updated": "2026-11-27",
  "mods": [
    {
      "id": "turbo-garfish",
      "name": "Turbo Garfish",
      "version": "1.0.0",
      "author": "Dizcat",
      "description": "Maxes the stats of the Garfish.",
      "tags": ["stats"],
      "size": 603,
      "sha256": "511d40f8e2a3879d0de750df50738ad37a60625a7079607816fedebf56655d21",
      "url": "https://raw.githubusercontent.com/<owner>/<repo>/main/store/mods/turbo-garfish.sdmod"
    }
  ]
}
```

`tools/build_store.py` writes it; nobody edits it by hand. The app skips entries that are malformed (missing field,
non-HTTPS URL, SHA-256 that is not 64 hex digits).

## What the app checks

1. The index is downloaded over HTTPS with certificate verification (Mozilla CA bundle shipped in the app).
2. A package must have exactly the published `size` and `sha256`, otherwise it is discarded.
3. The package must pass the same validation as any local mod, **including a dry run of its patches against the player's
   own game files** (a mod made for another game version is refused instead of breaking the game).
4. Its `id` must match the store entry.

Mods only contain data (patches, textures, sounds) and can only write below the game's romfs overlay folder: the manager
refuses packages with absolute paths or `..`. Scripts (`.amx`) will be flagged in the store when they are supported.

## Submitting a mod

1. Fork the repository and add `store/src/<id>/` with `mod.json` and your patches or files (see `docs/MOD_FORMAT.md`).
2. Run `python tools/build_store.py --check --romfs <your update romfs> --romfs <your base romfs>`.
3. Open a pull request. After review the maintainer runs `python tools/build_store.py` and commits `store/mods` and
   `store/index.json`.
