# First device session: checklist

This is the checklist for the first time NamiReel runs on the Brick Pro (stock firmware 1.1.2). It covers the first milestone's device checks: drawing, sound through ALSA, input through evdev, and the frame rate. The program under test is the **test card** (`namireel_testcard`), a diagnostic screen that uses only the platform layer. It draws every kind of shape, shows every control live, and plays a tone while A is held.

Work through the steps in order. Each step says what to do, what should happen, and what to send back. Everything the program prints goes to one log file per run, so most answers are "send the log". Step 13 has a table of findings that mean a setting should change.

## What you need

- The device with a charged battery, and wired headphones.
- The PC with this repo, for building and installing.
- A way to read files off the device. Use `scp brick:/mnt/SDCARD/NamiReel/logs/* .` (single files over scp work), or take the SD card out and read `NamiReel/logs/` on the PC.

## Where things are on the device

| What | Where |
|---|---|
| Test card | `/mnt/SDCARD/Apps/NamiReelTestCard/` (Apps menu: **NamiReel Test Card**) |
| App | `/mnt/SDCARD/Apps/NamiReel/` (Apps menu: **NamiReel**): `launch.sh`, and each version in its own folder, `v0.8.0/` (the program is `v0.8.0/namireel`); `update/current` names the one that runs (wave 8) |
| Logs | `/mnt/SDCARD/NamiReel/logs/namireel_testcard.log` is the latest run. `.log.1` is the run before it, and so on up to `.log.3`. |
| Options without rebuilding | `args.txt` in the app's folder. Options go on one line or several, and `#` starts a comment. `args-example.txt` beside it lists them. |

To set an option over SSH: `ssh brick 'echo "--audio-period 128" > /mnt/SDCARD/Apps/NamiReelTestCard/args.txt'`. To go back to the defaults: `ssh brick rm /mnt/SDCARD/Apps/NamiReelTestCard/args.txt`.

**Leaving the test card:** hold **Select + Start** together for about one second. Pressing them one at a time is fine; holding both is the exit.

---

## 1. Build and install

**Do**

1. On the PC, build and stage:
   ```powershell
   wsl -d trimui-dev --exec sh /mnt/DRIVE/PATH/namireel/wsl-build.sh device
   ```
2. Start the device session as usual: Wi-Fi on, SSH on, and `sh tools/brick-awake.sh on` from Git Bash.
3. From Git Bash, run the installer. Without `--yes` it only says what it would do.
   ```sh
   sh projects/namireel/install-dev.sh          # read the plan
   sh projects/namireel/install-dev.sh --yes    # do it
   ```

**What should happen**

- `wsl-build.sh device` ends with `staged NamiReelTestCard`, and `staged NamiReel` if the app linked.
- The installer prints `installed NamiReelTestCard`. Then the program runs its input self-test on the device, with no screen and no sound, and prints `namireel: input self-test: all 137 checks passed`. The same happens for `NamiReel` if it was staged.

**Send back**

- The installer's output.
- If the self-test line is missing, send the error instead. "not found" or "cannot execute" means the program could not start on the device.

## 2. Launch the test card

**Do**

Open the Apps menu and start **NamiReel Test Card**. Its icon is a wavy reel above four coloured bars. The first time after installing, reboot the device: the stock menu lists a new app only after a restart.

**What should happen**

Within about two seconds a full-screen card appears:

- a status strip on top, with NAMIREEL TEST CARD, a running clock, `OUT 768 FR 16.0 MS`, and a frame counter;
- six tiles: TYPE, STROKE, FILL, MOTION, and a wide INPUT tile;
- four coloured parameter cells: MARKER, SWELL, SWEEP, GLOW;
- a hint bar at the bottom.

The reel in MOTION turns, and the wave beside it moves. Nothing flickers, and nothing is cut off at the edges.

**Send back**

- "Looks right", or a photo of the screen if anything is missing, garbled, stretched, black, or flickering.
- If it returns to the menu at once, send the log from step 3.

## 3. Read the first lines of the log

**Do**

Leave the card running and fetch `/mnt/SDCARD/NamiReel/logs/namireel_testcard.log`.

