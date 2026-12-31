# The NamiReel guide

A static web site that teaches NamiReel with drawings of the Brick Pro, the real screen in every picture, and a gull. It reads on a phone held beside the Brick, on a computer (where one Brick stays in view while the steps scroll), and as a printed card. Every link is relative and nothing is fetched from anywhere else, so it works from `file://`, under any sub-path (GitHub Pages), and without JavaScript (which only adds the large-screen zoom, the Brick that follows the steps, and search).

## Building

```sh
# In Git Bash, from the workspace root. One command builds the app, runs the guide's scripts, and makes the site:
MSYS_NO_PATHCONV=1 wsl.exe -d trimui-dev --exec sh /mnt/c/.../projects/namireel/wsl-build.sh -w NAME guide
# Only some scripts (faster while writing one):            ... guide quickstart
# Only the site again, from the last run's pictures:       ... guide-site
# With the guide's own address (footer and card):           NR_GUIDE_URL=https://example.org/namireel/ ... guide
```

| Output | What it is |
|---|---|
| `dist/guide/site/` | The site. Open `index.html`. Copy the whole folder to publish it. |
| `dist/guide/shots/` | Every screenshot at full size, and each script's WAV |
| `dist/guide/tapes/SCRIPT/` | Each script's tape folder and exports: the quick start's finished song is `tapes/quickstart/exports/jetty shoal.wav`, its tape `tapes/quickstart/jetty shoal/` |

Then, on Windows, `sh guide/render.sh` uses Microsoft Edge (headless) for the things a browser has to make:

| Command | Output |
|---|---|
| `sh guide/render.sh card` | `dist/guide/namireel-card.pdf` (print both sides on Letter, flip on the long edge, fold across the middle), and `dist/guide/previews/card-a.png`, `card-b.png` |
| `sh guide/render.sh page quickstart.html 390 3000` | A page as a picture, at phone width (390) or any other, for checking: `dist/guide/previews/` |
| `sh guide/render.sh review` | The Brick layout review sheet, `dist/guide/review/brick-layout.png` |

Headless Edge will not make a window narrower than about 500 px, so `page` puts the page in a frame of the width asked for.

## Where things live

