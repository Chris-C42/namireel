# NamiReel design

The working spec. It says what the app is and the rules every part follows. Interfaces live in the headers under `src/`; where this page and a header disagree, the header wins and this page gets fixed.

Decisions and their reasons are in NOTES.md and the milestones in PLAN.md: working files kept beside this one, not in the public repository.

## 1. What it is

A tape-first music workstation for the TrimUI Brick Pro, played entirely from the gamepad. It is a homage to the teenage engineering OP-1: a multitrack tape, small instruments and effects that each have four parameters and one illustrated screen, and a lo-fi character. It is not a clone. Every name, drawing, and line of DSP is our own or comes from compatible open-source code.

What it adds to that idea: eight stereo tracks, note clips that stay editable on the tape, a full piano roll, undo and redo, a layered chord instrument, tape machines with different characters, and performance controls built around two analog sticks.

## 2. Vocabulary

| Word | Meaning |
|---|---|
| Tape | One project, usually one song: 8 stereo tracks, 12 minutes at normal speed. |
| Machine | The tape machine a tape runs on. It sets the sound (saturation, wobble, noise, bandwidth) and the look. Track count and length never change. A tape also sets how strong its machine's character is, from 0 to 200%. |
| Track | One of the 8 lanes. Each track has its own sound. |
| Sound | A track's instrument: one engine, an amp envelope, two effect slots, and two modulation sources, A and B. Each source moves any instrument or effect parameter by that parameter's own depth for it, from -1 to 1; B can also move A's parameters. Saved as a patch. |
| Clip | A block of notes and automation on a track. It plays the track's sound live and stays editable. Drawn as an outline ("ghost") on the tape. |
| Take | A piece of recorded audio, stored as a WAV file in the project: a print, a bounce, or a recording of a track's sound or of the microphone. |
| Region | A placement of all or part of a take on a track. Drawn as solid tape. |
| Piece | A clip or a region: one block on a track's lane. |
| Selection | A stretch of tape over one or more neighbouring tracks, marked in the TAPE room. With none, an edit applies to the piece under the playhead. |
| Chord lane | The row of the tape that holds the song's chords, above the first track. |
| Follow | A clip's choice to move its notes with the chord lane: with the root, or staying close. |
| Marker | A point on the tape's ruler to jump to. Markers have no names. |
| Print | Render a clip to a take through the machine's record stage, replacing the clip with a region. |
| Pattern | A clip whose loop is a number of steps, 1 to 64, of one length (a quarter note down to a thirty-second, or a triplet), repeating for the clip's length: the step sequencer. A step may play by chance and may ratchet. |
| Toy | A clip that makes its own notes: a Euclidean ring, the bell buoys, or the rock pool. It has a **roll**, which a re-roll changes, and plays in **passes**, each the same or, with vary on, each its own. |
| Lock | A parameter value a pattern holds for one step, in place of the sound's own. |
| Move | Automation: a curve for one parameter of the track's sound, kept in a clip. Recorded with F1 from the sticks, or drawn in NOTES. |
| Sample | A sound in the library, held as a WAV file: shipped, copied to the card, sampled from the tape, or recorded from the microphone. Sounds refer to samples by name. |
| Kit | Sixteen pads, each a sample or a slice of one with its own settings: what the sample drum module, Flotsam, plays. |
| Quick slot | One of eight sounds put by for a track, kept with the tape, to switch to while playing. |
| Phrase | A few bars played once and kept with a track, which each key then plays whole from its own note. Two takes a track. |
| Bounce | Mix the other tracks in a stretch of tape into audio on one track. The sources are muted, not removed. |
| Room | One of the four top-level screens: SOUND, TAPE, MIX, NOTES. |
| Page | Four parameters shown together, one per control colour. |
| Module | Anything with pages and a scene: a synth or drum engine, an effect, a modulator, a sequencer. |
| Scene | A module's illustration. It moves with the module's parameters and its live signal. |

## 3. Controls

### The device

D-pad, A (right), B (bottom), X (top), Y (left), L1, R1, L2, R2 (digital), two analog sticks with click (L3, R3), Start, Select, Menu, F1, F2, and a two-position slider. Volume keys stay with the system. Home is avoided: stock firmware binds it to a popup and can kill the app.

### The four colours

Every page has four parameters in a fixed order: **blue, green, white, orange**.

| Colour | Stick axis | Fine-adjust button |
|---|---|---|
| Blue | Left stick, left/right | Y (left) |
| Green | Left stick, up/down | X (top) |
| White | Right stick, left/right | B (bottom) |
| Orange | Right stick, up/down | A (right) |