**What should happen**

The first lines should look like this. Numbers in angle brackets will vary.

```
<date> launcher: namireel_testcard from /mnt/SDCARD/Apps/NamiReelTestCard (pid <n>)
launcher: firmware 1.1.2, kernel 4.9.191
launcher: holding /tmp/stay_awake            (or "was already there", if brick-awake.sh is on)
launcher: CPU governor ondemand (not changed)
launcher: MainUI is not running              (or "is running")
launcher: playback device before start: closed
launcher: args.txt: (none)
namireel: Brick Pro build; SDL 2.30.8 (built with 2.26.1), video driver mali, drawable 1024x768, vsync on
namireel: OpenGL ES <version> | <renderer, e.g. PowerVR Rogue GE8300> | window stencil bits: <n> | path: <direct or off-screen buffer (...)>
namireel: sound through alsa hw:audiocodec,0 via softvol: 48000 Hz, 2 channels, 256 frames per buffer, latency 768 frames (16.0 ms)
namireel: audio: hw:audiocodec,0 via softvol, 256 frames per period x 3 = 768 frames (16.0 ms); thread SCHED_FIFO priority 50, flush-to-zero on, memory locked (current and future pages)
namireel: input: evdev /dev/input/event3 "TRIMUI Player1": axes X <min>..<max>, Y ..., Z 0..255, RX ..., RY ..., RZ 0..255, HAT0X -1..1, HAT0Y -1..1, slider 1 = EDIT (PLAY is 0), event times on the monotonic clock; Select + Start held 1 s leaves
```

What each line tells us:

| Line | Good | Needs attention |
|---|---|---|
| `video driver` | `mali` | Anything else. Also `drawable` other than `1024x768`. |
| `window stencil bits` / `path` | `8` / `direct`. Or `0` / `off-screen buffer (stencil8)`, which works but costs a copy per frame. | `no usable off-screen buffer` in the log, and the card does not start. |
| `sound through` | `alsa hw:audiocodec,0 via softvol` | `alsa hw:audiocodec,0`: the volume keys will do nothing. `plughw:` or `default`: something else holds the codec, probably MainUI through dmix, so latency is high. Either way the `namireel: alsa: ...` lines above it say why the better paths failed. |
| period and buffer | `256 ... x 3 = 768 frames (16.0 ms)` | Other numbers mean the driver rounded the request; just note them. |
| `thread` | `SCHED_FIFO priority 50` | `normal priority (SCHED_FIFO 50 refused: ...)` |
| `memory` | `memory locked (...)` | `memory not locked (...)`: harmless for this test. Note it. |
| `input` | `evdev /dev/input/eventN "TRIMUI Player1"` | `no evdev device named "TRIMUI Player1" (found: ...)`: the list shows what was there. |
| `playback device before start` | `closed` | `state: RUNNING`: another program still had the codec open when the card started. |

**Send back**

The whole log, or at least these first lines. Also note whether MainUI was running.

## 4. Every button

**Do**

Press and hold each control in turn, and watch the INPUT tile. Its pill or shape should fill while the control is held and empty when you let go:

| Press | What lights in INPUT |
|---|---|
| D-pad up, down, left, right | the matching square of the D-pad cross (left side) |
| **A** (right face button) | the right circle, orange |
| **B** (bottom) | the bottom circle, white |
| **X** (top) | the top circle, green |
| **Y** (left) | the left circle, blue |
| L1, R1 | `L1`, `R1` pills (top corners) |
| L2, R2 | `L2`, `R2` pills (outermost top corners) |
| L3 (press the left stick) | the left stick's circle gets a thick outline |
| R3 (press the right stick) | the right stick's circle gets a thick outline |
| Select, Start, Menu | `SELECT`, `START`, `MENU` pills (centre top) |
| F1, F2 | `F1`, `F2` pills |
| Home, volume up, volume down | **nothing** in INPUT. The system may react to them; see steps 9 and 10. |

Also try two at once, for example L1 + R1 or A + B; both should light. Holding a face button and tapping the D-pad changes that colour's number by 1 (left/right) or 10 (up/down). Holding A also plays the tone (step 6).