| File | What it holds |
|---|---|
| `brick.json` | The Brick Pro: the body, the screen, and every control's shape, place (mm, front view), and name; the shoulder row seen from above; the slider on the right edge; where each label's line runs. Approved against the owner's own Brick (2026-12-11). The in-app controls card is meant to read it too. |
| `brick.py` | Draws the Brick as SVG from `brick.json`: lit controls, holds, stick arrows, the slider, labels. |
| `maps.json` | The control maps: room, slider, layer (buttons held), and for each control a short label, a sentence, and whether it is one of the essentials. Written from `docs/controls.md`. Meant for the in-app controls card as well. |
| `content/quickstart.txt` | The quick start: twelve recipes, one song. |
| `content/recipes.txt` | The Recipes chapter: one job each, a page per recipe (`recipes/ID.html`), pictures from `scripts/guide/r-ID.nrs`. |
| `content/updates.txt` | The Updates page: how a new version arrives, the updates row, going back. Pictures from `scripts/guide/updates.nrs` (a scripted run's made-up updater). |
| `content/whatsnew.txt` | "What is new": a block per version, the newest first. Add one for each release. |
| `content/howto.txt` | The "How do I..." index. |
| `modules.json` | The Sounds chapter: every instrument, effect, tape machine, and modulator, with each page's four cells (name, values, what turning it does, what it moves in the picture). Written from the module code and `docs/controls.md`. See "A module page" below. |
| `qr.py`, `qr_check.py`, `third_party/` | The guide's QR code of its own address, made with Project Nayuki's QR Code generator library (MIT, vendored unmodified in `third_party/`, see its README). `qr_check.py` checks a code's finders, timing, format bits, and drawing; the build runs it on the address. |
| `gull.py` | The gull, in a few poses. |
| `build.py` | The generator. Python 3, standard library only; ImageMagick's `convert` makes the screenshots smaller when it is there. |
| `site/` | The stylesheets (`guide.css`, `card.css`) and the one script (`guide.js`), copied as they are. |
| `../scripts/guide/*.nrs` | The scripts that play each recipe in the app and photograph every step. `maps.nrs` photographs each room and layer. |

## A recipe

A recipe is a few numbered steps, each one picture. In `content/*.txt`:

```
== tempo | Slow the tape down | tape
Every new tape runs at 100 beats a minute. Lo-fi likes to stroll, so take it down to 80.

- shot quickstart-01-sheet
  press menu
  do Tap [Menu]. The system sheet opens, with **tempo** picked.
  why Menu tapped is the sheet. Menu held is the way round the rooms.

- shot quickstart-03-crate-dust
  press down:x6
  check track 1 patch crate dust
  do Press [Down] until **crate dust** is highlighted.
```

- `== id | title | task`: the id is the anchor (`quickstart.html#tempo`); the task is one of play, record, beats, sounds, tape, finish (the Recipes page sorts by it). The lines after it, up to the first step, are the introduction.
- `- shot NAME`: the screenshot after the step, from a guide script. The build stops if it is missing.
- `press`: what to light on the drawing, by `brick.json` id: `a`, `menu`, `l1`, `up`, `select:held` (a layer held while the rest is pressed), `b:hold` (a hold of half a second), `r1:x6` (six presses), `y=blue` (lit in a control colour), `ls:up` and `rs:left` (a stick pushed: the arrow takes the axis's colour), `slider:play`. Controls are lit in ink unless the step is about a colour, so that blue, green, white, and orange keep meaning the four cells.
- `gesture`: a small loop where a still is not enough: `flick`, `slider`, `menu-dir` (holds always animate their ring).
- `do`: one instruction. `why`: one sentence, said by the gull.
- `check`: what the tape the recipe's script left at its end must hold, so the step's words and the script's presses cannot drift apart (below). One per line, as many as needed: `check track 1 patch crate dust` (the track's sound came from that patch, or was renamed to it), `check track 1 slot 2 paper boat` (a quick slot), `check track 2 instrument Flotsam` (also `fx1`, `fx2`, `mod-a`, `mod-b`; modules by their names in `modules.json`), `check track 1 sample recorded` (Drift's sample, or a kit's pad 1: a name, or `recorded` for one the run itself recorded), `check machine Worn`.
- In `do`, `why`, and introductions: `[A]`, `[Menu]`, `[L1]`, `[Up]` ... become key chips (Menu, Select, Start, F1, and F2 always with their shapes, since the Brick prints no words on them); `**bold**`; `{blue:position}` a colour chip.

**Every step must be true of the app.** Add the step to the recipe's script too: press exactly what the step says, then `shot NAME`. Run `wsl-build.sh guide SCRIPT`, look at the pictures, and fix the words or the script until they agree. To pick a system sheet row, scripts use `row LABEL` (`row export mix`), never a count of Down presses: rows are added as the app grows.

**Name what to stop at; never count presses to it.** A patch, sample, module, page, or list entry is reached "until" it shows: "press [Down] until **crate dust** is highlighted", "hold [Select] and press [Up] until the list reaches **Drift**", "press [R1] until it stops at the last page". Lists grow (wave 9's storm bass moved crate dust one place down, and the printed card cannot be corrected), so the words give a count only where nothing can move (steps of a pattern, bars, a value's own numbers). The script still presses a fixed number of times, so give the step a `check` naming what it reached: when the list moves, the build stops with the step's words and what the tape holds instead, and the script's count is what to fix. The build also checks that each module page's script (`mod-ID.nrs`) left that module on track 1 or as the tape's machine. The tapes are read from each run's data folder (`--data`; by default `data` beside `--shots`, where `wsl-build.sh guide` keeps them).

A new recipe in `quickstart.txt` or `recipes.txt` needs nothing else (a recipe in `recipes.txt` gets its own page and a card on the Recipes page, under its task). A new recipe file needs a page for it in `build.py` (see `quickstart_page`, `recipe_page`).

In `recipes.txt`, a recipe may end with a box of things done away from the Brick (copying files on a computer): a line `after TITLE`, then `+ ` lines, a numbered list.

Recipe scripts are `scripts/guide/r-ID.nrs`, their shots `r-ID-NN-word`. Set-up the reader does not do (a beat already on the tape) may come before the first shot only when the recipe's introduction says what it assumes. Scripts must never count rows of the system sheet (`row LABEL`) or presses through a list the app may grow without saying so in a comment.

While writing a script, `wsl-build.sh guide r-ID` runs that script alone (and rebuilds the site); its pictures are in `dist/guide/shots/`.

## A module page

Each entry of `modules.json`'s `modules` is a page, `sounds/ID.html`, and a card in the Sounds chapter: `id`, `module` (the code's id, e.g. `nami.cove`, which finds the starter patches that use it in `assets/patches`), `name`, `group` (`instrument`, `effect`, `source`, `machine`), `kind` (`synth`, `drum`, `effect`, `source`, `machine`), `short` (the card's line), `blurb` (the module's own line, verbatim), `about` (two sentences: what it is, when to reach for it), `picture`, `gull`, and `pages`: `{"page", "row" (1 or 2), "cells": {"blue": {"name", "values", "does", "picture"}, ...}}` in the app's order (a synth's AMP page is `{"page": "amp", "row": 1, "shared": true}`; it has a page of its own, `amp`). A machine has `sound` and `character` instead of cells. `source` lists the files the facts came from.

