# Scripted runs

A script drives NamiReel with timed button, stick, and slider changes. The app runs headless: no visible window, no sound device, and virtual time at exactly 60 frames per second. It writes screenshots and a WAV of what was heard. The same script gives the same files on every run with the same GL driver, so scripts serve as demos and as regression tests.

```
namireel --script FILE [--shots DIR] [--wav FILE] [--data DIR] [--force-fbo]
```

| Option | Meaning |
|---|---|
| `--script FILE` | The script to run. |
| `--shots DIR` | Where `shot` writes its PNG files (1024×768). Without it, shots are skipped. |
| `--wav FILE` | The sound of the run: 48 kHz, 16-bit stereo, exactly 800 frames per screen frame. |
| `--data DIR` | The app's data folder. Give an empty folder so the run does not depend on your own tapes. |
| `--force-fbo` | Draw through the off-screen buffer (the path used when the display has no stencil buffer). The pictures should not change. |

Scripts are grouped by the program they drive:

| Folder | Program | What it is |
|---|---|---|
| `scripts/*.nrs` | `namireel` | The app itself |
| `scripts/testcard/*.nrs` | `namireel_testcard` | The platform test card |
| `scripts/gallery/*.nrs` | `nr_gallery` | The scene gallery |
| `scripts/guide/*.nrs` | `namireel` | The guide's recipes: each performs a recipe and photographs every step (see `guide/README.md`) |

```powershell
wsl -d trimui-dev --exec sh /mnt/DRIVE/PATH/namireel/wsl-build.sh shots                    # everything
wsl -d trimui-dev --exec sh /mnt/DRIVE/PATH/namireel/wsl-build.sh shots-only nr_gallery    # one program
```

That runs under Xvfb with Mesa's software renderer and copies the PNG and WAV files to `dist/shots/`. Start each shot name with the script's name, since all scripts share that folder. `wsl-build.sh shots-check` runs the test card's scripts three times. It fails if a rerun gives different files, or if a run with `--force-fbo` gives pictures that differ by more than rounding (2 levels out of 255) or a different WAV.

## Format

One command per line. `#` starts a comment. Blank lines are ignored. Command and button names ignore case.

| Command | What it does |
|---|---|
| `wait N` | Let N frames pass. |
| `down BTN` | Press a button and keep it held. |
| `up BTN` | Release it. |
| `tap BTN [N]` | Press, hold for N frames (default 3), release, then let one more frame pass. The same as `down BTN`, `wait N`, `up BTN`, `wait 1`. |
| `stick L\|R X Y` | Move the left or right stick to X, Y, each from -1 to 1. Up and right are positive. It stays there until the next `stick` for that stick. |
| `slider play\|edit` | Move the slider. It starts at `edit`. |
| `shot NAME` | Save the current frame as `NAME.png`, then let one frame pass. Names use letters, digits, `_`, `-`, and `.`; each name once per script. |
| `row LABEL` | With the system sheet open (and neither browser), select the row with that label, as the D-pad would: `row export mix`, `row tempo`. The rest of the line is the label. Takes no time. A label the sheet does not have stops the run with an error, so scripts never count rows that other changes may move. (`namireel` only.) |

| `welcome TEXT` | Show the welcome card as if the data folder's `welcome.txt` held TEXT: `\|` starts a new line, the first is the name (`welcome Sandy \| A note.`). Use made-up names only. (`namireel` only.) |
| `chords D D ...` | Put chords on the chord lane from the tape's start, a bar each, by their degrees of the key: `chords 1 5 6 4`. One undo step; takes no time. For runs whose subject is something that reads the lane. (`namireel` only.) |

Buttons: `Up` `Down` `Left` `Right` `A` `B` `X` `Y` `L1` `R1` `L2` `R2` `L3` `R3` `Start` `Select` `Menu` `F1` `F2`.

### Help in scripted runs (wave 9)

A scripted run has neither the welcome nor the first-day tips, so the pictures of other scripts stay as they were. A script with the line `#! welcome` gets the welcome at the start, as a first start on a Brick does (a scripted run's data folder starts empty, so there is no `state.json`); one with `#! tips` gets the tips (five seconds without a press brings one). `w9-help.nrs` uses both.

### Updates in scripted runs

A scripted run has a made-up updater (`src/update/scripted.h`), so the system sheet has its **updates** row, just above **quit**, as on the Brick Pro. It downloads nothing and changes nothing: "check now" finds the running version plus 0.0.1 after half a second, an install takes three seconds of downloading and half a second for each later step, and the app never restarts. Going back offers the running version's minor number minus one. A script that has the line `#! updates: offer at start` (a comment to the parser; not on the first line) also gets the check at start and the start-up offer card (`w8-start-offer.nrs`).

## Timing

- Time only moves on `wait`, `tap`, and `shot`. Every other command takes effect on the current frame, so commands written together happen together.
- A `shot` shows the frame with every command written before it. Commands after it land on the next frame, so they never change the picture.
- The run ends after the last command. A script that ends with `wait 60` runs those 60 frames; a script that ends with `down`, `up`, `stick`, or `slider` runs one last frame for them.
- Each frame goes through the app in this order: input, update by 1/60 s, draw, 800 frames of sound, then any shots.
- Printing, bouncing, and saving run on a worker thread in the live app. In a scripted run they finish inside the frame that asked for them, so a print is on the tape by the next frame whatever the machine's speed. (The app tells the two apart by which thread asks it for sound.)
- An export has a thread of its own in the live app. In a scripted run it renders half a second of sound in each frame, so its progress can be seen and photographed, and it takes the same number of frames on every run.
- A hold (lift, print, bounce, delete) takes 30 frames: `down B`, `wait 34`, `up B`.
- The compass shows once Menu has been held for 18 frames (0.3 s): wait at least that long after `down Menu` before a `shot` of it. A Menu let go after that without a direction does not open the sheet; `tap Menu` (3 frames) does.

## What a run prints

Besides the pictures and the WAV, a run ends with the lines the live app logs once a minute, which is how drawing cost is measured off the device:

```
namireel: rooms: whole run: tape 806 frames, draw 0.23/0.56 ms, update 0.09/62.57 ms (avg/worst), page 0 most; by page 0:806 0.23
namireel: audio: whole run: worst callback 0.16 ms (with: nothing but rendering), render load 0.4% on average
namireel: whole run: 934 frames drawn; draw to swap 2.1/8.3 ms avg/worst (draw 0.4/0.8, flush 1.7/7.7, swap 0.0/0.0)
namireel: canvas: whole run: per frame 238 draw calls from 60 fills, 88 strokes, 190 subpaths, 54 texts, 33 measures
```

`--time-canvas` adds the time spent in fills, strokes, and text to the canvas line. `--plain-draws`, `--no-stencil-strokes`, and `--no-antialias` change how shapes reach the GPU (see `--help`); arguments after the program name in `wsl-build.sh shots-only PROGRAM ...` are passed on, so `shots-only namireel --plain-draws` gives the draw-call count as it was before wave 2.

## Example

```
wait 30
shot demo-1          # the screen after half a second
down A
stick L 1 0          # left stick hard right
wait 60
up A
stick L 0 0
tap Start
shot demo-2
```