- **Sticks are rate controls.** Pushing a stick moves the value at a speed set by how far it is pushed; letting go leaves the value where it is. Small deflections move slowly enough for fine work.
- **Fine adjust:** hold a colour button and tap D-pad left/right for one step, up/down for ten. In the SOUND room nothing needs holding: the D-pad steps the last-touched parameter, which wears a rounded outline round its box, in its own colour.
- Stepped parameters (selectors) move one step per push past a threshold.
- Turning a control pops its name and value in its colour for about a second. Scenes carry no words at rest.

### The slider: Edit and Play

Up is PLAY, down is EDIT.

| | EDIT | PLAY |
|---|---|---|
| D-pad and ABXY | Navigate, select, and edit | Eight keys, pads, or chords for the focused track |
| Sticks | The four parameters of the current page | Performance: bend, modulation, strum, tape hands |
| L1 / R1 | Previous / next page | Octave down / up (extensions in chord mode) |
| L2 (hold) | Borrow PLAY while held | Sustain |
| R2 | Second row of parameters: a toggle in SOUND, held in TAPE and MIX | Borrow EDIT while held |

### Always available

| Control | Action |
|---|---|
| Start | Play / stop |
| F1 | Record on the focused track |
| F2 | Undo. Select + F2: redo |
| Menu (hold) + D-pad, or a flick of either stick | Go to a room: up SOUND, right TAPE, down MIX, left NOTES |
| Menu (hold) + L1 / R1 | Focus the previous / next track |
| Menu (tap) | System sheet: tapes, machine, tempo, key and scale, settings |
| Select (hold) | Shift layer |

Select + Start held for one second leaves the app on the Brick Pro, matching what front ends use it for. It has no other meaning. The full map as built is in [docs/controls.md](docs/controls.md).

**Anything that takes work off the tape needs a hold** of half a second, with a ring that fills while the button is down. The tap of the same button does something harmless instead: in TAPE a tap of B copies and a hold lifts, and there is no separate erase. TAPE and NOTES use the face buttons for their own edits, so the colour-button fine adjust and reset do not apply there. In SOUND, L3 is modulation source A and R3 is source B: a tap latches depth mode for that source, in which both sticks set its depths; the same click leaves and the other switches source. Holding a click instead is a moment of it with the other stick. In TAPE the clicks are resets: L3 sends the playhead to the start and R3 puts the speed back to 1.00; with Select held they reset the loop length and turn the click off. In NOTES, L3 is lock mode on a pattern and R3 the clip's moves, latched and left the same way. On a Tiller's own MOD page a tap of L3 records a gesture instead. In SOUND, Select + R1 rolls the page's values and Select + L1 goes back through the rolls.