**What should happen**

Every control lights exactly its own pill, at once, and nothing stays lit after release.

**Send back**

- "All correct", or a list of what lit the wrong thing, lit nothing, or stuck.
- If L2/R2 sometimes do not register, say so; their threshold is half travel.

## 5. Both sticks and the slider

**Do (sticks)**

1. Push the left stick fully right, left, up, and down, holding each for a moment. Under its circle in INPUT are two numbers: X then Y.
2. Circle it slowly all the way round at full throw.
3. Let go.
4. Do the same with the right stick.

**What should happen**

- The dot follows the stick in the same direction. Up is up on screen.
- Right is about `+1.00 +0.00`, left `-1.00 +0.00`, up `+0.00 +1.00`, down `+0.00 -1.00`.
- Small pushes read `+0.00` until about 15 % of travel; that is the dead zone.
- After letting go, both numbers return to exactly `+0.00`.
- MARKER and SWELL (left stick) and SWEEP and GLOW (right stick) move while the sticks are pushed and stop when they are let go.

**Do (slider)**

Move the slider to the other position, then back.

**What should happen**

The SLIDER box in INPUT and the pill at the right end of the hint bar switch between **EDIT** and **PLAY**. The log's `input:` line from step 3 says which value the slider had at start.

**Send back**

- For each stick and direction, the largest number you could get, for example "left stick left: -0.93". Say whether each stick settles at `+0.00`, and whether any direction is reversed.
- **Which physical slider position showed PLAY.** Describe it in words, for example "towards the D-pad" or "away from me". We want PLAY to be the position that feels like "on". If the other position should be PLAY, see step 13.

## 6. The tone: headphones, then the speaker, at three buffer sizes

The tone is 440 Hz at -20 dBFS (quiet), played while **A** is held. It fades in and out over 5 ms, so pressing and releasing A should not click.

**Do**

1. Plug in headphones and set a comfortable volume.
2. Hold A for at least 30 seconds and listen for crackles, clicks, or dropouts. Count them roughly.
3. Keep holding A, and with the other hand sweep both sticks around quickly for a few seconds. This loads the screen. Listen again.
4. Tap A ten times quickly; each tap should be a clean short beep.
5. Unplug the headphones and repeat steps 2–4 on the speaker.
6. Leave the card (Select + Start).
7. Set `--audio-period 128` in `args.txt` (see "Where things are"), start the card again, and repeat steps 2–6 with headphones only.
8. Repeat with `--audio-period 512`.
9. Remove `args.txt`.

**What should happen**

- A steady, clean tone at 256 (the default).
- After each run, the log's last lines include one like this:
  ```
  namireel: audio: stopped after 74.2 s: 0 underruns, 0 suspends; render time per period average 0.012 ms, longest 0.090 ms, of 5.33 ms
  ```
- While the card runs, a line `namireel: audio: N underruns in the last minute (T in all)` appears once a minute, but only if underruns happened.
- The `sound through` line in the log says `latency 384 frames (8.0 ms)` at 128 and `latency 1536 frames (32.0 ms)` at 512.

**Send back**

- For each of 256, 128, and 512: "clean", "a few clicks", or "constant crackle", and whether stick sweeping made it worse. Do this for the speaker too at 256.
- The three logs: `namireel_testcard.log`, `.log.1`, and `.log.2` right after the 512 run. They are the 512, 128, and 256 runs, newest first.
- Any hiss or hum with A not held, on headphones or the speaker. The Brick Pro's speaker amp is known to hiss.
- Whether loud parts sounded squashed or "pumping". The codec may have a hardware compressor; it would show as the level dipping and recovering.

## 7. Frame rate

**Do**

Leave the card running untouched for at least two minutes, then leave it and fetch the log.

**What should happen**

One line per minute, and one at the end:

```
namireel: last minute: 3612 frames in 60.0 s (60.2 fps), longest frame 18.4 ms, 0 over 25 ms
namireel: whole run: ... (60.x fps), longest frame ..., N over 25 ms
```

