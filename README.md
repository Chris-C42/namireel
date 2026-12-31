# NamiReel

A pocket tape studio for the TrimUI Brick Pro: eight tracks of tape, drawn instruments and effects, and chords under your thumbs.

![Beacon, the FM engine](docs/img/beacon.png)

**The guide is at <https://chris-c42.github.io/namireel/>.** It has a quick start that builds one small song, a recipe for each job, a page for every sound, and a map of every control drawn on the Brick.

NamiReel is an original work. It is not affiliated with teenage engineering or TrimUI and contains none of their code, artwork, or sounds.

## What is in it

- **Eight instruments,** each a drawn scene that moves with the sound: Tide (virtual analog), Halyard (plucked string), Drift (sample synth), Beacon (FM), Arcade (chip and console voices), Silt (granular), Shingle (drum synth), and Flotsam (a sample kit).
- **Eight effects:** Swell (chorus, phaser, flanger), Cove (tape echo), Grotto (reverb), Sluice (resonant filter), Barnacle (lo-fi), Breaker (drive), Spindrift (pitch and shimmer), and Eddy (granular delay). Four modulation sources, two per track, among them Tiller, which replays a gesture recorded from a stick.
- **Moves:** while recording, what the sticks do to a sound is kept in the clip and plays back; curves can be drawn and bent in the piano roll.
- **Patches:** a starter library of a hundred and six, eight quick slots a track to switch between while playing, and a roll of the dice for any page of a sound.
- **Tape:** record notes, a track's sound, or the microphone; replace or overdub; split, copy, lift, drop, join, print, and bounce; seven tape machines with a character amount; WAV export.
- **Notes:** a piano roll with step entry, a drum grid, and pattern clips with per-step locks, chance, and ratchets. Keys, pads, and a chord surface with strum, arpeggio, and a phrase looper.
- **Chords:** a chord lane along the tape, recorded or placed by hand; clips that follow it, so one riff serves a whole song; a clock face for shaping a chord voice by voice; a track that plays the lane as a backing.
- **Toys:** clips that make their own notes: a Euclidean ring, bell buoys that drift in and out of step, and pebbles in a rock pool. Re-roll them, let every pass differ, or keep what they played as notes.
- **Mixer:** two sends, a master effect, EQ, and a compressor.
- **Help in the app:** a controls card for the room you are in, QR codes to the guide, and first-day tips.
- **Updates over Wi-Fi** on the Brick Pro, with the version before kept to go back to.

![The controls card](docs/img/controls.png)

## Install on a Brick Pro

NamiReel runs on the Brick Pro's stock firmware (tested on 1.1.2) and starts from the stock Apps menu.

1. Download `namireel-<version>-brick.tar.gz` from this repository's [Releases](../../releases).
2. Unpack it into the `Apps` folder of the Brick's SD card, so that `Apps/NamiReel/launch.sh` exists.
3. Restart the Brick. The stock menu lists a new app only after a restart.

Your tapes, samples, patches, and exports are kept in a `NamiReel` folder at the top of the SD card. Updates never touch them.

When Wi-Fi is on, NamiReel looks for a newer version as it starts and offers it; A installs, B leaves it. The check is a plain download of a small file from this repository's pages. Nothing about you or your Brick is sent.

## Build it

The app is C++17 with SDL2 and builds with CMake.

```sh
cmake -S . -B build -G Ninja
cmake --build build
ctest --test-dir build
```

That makes the Linux programs and runs the tests. It needs CMake, Ninja, a C++17 compiler, and SDL2's development files. `wsl-build.sh` is the maintainer's wrapper for a WSL setup with MinGW-w64 (the Windows build) and the tg5040 toolchain container (the Brick Pro build); its header lists its commands.

- [DESIGN.md](DESIGN.md): what the app is and how the code is laid out.
- [docs/controls.md](docs/controls.md): every control, as built.
- [docs/releasing.md](docs/releasing.md): how a version reaches the Bricks.
- [guide/README.md](guide/README.md): how the guide is built from scripts that play the real app.

Day-to-day development notes and plans are kept outside this repository.

## Licence

NamiReel is free software under the GNU General Public License, version 3 or later: see [LICENSE](LICENSE). The libraries and fonts it uses keep their own licences, listed in [third_party/README.md](third_party/README.md).
