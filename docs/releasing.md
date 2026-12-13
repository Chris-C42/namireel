# Releasing NamiReel

How a build reaches the Brick Pros over Wi-Fi: cut it for the **test** lane (the maintainer's own Brick), try it there, then promote the same build to the **stable** lane (the Bricks given away). The tools here make the files and say where they go; they upload nothing. Publishing is done by hand, with the owner's OK.

## What lives where

| What | Where | Who fetches it |
|---|---|---|
| `namireel-<version>-brick.tar.gz` | an asset of the GitHub release tagged `v<version>` in the public repository | a Brick installing that version (GitHub redirects the download to its own file host) |
| `test.json`, `stable.json` (the lane files) | the repository's GitHub Pages site, in the folder `NR_UPDATE_URL` names | every Brick, at each start, its own lane's file only |

`NR_UPDATE_URL` is set once, in `CMakeLists.txt` (`set(NR_UPDATE_URL "..." CACHE STRING ...)`), for example `https://<owner>.github.io/<repo>/update`. It is compiled into the program; `wsl-build.sh device` gives it to the build and writes it into the package's `v<version>/build.txt`. While it is empty the app never looks for updates and nothing about them shows. For a one-off test, `--update-url URL` in the device's `args.txt` overrides it; only `https://` addresses are accepted.

## One-time setup

1. The public repository exists, with GitHub Pages on.
2. Set `NR_UPDATE_URL` in `CMakeLists.txt` to the Pages folder that will hold the lane files, and commit it.
3. The maintainer's Brick goes on the test lane: a file `lane.txt` holding the word `test` in `/mnt/SDCARD/Apps/NamiReel/` (or `--update-lane test` in `args.txt`). Updates never touch either file. The Bricks given away have neither, so they are on stable.

## Cutting a test build

1. **Raise the version** in the `project(namireel VERSION ...)` line of `CMakeLists.txt`. Every build that goes out needs a new, higher number, test builds included: a Brick is only ever offered a version higher than its own, so a number used twice is never offered again. Up to four parts (`0.8.1`, `0.8.1.2`).
2. Build and stage: `wsl-build.sh device` (and the usual tests). This fills `dist/brick/NamiReel/`.
3. Write the notes, three short lines of what is new, each at most 64 bytes, in a text file (lines starting with `#` are left out). They appear on the card at start:

   ```
   a new FM engine: Lantern
   the chip voice: Pebble
   fixes to the tape browser
   ```

4. Cut it (from the project folder; `-I` keeps Python from reading anything beside the script):

   ```
   python -I tools/release.py cut --notes notes.txt
   ```

   It checks every file of the staged version against its MANIFEST, makes `dist/release/namireel-<version>-brick.tar.gz` (the whole `NamiReel/` folder, made the same way every time: sorted, fixed times, owner root, mode 644 and 755 for the three programs), its `.sha256`, and `test.json`, and prints exactly what to upload where. The download address is `https://github.com/<owner>/<repo>/releases/download/v<version>/namireel-<version>-brick.tar.gz`, worked out from a `github.io` update address; give `--release-base https://github.com/<owner>/<repo>/releases/download` otherwise. `--min-from VERSION` marks a release that older versions must not install directly (they are then not offered it).
5. Upload, in this order:
   1. Create the release `v<version>` and attach the archive. Check that the download address answers (`curl -sIL <address>` ends in `200`).
   2. Upload `test.json` to the Pages folder. Pages takes a minute or so to publish.
6. On the maintainer's Brick, with Wi-Fi on, start NamiReel: the card offers it. **A** installs (download, checks, self-test, then a restart into it). The logs say what happened: `/mnt/SDCARD/NamiReel/logs/namireel.log` (lines starting `namireel: update:`) and `launcher.log`.

## Promoting to stable

When the test build is good ("release"):

```
python -I tools/release.py promote
```

It reads `dist/release/test.json`, checks the archive beside it against it, and writes `stable.json`: the same version, download address, size, and SHA-256, with `"lane": "stable"`. Upload `stable.json` to the Pages folder; nothing else. The archive is the one already in the release.

`python -I tools/release.py check FILE --lane stable` reads any lane file with the app's own rules and says what a Brick would make of it.

## What a Brick sends

At each start, one HTTPS request for its lane's file, and, when an update is installed, one for the archive (which GitHub redirects to its file host). Each carries only what curl always sends and the user agent `NamiReel/<version>`: no name, no device number, no tapes, no settings. The server sees the Brick's IP address, as any download does. curl checks the server's certificate against the CA bundle in the package (`v<version>/cacert.pem`, Mozilla's, from curl.se), since the stock firmware has none; only TLS 1.2 or later, and only `https://`, redirects included.

No answer (Wi-Fi off, a wrong clock that makes the certificate check fail, the server down) is logged and nothing shows: the app starts as ever.

## The lane file

```json
{
  "format": 1,
  "app": "namireel",
  "platform": "brick",
  "lane": "stable",
  "version": "0.8.1",
  "notes": ["three short lines", "of what is new", "at most 64 bytes each"],
  "url": "https://github.com/<owner>/<repo>/releases/download/v0.8.1/namireel-0.8.1-brick.tar.gz",
  "size": 9876543,
  "sha256": "<64 hex digits>",
  "unpacked_size": 23456789,
  "min_from": "0.8.0"
}
```

`unpacked_size` and `min_from` are optional. A Brick ignores fields it does not know, so fields can be added later (a signature, say) without changing `format`; it refuses a file whose `format` is higher than it reads, so raise `format` only for a change older versions must not act on, and then first publish a release that older versions can still read and that reads the new format. A file whose `lane` is not the lane asked for is refused (a test file put up as the stable one).

## Things not to do

- **Never reuse a version number**, and never replace an uploaded archive: the lane file pins its size and SHA-256, and a Brick refuses anything else.
- **Never publish a lower version to undo a bad one.** A Brick never installs a lower version. Publish a fixed, higher one. A Brick on which the bad version does not start goes back by itself after two failed starts; otherwise the player can go back from the updates card.
- Upload the archive before the lane file that names it.

## A new Brick

Copy the staged `dist/brick/NamiReel/` folder (or the release archive's `NamiReel/` folder) to `/mnt/SDCARD/Apps/` on its card. The stock menu lists a new app only after a reboot. Everything else (updates, the versions kept, going back) needs nothing more on the card.

**A Brick you give to someone**: `tools/gift_card.py` makes the whole card's folder on a Windows PC from the release archive: the app checked against its MANIFEST, the demo tapes, and a `welcome.txt` that greets the new owner by name, checked against what the card can show. Copied to the card in Explorer, it gives a first start with the welcome, fresh first-day tips, and the stable lane. See [gift-card.md](gift-card.md).

## On the device

| Path | What |
|---|---|
| `Apps/NamiReel/launch.sh` | the launcher; never replaced by an update |
| `Apps/NamiReel/v<version>/` | one version, whole, with its `MANIFEST` |
| `Apps/NamiReel/update/current`, `previous` | the version that runs, and the one kept to go back to |
| `Apps/NamiReel/update/skip` | versions gone back from: never offered by themselves again |
| `Apps/NamiReel/args.txt`, `lane.txt` | the player's: never touched by an update |
| `NamiReel/update/` (the data folder) | the download and its unpacking, while an install runs; emptied after |
| `NamiReel/logs/launcher.log` | what the launcher did: switches, trials, going back |

The full list of the launcher's files and what each step does is at the top of `packaging/launch.sh`.