About 60 fps, with few or no frames over 25 ms. One long frame at the very start is normal. The on-screen FRAME counter and clock should move smoothly.

**Send back**

The `last minute` and `whole run` lines.

## 8. Volume keys

**Do**

Hold A for the tone and press volume up and volume down a few times. Then leave the card and check the volume in the stock menu.

**What should happen**

- The tone gets louder and quieter. The stock volume overlay may appear.
- Nothing lights in INPUT.
- After leaving, the system volume is wherever you left it. It must not jump to a different level.

**Send back**

- "Works", or "no change".
- If there is no change, include the `sound through` line from the log.
- Say whether the system volume changed by itself after leaving.

## 9. Home

**Do**

With the card running, press Home once. Wait five seconds, then press it again.

**What should happen**

We do not know yet; this step finds out. In other apps, Home opened the stock quick-settings popup and the app kept running.

**Send back**

- Did a popup appear, and was it drawn over the card?
- Did the card keep running? The clock in the status strip should still be moving.
- Did the controls still reach the card while the popup was up, or after it closed?
- Did the app close by itself? If so, the log ends with `exited with 137` (killed) instead of `exited with 0`. Send the log.

## 10. Power key (sleep) and waking

**Do**

1. With the card running and headphones in, press the power key once. The screen should go off and the device should sleep.
2. Wait about ten seconds, then press power again to wake it.
3. Hold A.

**What should happen**

- The card is back, the clock continues, and the controls work.
- The tone plays again. After a sleep, the sound output is restarted automatically.
- When you leave, the log's `stopped after` line shows `1 suspends`, or the line shows `underruns` going up by one or two.

**Send back**

- Whether the screen, the controls, and the tone all came back.
- The log.
- If the device did not wake properly, or Wi-Fi did not come back, say so. Recovery is the usual reboot.

## 11. Leaving

**Do**

Hold Select + Start for about one second.

**What should happen**

- The stock Apps menu comes back.
- The log ends with:
  ```
  namireel: input: Select + Start held, leaving
  namireel: audio: stopped after ...
  namireel: whole run: ...
  <date> launcher: namireel_testcard exited with 0
  <date> launcher: done
  ```