The pictures come from `scripts/guide/mod-ID.nrs`, one shot per row: `mod-ID-PAGE-ROW` (e.g. `mod-cove-echo-2`; a machine: `mod-ID-tape` and `mod-ID-sheet`; a source also `mod-ID-depth`). The build stops if one is missing. Each script records a two-bar phrase on track 1, loops it, and photographs every page in EDIT with the tape running, so the scene moves and row 2 shows.

**A new effect** needs exactly two things:

1. An entry in `modules.json`, among the effects (copy Cove's, at `"id": "cove"`): its `id`, `module` (as registered), `name`, `group: "effect"`, `kind: "effect"`, `short`, `blurb`, `about`, `picture`, `gull`, and its `pages` (the page name as in the code's `PageInfo`, row 1 and row 2, each colour's `name`, `values`, `does`, `picture`).
2. A script, `scripts/guide/mod-ID.nrs`: copy `mod-barnacle.nrs`, change the comments and the shot names to the new id and page name, and set the number of `tap Up` presses with Select held that brings it into FX 1 from Cove (a new tape's FX 1 holds Cove; the list runs empty, Cove, Grotto, Sluice, Swell, Barnacle, and an effect registered after Barnacle is one Up further each). Run `wsl-build.sh guide mod-ID`, and look at both pictures: the caption at the top left must name the new effect. (The build stops if the run's tape does not hold it.)

Instruments, sources, and machines work the same way (copy a script of the same kind: `mod-arcade.nrs`, `mod-buoy.nrs`, `mod-disc.nrs`).

## A map

`maps.json` has one map per room, each with layers: `{"id", "tab", "title", "slider", "held": [...], "shot", "note", "entries": [...]}`, and each entry `{"control", "label", "text", "essential", "how"}`. `control` is a `brick.json` id, or a stick's axis: `ls-x` (blue), `ls-y` (green), `rs-x` (white), `rs-y` (orange). The `shot` comes from `scripts/guide/maps.nrs`. The generator draws one Brick per layer with every entry labelled, and lists them beside it.

## Publishing

The site is plain files. The guide's address is a build parameter (`NR_GUIDE_URL`, or `--url`; for the release, `https://chris-c42.github.io/namireel/`): it goes in every footer and on the card, as text and as a QR code (ECC M, version 3, 37 modules with the quiet zone; at least 3 px a module, so the footer's is 118 px and the card's 1.05 in). The build checks the code (`qr_check.py`); it was decoded with OpenCV and ZBar from the PDF and from Edge's rendering when it was set up. Without an address there is no code. Nothing in the site names a user or a repository.

## Gestures

`gesture flick|slider|menu-dir` on a step, and every hold, animate in CSS (`site/css/guide.css`, "gestures"): a hold's ring fills all the way; a flick's cap goes out and springs back (the cap carries `--dx`/`--dy`); the slider's knob slides up to PLAY; Menu's ring fills before the direction is pressed. Each is the gesture, then a rest. Readers who ask for reduced motion get the still: the gesture's middle. To check a loop, pause it at several moments (`animation-delay` negative, `animation-play-state: paused`) and look at the frames in a row.
