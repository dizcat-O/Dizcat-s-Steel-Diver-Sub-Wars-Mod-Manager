# Community store (design)

No server to run: the store is a GitHub repository.

```text
store/index.json                 the index the manager downloads
mods/<id>/mod.json + files       the source of each mod (reviewed through pull requests)
releases                         the built .sdmod files (one release asset per mod version)
```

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
      "size": 812,
      "sha256": "...",
      "url": "https://github.com/<owner>/<repo>/releases/download/turbo-garfish-1.0.0/turbo-garfish.sdmod",
      "preview": "https://raw.githubusercontent.com/<owner>/<repo>/main/mods/turbo-garfish/preview.png"
    }
  ]
}
```

The manager checks `sha256` after downloading and validates the package before installing. A CI job in the store
repository rebuilds `index.json` from the submitted mods and runs `sdmod validate` on every pull request, so a mod that
does not match the game's data never reaches the index.

## Submitting a mod

1. Fork the store repository, add `mods/<id>/` with `mod.json` and your patches or files.
2. Open a pull request: CI validates the mod.
3. After review the mod is published and appears in the manager's list.

## Trust and safety

Mods only contain data (patches, textures, sounds, scripts later) and can only write below the game's romfs overlay
folder; the manager refuses packages with absolute or `..` paths. Scripts (`.amx`) will be flagged in the store.