- If the launcher created `/tmp/stay_awake` (see step 3's log), it is gone afterwards. If `brick-awake.sh` was holding it, it stays.

**Send back**

"Left cleanly", or what happened instead, with the log.

## 12. The app itself (only if `NamiReel` was installed)

**Do**

Start **NamiReel** from the Apps menu, look around for a minute, then hold Select + Start.

**What should happen**

It starts with the same kind of log lines as the test card, in `/mnt/SDCARD/NamiReel/logs/namireel.log`. The app is still in development, so what it shows depends on how far the other modules have got.

**Send back**

- A photo of the screen.
- `namireel.log`.

## 13. Findings that mean a setting should change

| If you see | It means | Change (in `args.txt` first; we make it the default afterwards) |
|---|---|---|
| PLAY shows on the slider position that should be EDIT | The slider mapping is backwards for this device | `--slider-play-value 1` |
| Crackles at 256 with `underruns` > 0 in the log, clean at 512 | 5 ms periods are too short here | `--audio-period 512` (or try `--audio-periods 4` at 256 first) |
| Clean at 128 with 0 underruns | Lower latency is available | `--audio-period 128`; we would make it the default after more tests |
| Crackles at every size with 0 underruns | Not a buffer problem. Likely the codec, the amp, or Wi-Fi interference. | No setting. Send the logs. We will not change Wi-Fi or the CPU governor without asking you. |
| `thread normal priority (SCHED_FIFO ... refused ...)`, with underruns | The audio thread is not real-time | Report it; this needs a code change |
| Underruns only while sweeping the sticks | The screen's work is delaying sound | Try `--audio-cpu 3` to keep the audio thread on one core, and report the result |
| `sound through alsa default` or `plughw:` | The codec was busy, probably MainUI's dmix | Report it with the `launcher: MainUI ...` and `playback device before start` lines; this needs investigation, not a setting |
| `sound through alsa hw:audiocodec,0` (no softvol) and the volume keys do nothing | The softvol stage could not be set up | Report the `namireel: alsa:` lines; this needs a code change |
| `path: off-screen buffer` and fewer than 55 fps | The extra copy costs too much | Report it; this needs a code change. `--force-fbo` only matters on the desktop. |
| A stick reads reversed, or never reaches about ±0.95 | Axis direction or range differs from the notes | Report the numbers; this needs a code change |
| The card does not start at all | Usually a library or GL problem | Send the log. Then try `--audio sdl` and `--input sdl` (one at a time) to see which part fails. |
| `late callback` lines whose callback ran about 15 ms, with a `sunxi_ledc_irq_handler ... wait time` line in `dmesg` at the same moment | The kernel stopped a processor to print the LED driver's error (section 15) | Check the `render threads keep to processors 1-3` line is in the log. If it is, send the log and `dmesg`. |
| `underrun` lines that say "woken N times by its own clock without finding any" | The device had no room for that long: the output really stalled | Try `--audio-periods 4`. Send the log. |
| `underrun` lines after a callback that was not late, and a growing "found room the device had not announced" count | The sound card's interrupt came late and the thread's own clock covered for it; an underrun means it did not cover enough | `--audio-own-clock 0` wakes it sooner. Send the log. |
| A click when the record panel opens or a microphone take starts | The microphone was opened while sound played | Look for `microphone: opened at start-up and kept open`. If the log says `not opened at start-up`, send the reason it gives. |
| A microphone take sits early or late against the tape by a constant amount | The sound card's own round trip is not the 96 frames assumed | `--mic-trip FRAMES` (48 frames is a millisecond; a larger figure moves the take earlier). Section 15 says how to measure it. |

## 14. The sound engine's benchmark (no screen, no sound)

`namireel --bench` times the sound engine on a tape without opening a window or the sound device, so it can run over SSH while MainUI has the screen. It reads the tape and writes nothing. Run it from a copy of the program in `/tmp` (the SD card cannot run programs), with NamiReel itself closed:

```sh
ssh brick 'mkdir -p /tmp/nr-bench'
# copy dist/brick/NamiReel/v<version>/namireel and a tape's folder into /tmp/nr-bench with tar over ssh, then:
ssh brick 'cd /tmp/nr-bench && LD_LIBRARY_PATH=/usr/trimui/lib ./namireel --bench "/tmp/nr-bench/my tape" --paced --threads 3 --chord 2 --arp 2'
ssh brick 'rm -rf /tmp/nr-bench'
```

- **`--paced`** keeps a sound device's time at the audio thread's real priority, so the figures are for the CPU clock the stock governor really gives. Without it the engine runs flat out and the governor soon raises the clock to its top: that is a full-clock measurement, which wants the owner's OK first.
- `--seconds N` sets the length of the run (default 20). The hash covers the whole run, so only runs of the same length compare.
- `--threads N` sets the render threads (1 to 8); `--chord T` and `--arp T` play seven-note chords and an arpeggio on a track on top of the tape; `--profile` adds the cost of every track, module, and stage. `synthetic` in place of a folder is a dense tape built in code.
- It prints the average, 99th-percentile, and worst callback against the 5.33 ms period, late callbacks and underruns, what the threads did, the CPU clock seen, and a hash of the output. **The hash must not change** with the thread count or the pacing.
- `namireel --bench hashes` prints a hash for every instrument, effect, modulation source, and machine. Two builds whose lists match line for line make the same sound on that processor: run it before and after any change of compiler or compiler flags.

**How the render threads share the machine** (wave 7). On a device build the benchmark runs the threads as the app does: kept to processors 1-3, working no longer than 500 microseconds without a short sleep. The options below change that, to compare:

| Option | Meaning |
|---|---|
| `--tuning legacy\|neighbourly` | `legacy` is wave 6: workers spin for the whole callback and nothing ever sleeps. `neighbourly` is what the app ships with on the device. |
| `--cpus LIST\|any` | The processors the render threads keep to (`1-3`, `0,2`, `any`). |
| `--stretch-us N`, `--ease-us N`, `--breath-us N`, `--spin-us N` | The parts of the tuning: the longest stretch of work without a sleep, how long an idle thread spins before it sleeps, how long a short sleep is, how long a worker looks on for more work. |
| `--device-cpu N` | With `--paced`: the wake-ups come from a thread kept to processor N, as a sound card's interrupt comes from the processor that handles it (0 on the Brick Pro). `--own-timer-ms M` adds the audio thread's own clock, as the ALSA backend has it. |

**A stall that explains itself.** `--trace` makes every render thread keep a trace of its last few hundred events, and starts a witness thread on a processor the render threads do not use. When a callback takes longer than `--stall-ms` (default 3.5) or the audio thread wakes more than `--late-ms` late (default 2), the run prints a stall report (at most `--stall-reports`, default 6):

- when the callback began on the monotonic clock, which is the clock `dmesg` prints, so a kernel message can be matched to it;
- what the witness saw during it: each of the program's threads with its state, processor, priority, processor time, and how often it was switched out by itself and by force; and the interrupts and soft interrupts counted on each processor between its looks;
- every render thread's events from a period before the stall to its end, merged in time: the callback's start and end, each track taken and done, each wait, sleep, and wake, with the processor the thread was on, and a note where a thread was off the processor for part of the time between two of its events.

A thread that sat "on the processor" through a gap of many milliseconds, with no track finished, was stopped by something the kernel did on that processor with interrupts off. The trace costs about 7 % of the callback time; leave it off for timing figures. `--no-witness` keeps the trace without the witness thread.

The run's last lines count the LED driver's timeouts if they are asked for around it: `dmesg | grep -c "sunxi_ledc_irq_handler.*wait time"` before and after.

## 15. What the log says about the sound (wave 7)

Everything here is in `/mnt/SDCARD/NamiReel/logs/namireel.log` after a session. None of it needs anything done on the device beyond playing.

**The 16 ms hole.** The stock kernel prints an error from its LED driver's interrupt handler when the driver's own thread is held up for more than 0.6 ms (`sunxi_ledc_irq_handler()1285 - wait time is more than 600000 ns`). The print goes to the serial console at 115200 baud with interrupts off, on processor 0, which stops that processor for about 15 ms. Wave 6's render threads caused the hold-ups (they ran at real-time priority for a millisecond at a stretch on the processor the LED thread was using) and one of them was then on processor 0 when it stopped. Since wave 7 they keep off processor 0 and work in short stretches. At start-up the log says so:

```
namireel: audio: 3 render threads; the extra ones work when a tape needs them
namireel: audio: render threads keep to processors 1-3 and work no longer than 0.50 ms without a short sleep
```

**A late callback** (one that took longer than its period) is logged when it happens (the first four of a burst; the rest are counted in the `overload` line that follows):

```
namireel: audio: late callback 81234: 16.42 ms of a 5.33 ms period, 5.34 ms after the one before began; the audio thread was on processor 2 (2 at its end), on a processor for 16.40 ms of it; it waited 15.21 ms for a track render thread 2 held (last on processor 1); with: ...
```

- "on a processor for 16.40 ms of it": the thread was not switched out, so the time went inside the kernel or into the work itself. A small figure there means the thread was kept off the processor.
- "it waited ... for a track render thread N held": the time was lost on that thread's processor, not the audio thread's.
- After such a line, `dmesg | grep sunxi_ledc | tail` on the device shows whether the LED driver printed at that moment (the device's clock runs about 2 s ahead of the PC's; `dmesg` times are seconds since boot, as `cat /proc/uptime` gives).

**An underrun** (the output ran dry) is logged by the audio device, each one, with what led up to it:

```
namireel: audio: underrun at 812.44 s, the audio thread on processor 2: the callback before it took 1.12 ms (a period is 5.33 ms) and began 21.30 ms earlier; the thread then waited 15.80 ms for room, woken 12 times by its own clock without finding any
```

- A callback that took longer than about two periods explains its own underrun: look at the `late callback` line beside it.
- A short callback followed by a long wait "without finding any" room means the sound card itself did not move for that long.
- "the write straight after it found the device dry" means the thread came to the device late: the callback's own time and how long before it began say whether the callback or the wake-up was late.
- When the app closes, `waiting for room: its own clock woke the thread N times; M of them found room the device had not announced` says how often the thread's own clock (1 ms after the device should have had room) covered for a late interrupt. The once-a-minute `audio:` line carries the same count as "late wake-ups from the device".

**The microphone.** It is opened once at start-up and kept open, and what it hears is thrown away until the record panel or a recording wants it:

```
namireel: microphone: opened at start-up and kept open (...); the record panel and recording to tape use it without opening the sound card again
namireel: microphone: the two seconds after it was opened at start-up cost the output 0 underruns
namireel: microphone: alsa hw:audiocodec,0, 48000 Hz, 2 channels, the left channel, standing by since start-up; opening it took 0.00 ms of a frame
namireel: microphone: the two seconds after it began to listen: 0 underruns, 0 late callbacks
```

- The second line is the one underrun that opening the capture stream used to cost every time; at start-up nothing is playing yet.
- The third is printed when the record panel opens. Opening the sound card's capture stream takes 165 ms on the Brick Pro and closing it 16 ms (measured with `--self-test-capture`), all of it on the screen's thread; standing by, both are a flag. A `closing it took N ms of a frame` line appears only when a close cost 2 ms or more, which standing by never does.
- The fourth is printed two seconds after the record panel opened or a microphone take began: both figures should be 0, and there should be no click.
- `not opened at start-up (...)` means the app behaves as before wave 7: the microphone opens when it is wanted, with the click, or there is "no microphone".
- `namireel --self-test-capture` (headless, a second or two, no sound) prints how long opening and closing the device takes on the thread that asks, and the same once it stands by.

**A recording of sound straight to tape** says what it did:

```
namireel: record: the microphone onto track 3 from 9.600 s (replace); 12.0 min to the end of the tape; microphone gain +0 dB
namireel: record: the microphone is placed by the sound card's clocks: the capture stream's frame count runs -1234.5 frames from the output's, and 96 frames (2.0 ms) are taken for the card's own round trip; the output plays 768 frames (16.0 ms) behind the engine
namireel: record: a take of 8.31 s of the microphone laid on track 3 at 9.600 s (replace)
```

- "N engine blocks never arrived and are silence in it" means the screen stood still for more than five seconds during the take.
- "N frames of the microphone had not arrived and are silence" means the capture stream fell behind at the take's end.
- "placed by a guess" means the sound device could not say where its streams are in time (the SDL backends cannot); the take is then within a screen frame or two of its place, not on it.

**Measuring the microphone's round trip.** With the speaker on and the click on, record the microphone for four bars over an empty tape, then look at the take against the bar lines at the closest zoom, or export the tracks and measure the click's distance from the beat in an editor. The distance is what `--mic-trip` should add to its 96 frames (later in the take: add; earlier: take away), less the time the sound took from the speaker to the microphone (about 14 frames for every 10 cm between them).

## 16. Updates (wave 8)

The launcher keeps its own log, `/mnt/SDCARD/NamiReel/logs/launcher.log`: every start ("starting 0.8.0", "starting 0.8.1 (new: start 1)"), every switch and going back, and anything it had to mend. The app's log has the update lines, all starting `namireel: update:`: the lane and whether it checks, what the check found ("checked the test lane: it has 0.8.1; this is 0.8.0: newer", or "no answer: ..." with curl's reason), and each step of an install.

- With no update address in the build, the log says "no update address: not checking", and the system sheet has no updates row.
- `ssh brick cat /mnt/SDCARD/Apps/NamiReel/update/current` (and `previous`, `skip`) say which versions are there; `ls /mnt/SDCARD/Apps/NamiReel` shows the version folders.
- The updater runs headless too, against a copy under `/tmp` (never the real app folder): `namireel --update-tool status|check|install|back --app-root DIR --data DIR` (`--help` lists the options). The end-to-end test runs on the device with releases made beforehand on Linux; see the top of `tests/update/e2e.sh`.

## After the session

The results go into the development notes (NOTES.md, a working file that is not in the public repository), with the date.