**In PLAY**, Select + L1 or R1 switches the focused synth track between keys and chords, and Select held shows the perform page (strum, speed, slop, octave; with R2, the arpeggio's row; a tap of R2 turns to its second page, with the phrase looper, playing the chord lane, and the marks on the keys) and makes the eight buttons the track's quick slots (on chords, Select + R2). Select + L2 turns the track's arpeggio on and off, coming back with the pattern it last played. In chord mode L3 and R3 pressed together switch the voicing between lead and fixed.

### The play surface

In PLAY, the eight buttons run clockwise from the bottom on each cluster:

```
 D-pad:  down=1  left=2  up=3  right=4        face:  B=5  Y=6  X=7  A=8
```

- **Keys:** degrees 1–8 of the tape's scale, starting at the track's octave. Clockwise is the default of four **note layouts** the player chooses between in the system sheet: clockwise, alternating (the scale climbs thumb to thumb), left to right, and thirds (both clusters stack thirds an octave apart, and R2 held moves them up a degree). The layout belongs to the player, not the tape.
- **Pads:** eight drum sounds; L1/R1 switch between banks. Pads keep the clockwise order whatever the note layout.
- **Chords:** the eight chords of the key. See section 7.
- **Wheel:** a stick direction chooses the note or chord; a button sounds it.

A hint bar along the bottom always shows what the buttons do now, and changes as modifiers are held.

### Desktop

Any SDL game controller works with the same positions. Keyboard fallback: WASD is the D-pad, IJKL the face buttons (I top, J left, K bottom, L right), Q/E are L1/R1, 1/3 are L2/R2, arrow keys are the right stick, TFGH the left stick, Enter is Start, Tab is Select, Esc is Menu, F1 and F2 as labelled, and Space flips the slider.

## 4. Rooms

Each room keeps a 2:1 scene area with read-outs around it, on a 1024×768 logical canvas that scales to any window.

```
+--------------------------------------------------------------+
| status: tape name . counter . bar.beat . tempo . track . load|   48 px
+--------------------------------------------------------------+
|                                                              |
|                     scene, 1024 x 512                        |
|                                                              |
+--------------------------------------------------------------+
|   BLUE          GREEN          WHITE          ORANGE         |   four parameter cells
|   name          name           name           name           |   128 px
|   value         value          value          value          |
+--------------------------------------------------------------+
| hint bar: what each button does right now                    |   80 px
+--------------------------------------------------------------+
```

- **SOUND:** the focused track's sound. Pages: the instrument's own (ENGINE, AMP), FX 1, FX 2, MOD A, MOD B, and PATCH, the patch browser. Each MOD page shows its source's picture beside the list of what it moves. Holding Select shows a pick list of the modules that fit the page's slot. A patch is the whole track sound: the instrument, both effects, both modulation sources with their depths, and the octave. A sample cell's list is chosen by ear: moving along it plays the highlighted sample through the track's sound, and A takes it. The list ends in a **record** row, which opens the microphone panel: a meter, gain, a threshold for starting on sound, and, once a take is in, its outline with in and out marks to trim before it is kept.
- **TAPE:** the machine with turning reels, the chord lane, eight track lanes with regions and ghost clips, the playhead, the loop, markers on the ruler, and bar lines. Parameters: blue scrubs, green moves and sizes the loop, white is tape speed, orange is the click level; the second row has tempo, loop start, zoom, and snap. Select held stretches a selection that snaps to a grid set by the zoom. The edits are split, copy, lift, drop, join, bounce, print, and sample (the selection rendered into a new sample for the library), and on toy clips, with R2 held, re-roll, vary, and turning into notes. A toy wears its mark in the corner of its clip and shows each pass as it will play. The system sheet holds the tape browser (open, new, copy, rename, delete to a trash folder), the sample browser (hear, rename, delete to the trash), the exports, and the player's settings, among them the record mode (replace or overdub) and what F1 records (notes, the track's sound, the microphone, or chords to the lane). Up from track 1 is the chord lane, where chords are placed, changed, sized, cut, copied, and lifted. Select and R2 held together show the settings of the clips an edit would apply to: whether they follow the chords.
- **MIX:** eight channel strips, two send buses, and the master. Pages in six sections: levels (pan on the second row), sends (A on the main row, B on the second), send A's effect, send B's effect, the master effect, and the master (EQ, compressor, out). L1 and R1 turn the page; D-pad up and down jump a section.
- **NOTES:** the focused track's notes along the tape, with a cursor: a piano roll for a synth, and the same roll with named pad rows for a drum module. The four colours are the cursor's time, pitch or pad, note length, and velocity. With the slider at PLAY and the tape stopped, the keys or pads enter notes step by step. On a pattern the room shows a step view with the locks beneath. R2 held shapes the pattern (step length, step count, length on the tape). Lock mode opens on a step page (chance and ratchet) and then turns the four colours into a page of the track's sound, written to the cursor's step. Whole steps, and a step's locks alone, copy and paste. R3 shows the clip's moves in a strip under the notes, one parameter at a time: points put, dragged, bent, and drawn with a stick, stretches copied and pasted. Select + X on empty tape opens the shelf of toys, and on a toy the room shows the toy's own picture, moving with the playhead, over a strip of its pass: pages of four values as in SOUND, A to re-roll, X for vary, Select + A held to turn it into notes. The lane's chords stand over the notes; a clip that follows them shows its notes as written, and a thin line where each one sounds. Select and R2 held together set whether it follows and the chord it was written on.

## 5. Sound architecture

Fixed facts: 48 kHz, 32-bit float inside, stereo, **64-frame engine blocks** whatever the device buffer size. Events take effect at block edges (1.3 ms). A render is identical at any device buffer size, which is what makes golden-file tests possible.

### Signal path

```
 per track:
   clips + live playing --> engine --> amp envelope --.
                                                      +--> FX 1 --> FX 2 --> level, pan --+--> master
   regions --> tape deck (speed, wow, flutter) -------'                                   |
                                                                 sends A and B <----------'
 master:  sum + returns --> master effect --> EQ --> compressor --> machine's own stage --> tape hiss --> click --> limiter --> level --> out
```

