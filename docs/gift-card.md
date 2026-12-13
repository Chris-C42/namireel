# A Brick you give to someone

How whoever gives a Brick prepares its SD card on a Windows PC: `tools/gift_card.py` makes one folder, and that folder's contents are copied to the card in Explorer. No SSH, no Linux, nothing to set up on the Brick. The tool never touches the card itself.

## What it needs

- Python 3 on the PC, and this project folder.
- The release: `dist/release/namireel-<version>-brick.tar.gz` with its `.sha256` beside it, as `tools/release.py cut` makes them (the tool takes the newest version there). An archive downloaded from the GitHub release works too: `--archive FILE --sha256 HEX`, with the SHA-256 the release page gives.
- The demo tapes, one tape folder each in `packaging/demo-tapes/` (`<tape name>/project.json` and its `takes/`), as the app saves a tape.

## Making the folder

From the project folder, in PowerShell:

```
python -I tools/gift_card.py --out "$env:USERPROFILE\Desktop\brick-card-1" --name "Robin" --note "Happy Christmas!" --note "" --note "Love from all of us."
```

(In the old command prompt, `%USERPROFILE%` in place of `$env:USERPROFILE`.) Make one folder per Brick; each needs a new or empty folder. The tool prints what the welcome will say, line by line as the card breaks the note, then every file it made and the total size.

| Option | What |
|---|---|
| `--out FOLDER` | The folder to make, on the PC. It must be new or empty, not on a removable drive (an SD card), not a drive's root, and not inside the repository (the name is private; the project's `dist/` is allowed, being ignored by git). |
| `--name NAME` | Who the welcome greets: the first line of `welcome.txt`. Without it there is no `welcome.txt`, and the welcome says "Ahoy there." |
| `--note LINE` | A line of the note under the name. Give it once per line; `--note ""` is a blank line between paragraphs (`--note " "` does the same, for Windows PowerShell 5, which drops empty arguments). |
| `--note-file FILE` | The note from a text file instead (UTF-8, as Notepad saves it; any line ends). |
| `--archive FILE`, `--sha256 HEX` | Another release archive, checked against `FILE.sha256` or the SHA-256 given. |
| `--dist FOLDER` | A staged app folder (`dist/brick/NamiReel`, from `wsl-build.sh device`) instead of an archive. |
| `--tapes FOLDER`, `--no-tapes` | The demo tapes from another folder, or none. |
| `--check` | Check everything and say what would be made; write nothing. Handy while wording the note. |

## What it makes

```
brick-card-1\
  HOW TO COPY.txt          for whoever copies it (it need not go on the card)
  Apps\NamiReel\           the app, exactly as the release archive holds it
  NamiReel\                the player's own folder (/mnt/SDCARD/NamiReel/ on the Brick)
    tapes\<name>\          each demo tape: project.json and its takes
    welcome.txt            with --name: the name, then the note
```

Nothing else: no `state.json` (so the welcome shows and the first-day tips start fresh), no `lane.txt` (so the Brick is on the stable lane), no `args.txt`, no logs. A `lane.txt`, `args.txt`, or update state found in the source is left out, and the tool says so.

## What it checks, before writing anything

**The app.** The archive's SHA-256 against its `.sha256` (or `--sha256`); every entry under `NamiReel/`, without `..`, files and folders only (the updater's own rules); every file of the version's folder against its `MANIFEST`, nothing missing and nothing extra, the program and `run.sh` listed (as the updater checks an update); `launch.sh` and `run.sh` without Windows line ends; the version in `update/current`, in the archive's name, and in `build.txt` the same. After writing, it reads every file back and checks the version's folder against its `MANIFEST` again, on the disk.

**The welcome**, as the app reads `welcome.txt` (`src/ui/help/welcome.cpp`), so that a mistake shows on the PC and not on the Brick:

- The name: one line, at most 40 characters, and narrow enough that "Ahoy, Name." fits the card's column at its smallest size. A long name is drawn smaller; the tool says how small.
- The note: at most six lines on the card, counting a blank line between paragraphs as one. The tool breaks the lines as the card does, with the app's own font, and shows them. Longer, it says where the card would stop and roughly how many words to cut.
- Characters: only those the app's font (Barlow) has: letters with accents are fine (é, ë, å, ł, ß, ñ...), emoji and Chinese or Japanese characters are not. Control characters and invisible ones (zero-width spaces, direction marks) are refused. Accents typed as separate marks are written as one character each. Tabs become spaces, and runs of spaces one, as on the card.
- A note file must be UTF-8 (a byte-order mark is fine); UTF-16 ("Unicode" in old Notepad) is refused. A note without a name is refused: the first line of `welcome.txt` is always the name.

**The demo tapes.** Each folder's name must be one the app gives a tape (lower case letters, digits, single spaces, and hyphens; at most 24 characters). Each must hold a `project.json` the app reads (not a newer format than the version being packed), naming only modules the version's program has, and every take it plays must be in `takes/`. A sample the tape plays that the app does not ship is a warning: a Brick has it only if it is in `NamiReel/samples/`. Anything else in a tape's folder (`Thumbs.db`, half-written files) is left out, as the app's own copy of a tape leaves it out.

**The folder.** Every name legal on FAT32 and in Windows, no two names in one folder that differ only in case, no file of 4 GB or more, no path longer than Explorer copies.

## Copying it to the card

`HOW TO COPY.txt` in the made folder says the same, for whoever does it:

1. Copy the two folders `Apps` and `NamiReel` to the root of the Brick's SD card in Explorer. The card already has an `Apps` folder (the stock firmware's): say yes to merging. NamiReel goes in beside the other apps, and nothing of theirs is replaced.
2. Eject the card, put it in the Brick, switch it on. The stock menu lists a new app only after a restart: switch the Brick off and on once more. NamiReel is then in the Apps menu.
3. Leave NamiReel unstarted, so that the welcome is kept for the new owner.

## The first start, and after

- The welcome greets them by name with the note under it; **A** begins. As at every first start, a new, empty tape opens (two seaside words for a name); the demo tapes are on the shelf beside it (Menu, "tapes"). The welcome's QR code leads to the quick start, which begins from that empty tape.
- The first-day tips come during the first five starts.
- **Updates**: Wi-Fi is set up in the Brick's own settings, in the stock menu. From then on NamiReel looks for a newer version at each start and offers it on a card (**A** installs it). While nothing is released to the stable lane, the server answers "no such file" and nothing shows: the start is as ever, and only the updates card in the system sheet says "no answer". A Brick whose clock is wrong before Wi-Fi sets it gets no answer the same way.

## Changing the welcome afterwards

`NamiReel\welcome.txt` on the card is plain text: the name on the first line, the note under it. Edit it in Notepad and save it as UTF-8, or run the tool again with `--check` to see how a new wording fits, then make a new folder and copy its `welcome.txt` over the old one. Deleting it leaves "Ahoy there."

The welcome shows once. If NamiReel has been started on the card already (to try it), delete `NamiReel\state.json` before giving the Brick: the welcome then shows at the next start, and the tips start again (it also forgets the settings changed in the system sheet). The tape that start made is in `NamiReel\tapes\` and can be deleted too, as can `NamiReel\logs\`.
