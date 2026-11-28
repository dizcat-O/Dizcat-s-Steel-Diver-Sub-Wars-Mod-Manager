# Adding title screen songs to a store yourself

The game plays one stream for the title screen: `audiores/stream/Title_lr.n.327.dspadpcm.bcstm` (BCSTM, DSP-ADPCM, stereo, 32728 Hz).
A song mod replaces that file. In the store the songs are **choices of one option** ("Track") of a mod; every song is a separate download that the app
fetches only when the user picks it (`Y` on the mod in the Mods tab).

## The quick way

Convert (step 1), then one command does steps 2 to 5 and the upload:

```powershell
python tools/add_song.py "C:\songs\a.bcstm" "C:\songs\cover.png" "Song name (Game)" --mod my-music
```

The first time it creates the mod `my-music` (with the "Game's own music" default); the next songs are added to it and the mod's version is raised so that the
3DS offers an update. `--mod-name "My Music"` names a new mod, `--no-push` stops before git commit / push. Details below.

## 1. Convert the audio to the game's format (BCSTM)

Needs ffmpeg, devkitPro's `tex3ds` (for the pictures) and the extracted game files (only for the BCSTM header template).

```powershell
python tools/make_music_mod.py "C:\songs\a.mp3" "C:\songs\b.mp3" --name "My Title Music" --update-romfs <update romfs> --base-romfs <base romfs> --out local_mods/my-title-music
```

It creates, for every song, `local_mods/my-title-music/options/track/<song id>/romfs/audiores/stream/Title_lr.n.327.dspadpcm.bcstm`
(**this is the "C file" to upload**, the BCSTM) and `.../<song id>/thumb.t3x` (the picture, see 2). Options: `--seconds N` keeps the first N seconds,
`--loop-start S` sets where the loop restarts. Loudness is normalised.

## 2. The picture of a song

* In the chooser each song shows a small square picture. `make_music_mod.py` takes the **album cover embedded in the audio file**; without one it draws
  a title card.
* For a store source (step 4) put a **PNG, square, 32x32 or 64x64**, at `store/src/<mod id>/options/track/<song id>/thumb.png`. `build_store.py`
  converts it to `thumb.t3x` inside the package.
* The mod itself needs `store/src/<mod id>/preview.png` (128x64): it is the picture of the mod in the store list.

## 3. Put the BCSTM file on GitHub

Commit the `.bcstm` anywhere in your repository (for example `store/assets/<mod id>/<name>-<first 12 chars of its sha256>.bcstm`; the hash in the name
means GitHub's cache can never serve an older copy). Its direct link is

    https://raw.githubusercontent.com/<user>/<repo>/main/<path to the file>

Open the link in a browser: it must download the raw file, not show a page. Compute its hash and size:

```powershell
Get-FileHash .\my-song.bcstm -Algorithm SHA256
```

(the size is the file's size in bytes).

## 4. Declare the song in the mod

`store/src/<mod id>/mod.json` (see `store/src/title-music/mod.json`): one entry in `options[0].choices` per song.

```json
{ "id": "my-song", "name": "My song (My game)",
  "remote": { "path": "audiores/stream/Title_lr.n.327.dspadpcm.bcstm",
              "url": "https://raw.githubusercontent.com/<user>/<repo>/main/store/assets/my-mod/my-song-0123456789ab.bcstm",
              "sha256": "<64 hex characters>", "size": 1234567 } }
```

`name` is at most 39 characters. Keep a first choice `{ "id": "original", "name": "Game's own music", "empty": true }` (with its own `thumb.png`)
so that installing the mod changes nothing until a song is picked. Every choice needs a `thumb.png` folder entry:
`store/src/<mod id>/options/track/<choice id>/thumb.png`.

## 5. Build and publish the store

```powershell
python tools/build_store.py --romfs <update romfs> --romfs <base romfs>
```

It validates every mod (and dry-runs patches on the game files), packs `store/mods/<id>.sdmod`, converts the previews to `store/previews/<id>.t3x` and
rewrites `store/index.json`. Commit and push `store/` (and the `.bcstm`). The app shows the new mod/songs after "Refresh the store".

Notes
* Do not run `tools/gen_title_music.py` again after editing `title-music/mod.json` by hand: it regenerates that folder from scratch.
* Only publish songs you have the right to distribute. For your own console only, use a local store (`docs/STORE.md`, "Local stores") or copy
  the mod folder to `sd:/3ds/SDSWModManager/mods/`.