- **Render threads:** a block is rendered in three parts: the transport; each track into its own buffers (its events, tape, instrument, effects, and strip); and the mix, which sums the tracks in track order on the audio thread. The tracks are shared out between the audio thread and worker threads at the same priority (`audio/render_pool`), dearest first, so the output is the same bit for bit at any thread count. On the Brick Pro three threads render. Workers are woken only while the tracks cost 20% of real time on one thread, so a light tape renders as it always did. There the audio thread and the workers keep to processors 1 to 3, because the stock firmware handles every device interrupt on processor 0 and now and then stops it for 15 ms (NOTES.md, 2026-12-11); no render thread works longer than 0.5 ms without a real sleep, and an idle worker parks. Print, bounce, export, and mixdown use a renderer of their own with no pool.
- **Sends** are taken after the fader into two buses. Each bus holds one effect and comes back to the master at a return level. An empty bus returns nothing, and a bus with nothing sent to it sleeps. The master's drive is Breaker in the master effect slot (wave 9); a fixed stage of its own is not built.

- **Print** records the engine and amp envelope, before the effect slots, through the machine's record stage into a take. Effects stay adjustable after printing, and the printed region goes on through the sends live, as the clip did. The instrument's modulation is in the print.
- **Sound straight to tape** (F1 with the sheet's "record as" on track sound or microphone) lays a take on the focused track as it is performed. The track's sound is tapped where a print is tapped, before the effect slots, so the take plays back through them and they stay adjustable. The microphone is recorded mono with the record panel's gain and placed by the two streams' clocks (`core/stream_clock.h`), so it lies where it was performed against what was heard. Both go through the machine's record stage. Overdub mixes the audio already there into the new take; replace cuts it away.
- **Bounce** takes the other tracks after their strips, with their sends, before the master, without the machine's transport and playback stages, and through the record stage. The take then plays back through the master and the machine once.
- **F1 records moves with the notes**: a hand on a parameter of the recording track holds it over whatever plays (`Renderer::holdParam`), the engine reports where on the tape each value took effect, and each pass lays the moves into the clips under it (`layMoves` in `model/automation.cpp`), placed by the same clock as the notes. In replace the pass is the hand's from its first touch, in overdub only while it moves. The sound's own settings do not change.
- **A mixdown** (an export) is everything: the same renderer as live sound, bit for bit.
- **Seven machines:** Clean, Pocket (a cassette), Worn (a tired reel-to-reel), Memo (a dictaphone), Video (hi-fi video tape), Twelve (a 12-bit sampler), and Disc (magneto-optical). The five newer ones put their playback character on the master, so clips and the takes printed from them sit together. A record stage may look ahead (the disc's does); print and bounce make up for it. A change of machine glides and crossfades over 21 ms.
- **Character:** a tape sets the strength of its machine's character from 0 to 200% (`withCharacter` in `audio/machine.cpp`). At exactly 100% a machine is as designed; at 0% every machine is Clean, sample for sample; above 100% its depths grow, its band narrows, and a level trim per machine holds the loudness. A change glides. Prints and bounces bake in the amount in effect.
- **Sample** (the TAPE edit) takes the selected tracks after their strips, with their sends, with the master stages flat, through the record stage and without wobble or hiss, into a library sample of at most 30 s.
- **A jump on a moving tape** crossfades each track's tape audio from the old place to the new over one block, and the machine's noise and wobble carry on. A jump on a still tape starts everything afresh, so renders do not depend on it.
- **The machine** has three stages:
  - record stage: saturation and band limiting, baked into takes when they are printed or recorded;
  - transport: wow, flutter, and drift, live, applied by modulating the tape rate;
  - playback stage: high-frequency loss and noise, live.
- **Tape speed** runs from -2 to +2. Regions are read at the tape rate with interpolation. Clips are sequenced at the tape rate, and their engines are transposed by 12·log2(rate) semitones, so printed and unprinted material stay in tune with each other and wobble together. At a negative rate regions play backwards, and clips play their notes in reverse order: each note starts where it ends and is let go where it starts.

### Modules

Every module declares its pages and parameters in a `ModuleInfo` and is identified by a text id such as `nami.tide`. Parameter values are normalised 0..1 and stored per sound as 32 floats per module: `page * 8 + row * 4 + colour`, with row 0 the main row and row 1 the R2 row.

- **The modules built** (wave 12): instruments Tide (virtual analog), Halyard (plucked string), Drift (sampler), Beacon (four-operator FM), Arcade (chip and console voices), Silt (granular), Shingle (drum synth), and Flotsam (sample kit); effects Cove (tape echo), Grotto (reverb), Sluice (filter and drive), Swell (chorus and phaser), Barnacle (lo-fi), Breaker (drive and distortion, with a cabinet), Spindrift (pitch shift and shimmer), and Eddy (granular delay with a freeze); modulation sources Buoy (LFO), Gull (random values), Wake (envelope follower), and Tiller (a recorded stick gesture). The instrument list is every synth in that order, then the drum modules.
- Projects store module ids as text. A missing module loads as a silent stand-in that keeps the saved values.
- Modules never read buttons or draw. The host owns input, pop-ups, randomise, and saving.
- A drum module may name its pads (`padName`), which the drum rows in NOTES show.
- An instrument may take data beyond its parameters (`Instrument::setData`). The snapshot carries it ready-made, with every sample already looked up by name, so the audio thread never allocates, locks, or reads a file. Flotsam's sixteen pads are stored this way, as the sound's optional kit; its pad cells are kept by the host and edit the pad last hit. A modulation source takes data the same way (`Modulator::setData`): Tiller's gesture, the sound's optional `motion`.
- Random choices in an instrument come from a fixed hash, never a running generator: a grain of Silt's is chosen by its note's key, the eighth of a beat the note falls on, and the grain's number. Eddy's grains the same: by their line of the tape's grid when its clock is on, else counted from where the tape was started.
- **Samples** live in one library: the shipped ones, then the card's samples folder (a folder inside it is a kit), the shipped textures (reached by name, with no slot of Drift's), then whatever is sampled from the tape or recorded while the app runs. The library never frees audio while the app runs, so an instrument can play a new sample safely and a voice plays on through a delete. Limits: 30 s a sample; 128 MB and 1024 samples in all. A sound names its samples; one that is missing is silent and keeps its name, so it returns with the file. A sample can be renamed and deleted (to `<data>/trash/samples`) from the sample browser, and files copied to the card while the app runs are picked up. A rename is recorded in `<data>/samples/renamed.json`, so other tapes and patches that say the old name still find the sample; an old name stays reserved.
- **The microphone** (`platform/capture_*`) is its own stream and normal-priority thread feeding a ring buffer. On the Brick Pro it is opened once at start-up and stands by, its samples thrown away until the record panel or a take wants them, because opening it while something plays costs the output an underrun. The app never touches the mixer: gain is digital (`app/mic_input.h`), a sample take has its DC removed, and normalising is a choice.
- Each module has a scene in the UI layer, registered under the same id. A module without one gets a generic scene: four dials and a scope.
- Scenes read parameter values **after modulation**, and a small block of live state published by the audio thread (levels, a scope buffer, voice activity), so the picture shows what the sound is doing.

### Modulation

A modulation source is a module of kind Mod. Once per 64-frame block the host calls its `tick()` with the clock, the notes started since the last block, and the track's level before and after its effects; it returns one value, -1..1 or 0..1. A track has two, A and B. B is ticked first and may move A's own parameters; A cannot move B, so there is no loop. Each slot's saved state carries a depth per parameter for each source. The value sent to a module is its base plus each depth times its source's value, held to 0..1 once. The base is, the first that applies: where a hand recording a move holds it, a pattern step's lock, the clip's move, the sound's value. Selectors are never modulated. A move may drive a source's own parameters too, in place of that source's setting. A tempo-locked source follows the tape position. Scenes and the parameter band are given the modulated values.

### The performer

Strum, arpeggio, and slop run on the audio thread, between the play surface and the instrument, accurate to one block. Arpeggio steps fall on the tape's grid and are recorded there, so a recording made with the arpeggiator on holds the notes that were heard.

**The phrase looper** lives there too (`audio/performer_phrase.cpp`, `model/phrase.h`). Armed, it takes down the track's live notes from the first one on, in ticks, until a bar's rest, four bars, or 32 notes; the control thread makes a phrase of them, as steps of the scale from the first note, and it comes back to the audio thread in the snapshot. Each key held plays it from its own note, a chord from its root; it falls on the tape's grid as arpeggio steps do, and moves with the chord lane by scale degree. It and the arpeggio are never on together. A track keeps two takes (`Project::phrases`), beside the quick slots and for the same reason: no part of a sound or of the undo history.

**A track that plays the chord lane** (`PerformSettings::playLane`) does not go through the audio thread's performer. Its part is written out when a snapshot is made, as the notes of one clip over the whole tape (`model/lane_part.h`), with the performer's strum, arpeggio, slop, and voice leading, every random choice a hash of the place, in whole numbers. The renderer plays it as it plays clips, so jumps, loops, speed, print, bounce, and export need nothing of their own. It is silent where the track has a region: that audio has the chords in it already.

### Real-time rules

On the audio thread: no allocation, no locks, no file access, no logging. The UI thread owns the project. It sends the audio thread immutable snapshots and small messages through lock-free queues, and old snapshots travel back the same way to be freed. Live state for meters and scenes comes back through atomics.

**Overload warns and changes nothing.** The load figure in the status row is the longest callback of the last second or two. A callback that overruns its period, or an underrun, flashes the figure red for two seconds and is logged. Nothing that plays is thinned or dropped. The log says what led up to each late callback and each underrun ([docs/device-testing.md](docs/device-testing.md)).

Avoid per-sample `sin`, `tanh`, `pow`, and `log` calls; use tables or polynomial approximations from `src/dsp`.

## 6. The project model

- A project is a folder: `project.json` plus `takes/*.wav` (16-bit stereo, 48 kHz).
- The **arrangement** (clips, regions, loop, chord lane, tempo, key, machine) is an immutable tree. An edit builds a new arrangement that shares every unchanged track with the old one. Undo history is a list of arrangements, so undo and redo never recompute anything.
- **Sounds and mixer settings** sit beside the arrangement. Turning a knob changes them directly and adds no history step. Loading a patch, swapping a module, and choosing a bus's effect are history steps that store the state before and after. Switching quick slots and rolling a page are too, a run of either being one step (`setSoundInRun`). A history step can also carry mutes, which is how a bounce mutes its sources in one step.
- **Recording works like tape** (`recordTake` in `model/edit.cpp`). A take is its own clip and cuts away what it covers, which is only the bars that hold its notes: one clip per unbroken run of them. Within one recording, later loop passes add to the take's clips. A note that starts on a pattern is folded onto its steps, and a pattern is never cut. Regions under a take are left alone. **Overdub** is the other record mode: a note that starts on a clip is added to it, and only notes on empty tape make new clips. The mode is the player's setting, and Select + F1 records one take the other way.
- **A pattern** is a looping clip with a step count. Its locks are stored in the clip's automation lanes, held flat over whole steps, with a reserved value meaning "no lock here". A lock arrives on the block edge where its step's notes start. The step length is the loop divided by the count, so there is no field for it. A step's chance and ratchet live on its notes, and all the notes of a step share one roll. The roll is a fixed hash of the track and the tape position where that pass of the step falls (`stepRoll`), so the same tape renders the same audio live, offline, at any buffer size and thread count, and the TAPE room draws each pass as it will play.
- **A toy** is a clip with a toy in place of notes (`Clip::toy`, an immutable shared `Toy` in `model/toy.h`): its kind, its numbers, a seed, and vary. The clip's loop length is the length of a pass, and an offset says how far into a pass the clip begins, so a cut leaves every pass where it was. All its notes come from one pure function, `toyNotes` in `model/toy_clip.cpp`, of the toy, the clip, the chord lane, the key and scale, whether the track plays pads, and the pass's place on the tape. It uses whole numbers only (the rock pool is a fixed-point simulation in steps of 1/64 of a beat, from the start of each pass), so the notes are the same on every machine. A pass's roll is a fixed hash of the seed, and with vary of the pass's place on the tape as well. `makeSnapshot` swaps each toy for the ordinary clip it plays as, so the audio thread meets only notes; the result is kept by clip and by what it depends on (`audio/toy_play.cpp`), and the TAPE room draws the same one. Turning a toy into notes puts that clip on the tape. A toy takes no notes: recording in replace cuts it, and overdub turns it into notes first.
- **A clip that follows the chords** (wave 12, `Clip::follow`, `model/chord_follow.h`) keeps its notes as written and the chord they were written against (`Clip::written`, with the key of that moment, so a change of key carries through). Each note is mapped where the renderer turns it into an event, by the lane's chord at the note's written start: with the root, a chord note goes to its match, another note keeps its step of the key, and the whole shifts with the root; staying close, the chord's notes are led to the nearest places of the new chord as voices are, and the notes between go along. The mapping is integer tables made with the snapshot, so it is the same live, offline, and in every room that draws it. Drum clips are never mapped. A note recorded into a following clip is stored as the one that sounds there as it was played (`writeHeard`); where there is none it is marked `fixed` and plays as written.
- **A move** is an automation lane marked as a curve (`AutoLane::curve`, `model/automation.h`), for any slot of the sound: the instrument (its amp is one of its pages), the effects, and both modulation sources. Points are ticks of what the clip repeats, so it loops with the clip and on a pattern. It is linear between points; a selector's holds each value until the next. It names the module it was made for and sleeps while another is in the slot. The renderer reads it once a block, where the block ends, before the block's notes (`audio/clip_moves.cpp`), as it does locks.
- **File format numbers:** a tape is written with the lowest number that reads it safely. Format 1 is everything without patterns; newer optional fields are harmless for an older build to miss. A tape that holds a pattern is format 2, which older builds refuse, because they would misread its locks. A track's quick slots (wave 11, `quick` in its sound) keep format 1 as well: an older build skips them and plays the tape the same. The optional fields of waves 6 and 11 (a recorded stick gesture, the machine's character, the remembered arpeggio pattern, a sound's sample by name, a kit) keep format 1: an older build ignores them and shows the sample kit as a missing module. A pattern whose notes carry a chance or a ratchet makes the tape format 3 (wave 7), because an older build would roll and repeat them as an ordinary clip's; other step counts and lengths stay format 2. A move of a dial of the instrument or an effect on an ordinary clip needs no new number, since every build plays such lanes; one that an older build would play wrongly (on a pattern, of a selector or a modulation source, or asleep) makes the tape format 4 (wave 11). Format 5 (wave 12) is for what a build before it would play wrongly or not at all: a toy clip, which it would show as an empty clip; a clip that follows the chords when the lane really moves one of its notes; and a track that plays the chord lane, which it would leave silent. The lane itself, the kept list, a following clip that sounds as written, a track's phrases, and the other perform settings of wave 12 (they act on live playing alone) change no number. A recording of sound is an ordinary take and region and changes no number.
- **Markers** are part of the arrangement: positions in ticks, so they keep their bars through a tempo change.
- **A tape's name is its folder's name** under `<data>/tapes`. A deleted tape moves to `<data>/trash`; exports go to `<data>/exports`.
- Clips are positioned in ticks (960 per quarter note) and follow the tempo. Regions are positioned in frames and do not.
- A track's regions never overlap each other, and its clips never overlap each other. Placing one over another trims what was there. A clip and a region may share the same stretch of tape; both play.
- Takes are never modified after they are written. Tape edits (lift, drop, split, join) only change regions and clips. A take is deleted when no arrangement in the history refers to it and the project is saved.

## 7. The chord instrument

Three layers that work alone or together:

1. **Play:** the eight buttons are the chords of the key. The free thumb's stick bends the chord's quality in eight directions while held (flip major/minor, dominant 7, major or minor 7, 9, sus4, 6 or sus2, diminished, augmented), with alternative direction tables for extended and borrowed chords. In chord mode the shoulders stack extensions in any combination: L1 adds 6, R1 adds 7, L2 adds major 7, R2 adds 9. Stick clicks step the voicing down and up. Voice leading picks the closest inversion by default.
2. **Keep:** any sounding chord can be captured into the tape's progression list. The list is shown as "3 / 8" with the chord name.
3. **Shape:** each chord in the list appears on a clock face of twelve notes with four coloured hands, one per voice. Hold a colour and nudge that voice around the clock; passing twelve o'clock changes its octave. Duplicate makes the next chord start from this one.

**As built (wave 5):** layers 1 and 2. The stick directions are: up the key's own seventh, up-right 9, right dominant 7, down-right augmented, down flip major and minor, down-left diminished, left sus4, up-left 6 or sus2. Only the free thumb's stick bends: the right stick for the D-pad's chords, the left for the face buttons'. Holding Select turns the buttons into the list's controls (place, keep, replace, delete with a hold, latch, list mode). The alternative direction tables, the harp sweep, and rhythm patterns are not built yet.

**Wave 6:** the banner (chord name, its notes, the list) shows in full for a second after each change and then fades, so the scene shows; it stays while Select is held. The track's octave is a cell on the perform page.

**Wave 12, what reads the lane while playing:** on the keys surface the keys that are notes of the lane's chord at the playhead are filled, its root's with a bold edge, and the hint bar names the chord. It shows only; no key is moved (the perform page's marks cell turns it off). A synth track can play the lane, and a held phrase moves with it (section 5, "The performer").

Performance modes apply to whatever chord is sounding: strum, arpeggio, harp sweep, slop (small random timing), and rhythm patterns, which are user-editable. Latch holds the chord.

**Wave 12:** layer 3 and the lane. The clock face opens on a kept chord (Select + Up held) and on a lane chord (A on it in TAPE), over any room. The sticks turn the four lowest voices a semitone a push; a fifth voice is drawn pale and stays. The chord before stands behind the hands as rings. A nudged chord is named by the notes that sound (`chordShape` in `model/music.h`): the plainest reading wins, then the root it had, then the bass; what no chart name covers is listed in brackets. What follows the lane uses the same reading. The lane is filled by hand in TAPE, from the kept list or the key's seven chords, and by recording (record as: chords), each chord on its nearest beat and lasting until the next.

Chords are stored as degree + quality + extensions + voicing, plus any per-voice nudges, so a key change carries through. The chord lane on the tape is a sequence of these. The sequencer toys follow the lane (their notes are voices of its chords); a clip follows it only when its follow mode is on (section 6).

## 8. Visual language

- **Canvas:** near-black background. One dim body tone for structure, a pale neutral for line work, and the four control colours.
- **Colour means control.** Anything in a control colour is what that control changes: a label, a number, a handle, or a part of the scene. Nothing else uses those colours.
- **Line work:** monoline vector strokes with round caps, flat fills, and restrained shading (a soft gradient or glow where it helps depth). No textures or photographs.
- **Type:** Barlow (SIL Open Font License). Small capitals for labels; large, light numerals for values.
- **Scenes** are real-world metaphors that hide the DSP, with a loose seaside thread: waves, tides, lighthouses, boats, gulls. Each of the four colours drives one moving element. Scenes react to the signal; they do not idle.
- **Themes** are data: the four control colours plus background, body, and neutral.

| Role | Colour |
|---|---|
| Blue | `#5B8CFF` |
| Green | `#2EE6A6` |
| White | `#F2EFE6` |
| Orange | `#FF7A3D` |
| Background | `#0B0B0E` |
| Body (dim structure) | `#34324A` |
| Neutral line | `#B9B4D0` |

## 9. Code layout

```
src/core/       types, constants, lock-free queues, small utilities        (no dependencies)
src/dsp/        oscillators, filters, envelopes, delay lines, interpolation, tape stages
src/engines/    the module interface, the registry, and every engine and effect
src/model/      arrangement, sounds, edits, history, project files, take store
src/audio/      the renderer: transport, clip playback, tape deck, mixer, render threads, live state
src/gfx/        Canvas, a thin drawing interface over NanoVG
src/ui/         input mapping, rooms, widgets, scenes
src/app/        ties model, audio, and UI together; scripted and headless runs; the benchmark
src/platform/   SDL window, GL context, audio (SDL, ALSA), capture and input (SDL, evdev) backends, scripted runs
src/testcard/   the diagnostic test card program
src/gallery/    the scene gallery program
packaging/      the Brick Pro launcher, icon, and staging scripts
third_party/    vendored libraries with their licences
tests/          unit tests, golden renders, scripted scenarios
```

Dependencies point one way: `core` ← `dsp` ← `engines` ← `audio`; `core` ← `model` ← `audio`; `gfx` ← `ui`; `app` uses everything; only `platform` includes SDL or GL headers.

### Rules for all code

- C++17 that builds with **GCC 8.3** (the device toolchain) as well as GCC 13 and MinGW-w64. That rules out `<filesystem>`, `std::span`, floating-point `std::from_chars`, designated initialisers, and concepts.
- Namespace `nr`. No exceptions or RTTI in `core`, `dsp`, `engines`, or `audio`.
- LF line endings. Every source file starts with an SPDX line: `// SPDX-License-Identifier: GPL-3.0-or-later`.
- Third-party code keeps its own licence header and is listed in `third_party/README.md` with its source, version, and licence.
- Nothing derived from teenage engineering's firmware, artwork, or sample content goes into the tree.

## 10. Testing

- **Unit tests** for `dsp`, `model`, and `audio`, run on Linux in the build distro.
- **Golden renders:** each engine and effect renders a fixed phrase to audio, checked against stored statistics.
- **Scripted scenarios:** the app runs headless from a script of timed button and stick events, with virtual time. It writes screenshots and a WAV of what was heard. The same script format drives demos and regression tests.
- **The benchmark:** `namireel --bench TAPE|synthetic` renders through the live engine path with no window and no sound, paced like the real buffer, and reports callback times, per-track cost, and a hash of the output. It runs on the Brick Pro over SSH ([docs/device-testing.md](docs/device-testing.md)). With `--trace` it explains each stall afterwards: what every render thread was doing, and the interrupt counts of every processor.
- **On the device:** latency, underruns, frame rate, and feel. Results go in NOTES.md with dates.
