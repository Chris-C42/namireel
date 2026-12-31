# NamiReel controls (as built, wave 9)

Button names are the Brick Pro's: A is the right face button, B the bottom, X the top, Y the left. On the desktop, any game controller works by position; the keyboard map is at the end.

## The slider

| Position | Mode | Buttons | Sticks |
|---|---|---|---|
| Up | **PLAY** | Eight keys, chords, or pads for the focused track | Bend, modulation, and a temporary tone offset; on chords, the quality bend |
| Down | **EDIT** | Navigate and edit | The four parameters of the page |

- In EDIT, hold **L2** to borrow PLAY for as long as it is held. In SOUND the second row and depth mode stay in sight meanwhile.
- In PLAY, hold **R2** to borrow EDIT (main parameter row only). The thirds note layout and the chord surface use R2 for their own (a shift, a ninth) instead, and with Select held it shows the perform page's second row.
- In PLAY, **Select + L1 / R1** switches the focused synth track between keys and chords (see "PLAY: the chords").

## Always

| Control | Action |
|---|---|
| Start | Play / stop |
| F1 | Record on / off on the focused track, in the record mode: replace or overdub (see "Recording" under TAPE). What it records is the system sheet's **record as** row: notes, the track's sound, or the microphone (see "Recording sound"). With notes, what the sticks do to the sound is recorded too: see "Recording moves" |
| Select + F1 | Record one take in the other mode; stopping is the same as F1 |
| F2 | Undo. Select + F2: redo. The step's name flashes in the status strip. |
| Menu (hold) + D-pad | Go to a room: up SOUND, right TAPE, down MIX, left NOTES |
| Menu (hold) + a flick of either stick | The same four rooms by direction |
| Menu (hold) + L1 / R1 | Focus the previous / next track |
| Menu (tap) | Open or close the system sheet. A tap is a press let go within 0.3 s. |
| Select + Start (hold 1 s) | Leave the app (Brick Pro) |

**The compass** (the four rooms round a rose, the tracks along the bottom) shows once Menu has been held for 0.3 s. A press let go before that is a tap: the sheet. A hold that showed the compass is not a tap: let go without a direction, and nothing changes (wave 9). A direction pressed at once still picks its room without waiting for the compass.

A flick is one room per push: the stick acts when it passes 0.6 of its travel on its stronger axis and must come back under 0.3 before it acts again. A stick that was already pushed when Menu went down does nothing until it has been let go.

**The load figure.** When the sound engine is working hard, "LOAD 62%" shows at the right of the status strip: the longest the engine took over one buffer in the last second or two, against the time it had (it appears above 50% and brightens above 85%). If the engine ran out of time, or the sound output ran dry, the figure flashes red for two seconds. Nothing that plays is changed or dropped: printing or bouncing a track makes room.

### Where the sound goes

- **The speaker, or wired headphones:** the Brick's own output, 16 ms behind what is pressed. The volume keys work as everywhere.
- **Bluetooth headphones** connected in the Brick's own settings: the sound goes to them a second or so after the start, and the strip says "sound: bluetooth headset (a little late)". If they go away while NamiReel runs, the sound returns to the Brick's own output ("sound: the brick's own"); if the Brick connects them again, it follows them.
- Bluetooth is late by the radio link and by the headphones' own buffer, which NamiReel cannot shorten: good for listening, arranging, and mixing, not for playing in time.
- The microphone stays the Brick's own. `--audio-bluetooth off` in `args.txt` keeps the sound on the Brick.

## PLAY: the keys

On a synth the eight buttons are degrees of the tape's scale, the eighth being the octave. The system sheet's **note layout** says which button plays which degree:

| Layout | Down | Left | Up | Right | B | Y | X | A |
|---|---|---|---|---|---|---|---|---|
| clockwise (the default) | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 |
| alternating (the scale climbs thumb to thumb) | 1 | 3 | 5 | 7 | 2 | 4 | 6 | 8 |
| left to right | 2 | 1 | 3 | 4 | 6 | 5 | 7 | 8 |
| thirds (the chord layout) | 1 | 3 | 5 | 7 | 1 up | 3 up | 5 up | 7 up |

- **Thirds** puts the same stack of thirds on both clusters, the face buttons an octave above the D-pad, so any buttons held together make a chord. **Hold R2** to move every button up one degree (2, 4, 6, 8) for the notes struck while it is down; a note already sounding keeps its pitch. In this layout R2 does not borrow EDIT; flip the slider instead.
- The hint bar's two diamonds show the note on each button for the layout in use, and follow R2.

- **The lane's chord:** while the chord lane has a chord at the playhead, the caps of the keys that are notes of it are filled, its root's with a bold edge, and the hint bar names it ("Am on the lane"). They follow the tape as it plays. It only shows: every key still plays its own note. The perform page's **marks** cell turns it off for the track.
- L1 / R1: octave down / up (three each way).
- L2: sustain while held.
- Left stick, left/right: pitch bend, two semitones each way. Left stick up: modulation.
- Right stick: a temporary offset on the instrument's blue (left/right) and green (up/down) parameters. Letting go restores them. While F1 records notes the offset is recorded as a move, so the tape plays what was heard (see "Recording moves" under TAPE); while a move plays one of the two, the offset is laid on top of it.
- In the NOTES room with the tape stopped, the keys also write what they play at the cursor: see "PLAY, piano roll" below.
- **Select + L1 / R1**: the track plays chords instead (see "PLAY: the chords"). A short message says which surface is on. It is saved with the tape, per track, and is not an undo step.
- **Select held**: the track's patch slots on the eight buttons (see "Patch quick slots"), and the perform page in the parameter band (see "PLAY: the perform page"). **Select + L2** turns the arpeggio on and off. With an arpeggio on, the keys held are arpeggiated, in the order they were pressed for "as played"; a key added while it runs joins it without starting it again.

### Patch quick slots

Every track has eight quick slots, one behind each of the eight buttons, each holding a whole track sound. With the slider at PLAY (or L2 borrowing PLAY), in any room:

| Control | Action |
|---|---|
| Select + a button | The slot behind it, in play order: Down 1, Left 2, Up 3, Right 4, B 5, Y 6, X 7, A 8. **Filled:** its sound goes on the track, on the press. **Empty:** it keeps the track's sound. |
| Select + R2 + a button | The same on the chord surface, where Select alone has the progression list. |

- While Select is held the slots are listed over the foot of the scene, each with its button, its patch's name, and its instrument; the one the track has now wears a dot. The diamonds in the hint bar show the slots' numbers.
- **The PATCH page looks after them** (see PATCH): there a slot is replaced or emptied.
- **What a slot holds** is what a patch holds: the instrument, both effects, both sources with their depths, the octave, and the name. Whether the track plays keys or chords, and its strum and arpeggio, stay as they are. It is the sound itself, not a patch's name, so changing or deleting the patch later changes nothing.
- **Notes that sound** ring on when the slot has the same instrument, and take its settings. Another instrument replaces them: they end with a fade of a few milliseconds, held keys sound again when struck again, and a clip's notes from the next one on. A running arpeggio steps on in the new sound.
- **Undo:** a run of switches is one step, named after the last ("undo slot 2: paper boat"): F2 goes back to the sound before the first. A sound changed since it came out of its slot (a knob turned) is never lost: the next switch starts a step of its own. Pressing the slot again puts back the sound as it was kept. Filling, replacing, and emptying slots are not undo steps.
- The slots are saved with the tape, per track. A version of NamiReel before 0.9 opens such a tape and plays it the same, but has no slots and leaves them out when it saves.
- A switch is not recorded on the tape: a track plays all its clips with the sound it has now.

## PLAY: the pads

When the focused track's instrument is a drum module, the eight buttons are pads instead, whatever the note layout:

```
 D-pad:  down=1  left=2  up=3  right=4        face:  B=5  Y=6  X=7  A=8
```

- Pads 1 to 8 are MIDI notes 36 to 43. **R1** switches to the second bank, pads 9 to 16 (notes 44 to 51), and **L1** back. The hint bar shows the pad numbers and the bank.
- L2 and the sticks work as on the keys.
- In the NOTES room with the tape stopped, the pads enter hits at the cursor step by step, as the keys do on a synth track: see the NOTES sections below.
- A drum track always plays pads, whatever its surface says; Select + L1 / R1 there are the banks as ever, and it has no perform page. Select + a pad's button is a patch slot (see "Patch quick slots").
- On **Flotsam** (the sample kit), a pad hit in the SOUND room is the pad its pages show from then on ("the pad last hit"): see "SOUND: Flotsam".

## PLAY: the chords

On a synth track switched to chords (Select + L1 / R1), the eight buttons play the chords of the tape's key and scale: the seven degrees and the octave, always in this order, whatever the note layout.

```
 D-pad:  down=I  left=ii  up=iii  right=IV        face:  B=V  Y=vi  X=vii  A=I up an octave
```

In C major that is C, Dm, Em, F, G, Am, Bdim, C. The diamonds in the hint bar name each button's chord as it would sound now (with the bend and the shoulders held), written short: "maj" is "M" (CM7) and anything in brackets is left out. A band across the foot of the scene shows the sounding chord's full name in large type, with its bass when that is not its root ("F/C"), its notes on a three-octave keyboard (an arpeggio's step sounding now brighter than the rest), whether voice leading is on ("voice leading" or "fixed voicing"), and the progression list. The last chord stays there, dimmed, after it is let go.

**The band fades.** It shows in full for a second after each change of chord (a strike, a bend, an extension, a voicing or octave step, anything done on the Select layer) and after the surface is switched on, then fades out over a third of a second so the instrument's scene shows. While Select is held it stays in full, and for a second after Select is let go.

| Control | Action |
|---|---|
| A button | Play its chord while held |
| The free thumb's stick | Bend the chord's quality while held: the **right** stick for a D-pad chord, the **left** for a face-button chord |
| L1 / R1 / L2 / R2 (held) | Add a **6** / a **7** (minor seventh) / a **major 7** / a **9**, in any combination |
| L3 / R3 | Voicing a step down / up: the sounding chord, and the chords after it |
| L3 + R3 together | **Voicing lead or fixed**: voice leading off, and on again. The step the first click made is taken back, so nothing else changes. The status strip says "voicing: lead" or "voicing: fixed", and the band shows which. |
| START, F1, F2 | As ever |

The eight bend directions:

| Direction | Bend | In C major: on C, Dm, G, Bdim |
|---|---|---|
| Up | the key's own **7** | Cmaj7, Dm7, G7, Bm7b5 |
| Up-right | **9**: the key's 7 and a ninth | Cmaj9, Dm9, G9, Bm9b5 |
| Right | **dominant 7**: a major triad and a minor seventh, on any degree | C7, D7, G7, B7 |
| Down-right | **augmented** | Caug, Daug, Gaug, Baug |
| Down | **flip**: major becomes minor, minor or diminished becomes major | Cm, D, Gm, B |
| Down-left | **diminished** | Cdim, Ddim, Gdim, Bdim |
| Left | **sus4** | Csus4, Dsus4, Gsus4, Bsus4 |
| Up-left | **6** on a major chord, **sus2** on a minor or diminished one | C6, Dsus2, G6, Bsus2 |

- **A stick direction counts once it has held for 60 ms**, so a stick passing through on its way somewhere bends nothing. A button pressed while the stick is still moving waits for it to settle (60 ms at most). The stick counts from half its travel and lets go below about a third.
- **Bends and the shoulders also change a chord whose button is held**, as they change: only the notes that differ end or start. Not while Select is held.
- **Voice leading** (the default): each chord takes the inversion closest to the chord before it, searched about an octave either way of it. The first chord on a track is in root position. L3 / R3 move the sounding chord (or, with nothing sounding, the last one) a step down or up the voicing ladder, and the chords after it follow from there. With voicing set to "fixed" (L3 and R3 pressed together), every chord takes the voicing the clicks have set, root position at first.
- **Latch** (Select + Y): a chord sounds on after its button is let go, until the next chord. The same button again strikes it again. Latch off, or leaving PLAY, the room, or the track, lets it go.
- Pressing a second chord while the first is still held plays the second; letting go of the first then changes nothing.
- **What the keys surface had there:** the octave is Select + L3 / R3, or the perform page's orange cell (the "OCT" in the hint bar, shared with the keys); sustain is gone, latch does its work; R2 does not borrow EDIT (flip the slider instead). In EDIT, holding L2 to borrow PLAY plays chords, but L2 adds no major seventh there.
- In the NOTES room with the tape stopped, a chord's notes are written at the cursor as one step, as keys held together are. L2 there is the room's tie, and the left stick its rest, so neither the major seventh nor the left stick's bends are there.
- Chords go to the instrument through the performer, so a strum, slop, or an arpeggio set on the perform page applies to them (below).

### Select held: the second layer

While Select is held the diamonds say what the eight buttons do instead, and the parameter band shows the perform page.

| Control | Action |
|---|---|
| Select + Left / Right | The progression list's place, back / on (it stops at the ends) |
| Select + Down | Sound the chord at the place, while held |
| Select + Up (hold) | The **clock face** on the chord at the place (see "The clock face"): half a second, with a ring by the list |
| Select + Up (tap) | **List mode** on / off: every button plays the list's chord at the next place and steps on, round to the start at the end. It starts from the place showing. |
| Select + A | **Keep**: put the sounding chord, or the last one played, into the list after the place; the place moves to it |
| Select + X | **Replace** the chord at the place with the sounding (or last) one |
| Select + B (hold) | **Delete** the chord at the place: half a second, with a ring by the list. A tap deletes nothing and says so. |
| Select + Y | Latch on / off |
| Select + L3 / R3 | Octave down / up (three each way); also the perform page's orange cell |
| Select + L1 / R1 | Keys instead of chords |
| Select + L2 | The arpeggio on / off (see "PLAY: the perform page") |
| Select + R2 (held) | The perform page's second row; the eight buttons are the track's patch slots (see "Patch quick slots") |
| Select + F2 | Redo |

- **The progression list** is the tape's: saved with it, and keeping, replacing, and deleting are each one undo step ("keep Dm7", "replace with G", "delete F"). It shows as its place and length with the chord there, "3 / 8  Dm7", the chords either side ("< C", "G >"), and in list mode the next chord to play.
- **A kept chord is the chord as it sounded**: its degree, quality, extensions, voicing, and octave. A change of key carries it along (Dm7 in C becomes Em7 in D); a diatonic chord takes the new scale's own triad.
- **In list mode** each chord plays with the voicing it was kept with; a bend and the shoulders held still change it. The diamonds all name the chord the next press plays. With nothing in the list the buttons play the key's chords and a message says the list is empty.

### The clock face

One chord on a ring of the twelve notes, C at twelve o'clock, with a coloured hand for each of its four lowest voices. It opens on a chord of the kept list (chords in PLAY, **Select + Up** held) and on a chord of the chord lane (TAPE, **A** on it), over any room and in either position of the slider. The chord's name is that of the notes that sound, so a C whose G has been moved to A reads "Am/C".

| Control | Action |
|---|---|
| Left stick left/right, up/down; right stick left/right, up/down | Voice 1 (blue), 2 (green), 3 (white), 4 (orange) round the clock, a semitone a push; held, it goes on. Past twelve a voice is in the next octave |
| Y, X, B, A held + D-pad | The same voice (blue, green, white, orange): left / right a semitone, up / down an octave |
| Select + Y, X, B, A | That voice back to where the chord has it |
| D-pad left / right | The chord before / after in the list or on the lane |
| A (tap) | Hear it, on the focused track's sound (or the first synth track's when that plays pads) |
| Y (tap) | **Duplicate**: the next chord starts from this one, so a progression can be led by moving a voice or two. On the lane the copy goes on the empty ground after the chord |
| B (tap) | Done |
| Start, F1, F2, Menu | As ever. Another room closes the clock |

- The rings on the clock are the chord before it.
- A chord of three notes has no fourth voice. A fifth voice (a ninth, or two added notes) is a pale hand that stays where it is: there are four colours.
- One turn of one voice is one undo step. A cell wears the outline while its voice stands somewhere else than the chord has it.
- A chord shaped here keeps its shape wherever it is played: in list mode, through a voicing step (L3 / R3), on the lane, after a change of key.

## PLAY: the perform page

Hold **Select** in PLAY on a synth track (keys or chords) and the parameter band shows the track's perform settings; the sticks set them as on any page (rate for amounts, a step per push for choices). Hold **R2** as well for the second row. **Tap R2** (a press let go within 0.3 s, without moving a stick) for the second page, with the phrase and the chord lane, and again for the first; it opens on the first each time Select is held. They are saved with the tape, per track; like knobs, they are not undo steps.

**Select + L2** turns the arpeggio on and off, on either surface: on, it comes back with the pattern it last played ("up" the first time); off, it keeps that pattern for next time. The status strip says "arp up" or "arp off", and the hint bar's "L2 arp on/off" is lit while it is on. The L2 that turned it does nothing else until it is let go: no sustain on the keys, no major seventh on the chords. (In NOTES step entry L2 alone still ties.) The pattern to come back to is saved with the tape.

- What does nothing as things stand is drawn grey, though the sticks still set it: with the arpeggio off, its rate, octaves, and gate (the blue cell then reads "off" alone in colour); with it on, the strum and its speed, which it wins over.

| Colour | Main row (Select) | Second row (Select + R2) |
|---|---|---|
| Blue | **strum**: off, up (lowest first), down, up + down (each way in turn) | **arp**: off, up, down, up + down, random, as played |
| Green | **speed**: 4 to 120 ms between a strum's notes | **rate**: 1/4, 1/8, 1/8 t, 1/16, 1/16 t, 1/32 |
| White | **slop**: 0 to 100 % | **octaves**: 1 to 4 |
| Orange | **octave**: the track's, -3 to +3, a step a push | **gate**: 10 to 100 % of a step |

- **Octave** is the same octave L1 / R1 move on the keys and Select + L3 / R3 move on the chords (and a patch keeps). A chord sounding on, held or latched, moves with it. Voicing, lead or fixed, is L3 + R3 together on the chords (see "PLAY: the chords").

- **Strum** applies to a struck chord: its notes start one after another. Let go before it has finished and the rest never start. A chord changed by a bend or a shoulder while held changes at once, unstrummed. Single keys are not strummed.
- **The arpeggio** plays the held notes one at a time: a chord's, or the keys held. It wins over a strum. Its first note sounds at once; the steps after it follow the tempo. While the tape runs forwards they fall on the tape's grid at the rate (so they follow the tape's speed too), the first of them at least half a step after the press; stopped, they run at the tempo from the press. Up + down does not play the top and bottom twice; random never plays the same note twice running. Octaves repeat the pattern higher.
- **Recording with the arpeggio on** records the notes heard: every step after the first lands exactly on its grid line with its gate's length, so the clip plays back the same with the arpeggio off, and each note can be edited in the piano roll. (The first note is the player's, timed as any played note is.)
- **Slop** makes each note of a struck chord (strummed or not) and each arpeggio step up to 25 ms late and up to 20 % louder or softer, at the top of its range. Keys played without an arpeggio are left as played. It is the same every time the same thing is played.

**The second page** (Select held, a tap of R2):

| Colour | Main row | Second row (R2 held) |
|---|---|---|
| Blue | **phrase**: off, on, record (see "The phrase looper") | **take**: A or B, the last two phrases recorded |
| Green | **let go**: the phrase *stops* with its key, or *finishes* | **length**: as played, or 1, 2, 3, 4, 6, 8, 12, or 16 beats |
| White | **lane**: *plays*: the track plays the chord lane (see "A track that plays the lane") | **snap**: the grid the phrase's notes are pulled to: off, 1/8, 1/8 t, 1/16, 1/16 t, 1/32 |
| Orange | **marks**: whether the keys show the lane's chord | |

- The performer runs on the audio thread, so strums and steps land within 1.3 ms of where they belong whatever the screen is doing.

### The phrase looper

Record a short phrase once; after that each key plays the whole of it, starting from that key.

- **Recording:** step the **phrase** cell to **record** (with no phrase yet, one push from off), let Select go, and play. It begins with your first note, so there is no hurry and no count-in; the tape may run or stand still. It ends by itself when a whole bar has passed without a note, after four bars, or when its 32 notes are used up and let go. To end it sooner, step the cell back to **on**; stepping on to **off** throws it away. "phrase: listening" in the hint bar shows for as long as it listens. The status strip then says what it got: "phrase A: 1 bar, 3 notes".
- **Its length** is whole bars, as many as its notes reach into. The **length** cell gives it another without changing the phrase: a shorter one leaves out what lies past its end.
- **Playing:** the phrase's first note sounds on the key at once, and the others keep their distance from it in steps of the tape's scale, at the loudness they were played. They fall on the tape's grid, counted from the grid line nearest the press, pulled to **snap** (the phrase keeps its own timing: snap off plays it as you did). It goes round for as long as the key is held. Let go, it stops, or with **let go** on *finishes* it plays to its end.
- **Several keys** each play their own, from when each was pressed. **A chord** on the chord surface plays it once, from the chord's root. A phrase that begins with a chord stands on that chord's lowest note.
- **With chords on the lane**, the rest of the phrase moves when the lane's chord changes under a held key, by as many steps of the scale as the chord's root did, the shorter way.
- **Recording it with F1** gives the notes heard, each on its grid line, as with the arpeggio.
- **The phrase and the arpeggio are one at a time:** turning either on turns the other off. Slop applies to the phrase; strum does not.
- **Two takes** are kept with each track: a new phrase goes into the one not in use, so the one before is a step of the **take** cell away. Both are saved with the tape. They are not part of a patch and not undo steps.

### A track that plays the lane

With **lane** on *plays*, a synth track plays the chord lane while the tape runs: a backing track that follows whatever is on the lane.

- Each chord starts where it starts on the lane and is let go where it ends. The track's strum, arpeggio, slop, and octave apply, and with voicing on *lead* each chord takes the inversion closest to the one before; a chord that was given a voicing or nudges of its own keeps them. With strum on up + down, the chords take turns by their place on the lane.
- It plays as a clip would: at any tape speed and backwards, and in prints, bounces, and exports, the same every time. Starting the tape in the middle of a chord, that chord is not heard, as with a clip's long note; an arpeggio joins in at its next step.
- **Where the track has audio on the tape, the audio plays alone.** So a stretch that was printed, bounced, or recorded with the chords in it does not sound them twice.
- The chords are not notes on the tape: NOTES shows none. To have them as audio, bounce them to another track, or print a clip that lies over them.
- An earlier version of NamiReel does not open a tape with this on: it would leave the track silent.

## EDIT: parameter pages

Every page has up to four parameters: blue, green, white, orange.

| Colour | Stick | Fine-adjust button |
|---|---|---|
| Blue | Left stick, left/right | Y |
| Green | Left stick, up/down | X |
| White | Right stick, left/right | B |
| Orange | Right stick, up/down | A |

- Sticks are rate controls: push further to move faster, let go to hold the value.
- Hold a colour's button and press D-pad left/right for one step, up/down for ten. Not in TAPE or NOTES, where the face buttons are the room's own.
- Select + a colour's button resets that parameter (again not in TAPE or NOTES). In MIX, hold the button for 0.3 s or longer, since a short tap there is solo.
- The second row: in TAPE and MIX, **R2 held** shows and edits it. In SOUND, **R2 toggles** it (see below). When a page has two rows the parameter band wears a "1" and a "2" at its top right, the showing one filled, and the second row adds a bright line along the top of the band.
- L1 / R1: previous / next page.

## SOUND

Pages: the instrument's own pages (for Tide: ENGINE, AMP), then FX 1, then FX 2, then MOD A, then MOD B, then PATCH.

| Control | Action |
|---|---|
| R2 (tap) | Toggle the second row. It goes back to the main row when the page or the room changes. |
| D-pad left / right | Nudge the last-touched parameter one step |
| D-pad up / down | Nudge it ten steps |
| Y / X / B / A (tap) | Make that colour's parameter the last-touched one, without changing it |
| Select (hold) | After 0.4 s, the pick list: the modules that can go in the page's slot, the one in it marked, and the track's patch |
| Select + D-pad up / down | Change the module in the page's slot (one undo step); the pick list comes up at once |
| Select + D-pad left / right | Load the previous / next patch in the PATCH page's filter (one undo step, named after the patch) |
| Select + R1 | **Roll** the page: new values for its cells, both rows (see "Rolling a page") |
| Select + L1 | Back a roll |
| L3 (tap) | Depth mode for source A: the cells show and set how far A moves each parameter, until L3 is tapped again (see "Depths" below) |
| R3 (tap) | Depth mode for source B, the same way |
| L3 or R3 (hold) | Depth mode for that source while it is held, for a quick change with the other stick |

- **The pick list** runs upwards, the first choice at the bottom, so Up moves the highlight up. Pressing anything but the D-pad while Select is held (F2 for redo, a colour for reset, Start) keeps it away for the rest of the hold. It covers the scene only; the parameters and the hint bar stay.
- **Drift's SAMPLE** (and Flotsam's, below) steps through every sample in the library: the shipped ones, your own, the kits' files, and any made since the app started. It shows the sample's name (its file name without the folder or the ordering number), "empty" for a slot with no sample, or "missing" for a sample the sound names that is not on the device. While it is being changed, and for 1.2 s after, a list of the samples covers the scene with the highlighted sample's outline. Past the last sample the list has a **record** row: see "Recording a sample" below.
- **Choosing by ear (wave 7).** Moving the cell (stick, D-pad, fine adjust) moves the list's **highlight**; the sound keeps its own sample, which wears a dot in the list, until A chooses. Once the highlight has rested for 0.15 s it is **heard** through the track's own sampler, as it would sound if chosen (Drift's start, length, loop, tone, and envelope; on Flotsam, the shown pad's tune, level, and pan). While a sample is being chosen the list stays up.

| Control (while the list is up) | Action |
|---|---|
| A | **Use it**: the sound takes the highlighted sample (like a knob, no undo step). On the record row, open the record panel |
| X | Hear the highlighted sample again; while it plays, stop it |
| B | Back: the highlight goes to the sound's own sample, nothing changed |
| Y (tap) | Open the record panel at once, from anywhere in the list (its last row still does too). Held with the D-pad, Y is the blue cell's fine adjust as ever |

  Leaving the page, the track, or the room (or hitting another pad) lets the highlight go, as B does. While the list is not up, A, X, and B are the colour buttons as ever. Nothing is heard while recording.
- A Drift sound keeps its sample **by name**, so it plays the same sample when your own samples change the library's order. Sounds made before wave 6 name none and play their slot as they always did, until their sample is picked again.

### Rolling a page

On any page of SOUND but PATCH, **Select + R1** gives the page's cells new values, both rows. Press again for another roll; **Select + L1** goes back, one roll at a time, to the values before the first ("roll 3", "back to roll 2", "before the rolls").

- **What stays:** volume, velocity, tuning (tune, Arcade's slide), the sample, the play mode, glide, and the effects' hold. So a roll never jumps in level or key.
- **What moves, moves within limits**: a filter is not closed, an echo does not run away, an attack is seldom long, a wet effect stays part dry. A selector (Beacon's ratio and algorithm, a reverb's kind) changes on some rolls only, and Beacon's ratio only to those in tune with the note.
- **A knob turned between rolls** is remembered: going back returns to it.
- **Undo:** a run of rolls on a page is one undo step ("roll"); F2 puts back the sound before the first. Rolling another page starts another run, and the way back belongs to the last page rolled. Loading a patch, a slot, or a module, or undoing, ends it.
- Flotsam's pad and lo-fi pages have nothing to roll (they are one pad's), and depth mode has to be left first.

### Drift's SAMPLE page

After ENGINE and AMP. Every value at 0 is the sound as it was before this page existed.

| Colour | Parameter |
|---|---|
| Blue | **loop from**: with the loop on, the stretch plays once from its start, then loops from this far into it to its end, so a short sample holds as a long note. 0 loops the whole stretch, as before. In reverse, the same share from the stretch's end. |
| Green | **let go**: *loop* keeps looping through the amp's release, as before; *play out* leaves the loop when the key is let go and plays on to the end of the stretch. |
| White | **rate**: lo-fi, the sound held at a lower sample rate, off (48 kHz) down to 1 kHz |
| Orange | **bits**: lo-fi, off, 12, 10, 8, 6, 5, 4, 3, or 2 bits |

The picture is the same log: a blue lashing where the loop begins, the green rope knotted to it (or let go past the end), the outline in white steps for the rate, and orange bands for the bits.

### Flotsam, the sample kit

A drum module with sixteen pads, each playing a sample or a stretch of one. Pick it like any instrument (Select + up / down; it comes after Shingle). A new Flotsam starts with the first kit folder ("dry dock").

| Page | Blue | Green | White | Orange | Second row (R2) |
|---|---|---|---|---|---|
| **pad** | pad: which of the sixteen these pages show | sample: the pad's sample, from the whole library | start | end | tune (±24 semitones), level (-24..+6 dB), pan, reverse |
| **lo-fi** | rate (off .. 1 kHz) | bits (off, 12 .. 2) | decay (off: plays to the end of its stretch; 20 ms .. 4 s) | | |
| **kit** | kit: load a kit folder onto the pads (one undo step) | chop: off, 8, 16 | tone (low-pass on the kit) | volume | pitch (the whole kit, ±12 st), drive, choke |

- **The pad and lo-fi pages show one pad**: the one last hit in PLAY, or picked with the blue cell. Changing pads, and moving any of these values, is like turning a knob: no undo step. These cells cannot be modulated (depth mode shows "fixed") or locked in a pattern; the kit page's tone, volume, pitch, and drive can.
- The green **sample** cell chooses by ear, as Drift's SAMPLE does (above): it moves the list's highlight, which is heard on the shown pad, and A puts it on the pad.
- Coming to the pad page or the kit page looks at the samples folder again, so kit folders copied to the card while the app runs are in the kit list (see "Samples and kits on the card").
- **Chop** cuts the pad's sample into 8 or 16 even slices across pads 1 to 8 or 1 to 16, each at its default settings (one undo step, "chop 16"); the pads after them are kept. Afterwards **each slice's edges move on their own**: pick the pad and move start (white) and end (orange). Chopping again starts from the same sample. "off" only forgets that the pads were chopped (their names go back to the sample's).
- **Kit** steps through the kit folders; it shows the folder's name, "own" when the pads were filled by hand, or "chopped". While it moves, the list of kits covers the scene with the sixteen files each would put on the pads.
- Every pad plays once through its stretch, at the sample's own rate times its tune (note-offs are ignored, as on Shingle). A retriggered pad's old sound fades over 3 ms; with **choke** on, each hit fades every other pad over 8 ms (a chopped loop then plays one slice at a time). A stretch that starts inside the sample fades in over 0.5 ms, and every stretch fades out over its last 2 ms.
- **The picture:** a strand after the tide. Sixteen finds lie in two rows (pads 1 to 8 near, 9 to 16 further up the sand); each glows while its pad sounds, and a pad with no sample leaves a dent. The wash over the sand is the shape of the shown pad's sample, its stretch the lighter water between the white and orange stakes; the blue ring marks the shown pad. Row 2: a pole for its tune, a ring for its level, a pennant for its pan, an arrow for its direction. Lo-fi: the wash in steps (rate) and levels (bits), fading along the stretch (decay). Kit: the crate (kit), the cuts through the wash (chop), the sun (tone), the wash's height (volume); row 2 the tide's arrow (pitch), foam (drive), a line joining the finds (choke).

### Beacon, the FM synth

Four operators, each a sine at a set ratio of the note's pitch. An operator can push another's phase along (frequency modulation): the harder it pushes, the brighter and more metallic the sound. Pick it like any instrument (Select + up / down; it comes after Drift). Pages: ENGINE, AMP (as every synth's), TONE.

| Page | Blue | Green | White | Orange | Second row (R2) |
|---|---|---|---|---|---|
| **engine** | **ratio**: the free operators' pitch as a multiple of the note's, from a list: 0.5, 1, 1.41, 1.5, 2, 2.5, 3, 3.5, 4, 5, 6, 7, 8, 9, 11, 14. Whole numbers are in tune; 1.41, 2.5, and 3.5 ring like bells | **depth**: how hard the modulators push when nothing else does: the brightness a held note settles to | **strike**: how much brighter each note starts | **fade**: how long the strike takes to die away, 20 ms to 10 s (the same after the key is let go) | **algorithm** (below), **feedback** (one modulator feeds its own phase: from a sine towards a saw, then noise at the top), **detune** (the operators spread by up to about 20 cents, so the sound moves and beats), **blend** (the algorithm's second voice) |
| **tone** | **touch**: how much velocity brightens: soft notes darker, hard ones brighter (0: velocity does not change the brightness) | **taper**: how much less bright notes get above C3, so high notes do not scream; at full, the brightness halves every 0.8 octave | **swell**: how long the brightness takes to rise at the start of a note, 1 ms to 4 s (with strike: brass that blows in, a pad that opens) | **fine**: the free ratio moved up to 50 cents either way: a slow shimmer near the middle, clangour further out | |

The eight algorithms. Each is a whole recipe, so ratio and blend mean something on every one:

| Algorithm | What it is | Ratio moves | Blend brings in |
|---|---|---|---|
| **pair** | one modulator into one carrier: the classic two-operator sound | the modulators | the same pair an octave up |
| **twin** | two pairs, detuned against each other half as far again as the others spread: a chorus | both modulators | the second pair |
| **stack** | four in a chain, each pushing the next: brass, hard leads | all three modulators | the second operator, heard as well |
| **bass** | a 1:1 pair (feedback makes it a saw) with a bite on top that fades fast | the bite | a sine an octave below |
| **keys** | an electric piano: a 1:1 body, and a tine whose brightness fades three times as fast | the tine (14 is the classic) | the tine's level |
| **bell** | a pair at the ratio, its shimmer fading three times as fast, over a hum an octave down | the main pair's modulator | the hum |
| **glass** | one modulator into three carriers at 1, 2, and 3: glassy pads | the modulator | the upper two carriers |
| **organ** | four carriers at 0.5, 1, 2, and the ratio, as drawbars; depth lets the fourth growl into the first, and strike makes a key click | the fourth drawbar | the upper two drawbars |

- **High notes stay clean.** Each modulator is held back so its partials stay under about 16 kHz, and a carrier above about 16 kHz fades out: very high notes thin out instead of folding back into noise. With taper this is seldom reached.
- **The stick's modulation** (left stick up in PLAY) adds vibrato and up to 60 % more brightness.
- **Depths and locks.** Every continuous cell can be moved by the modulation sources (depth mode) and locked on a pattern step. Ratio and algorithm are selectors: depth mode shows "fixed", but a pattern step can lock them, so a pattern can change the ratio from step to step.
- **The picture:** a lighthouse on a headland at night. Engine: the lens in the lantern has a bull's-eye panel for each beam it throws, as many as the ratio rounded up, spaced 1/ratio of a turn apart, so a whole ratio spaces them evenly and a ratio between leaves a gap (blue); the beams reach as far as the sound is bright now, shortening as a note mellows, and turn while it sounds (green); a flare at the lamp as each note starts (white); the light's path on the water, as long as the fade and lit after each flare (orange). Row 2: signal flags on the mast beside it, a flag for each operator, a modulator hoisted above what it moves and a pennant for each carrier, each fluttering with its operator (blue); the beams break into glitter (green, feedback); the flare's double, two halos beating beside the lantern (white, detune); a lightship on the horizon whose light is the second voice (orange, blend). Tone: the surf at the foot of the rock throws spray as high as each note's velocity, times touch (blue); the tower narrows towards the top, and a window lit at the note's height glows less the higher it is (green, taper); the swell rolling in, a long face for a slow swell (white); the weathervane on the cap, turned either way (orange, fine). The near water is the waveform, and a star is lit for each sounding voice.

### Arcade, the chip synth

The voices of old game consoles, of no machine in particular: pulses, a stepped triangle and saw, noise from a shift register, a fast arpeggio, pitch slides, and a dial from clean to raw. Pick it like any instrument (it comes after Beacon). Pages: ENGINE, AMP (as every synth's), VIBRATO.

| Page | Blue | Green | White | Orange | Second row (R2) |
|---|---|---|---|---|---|
| **engine** | **wave**: pulse 12 (an eighth wide: thin and nasal), pulse 25, square, triangle, saw, noise (a hiss, pitched by the key), metal (a short loop of noise: a buzz an octave below the key) | **arp**: off (every note its own voice), up, down, bounce, played (in the order the keys went down) | **slide**: each note starts up to four octaves above (or below) the key and slides to it: lasers, drops, drums | **raw**: clean to raw (below) | **sweep** (a pulse's width swings between an eighth and a half, off to fast), **speed** (frames per arpeggio step: 1, 2, 3, 4, 6, 8), **slide time** (5 ms to 2 s), **detune** (a second oscillator up to 30 cents apart; not on the noises) |
| **vibrato** | **vibrato**: depth, up to a semitone | **delay**: how long a note is held before the vibrato comes in, 0 to 2 s | **rate**: 2 to 12 Hz | **frame**: the frame clock everything steps on, 60 or 50 Hz | |

- **Raw.** At clean the waves are band-limited and the volume moves smoothly. As raw rises, the band-limiting goes (high notes fold back and grit appears), the triangle and saw become staircases of sixteen levels, and the volume (the AMP page's envelope) moves in coarser steps held for longer, down to sixteen levels a frame at the top; a volume going up still goes up at once. From half way the slide and the vibrato move once a frame, as on the old machines, and the sweep jumps between the three widths instead of gliding; and from three quarters the output is held for two samples (24 kHz).
- **The arpeggio** makes one voice of every key held, stepping through them on the frame clock, so a chord on the chord surface comes out as one bright, fast-cycling note. Keys added while it runs join the pattern; it stops when the last key is let go. Off, chords play as chords. Turning it on or off lets go of whatever sounds. The AMP page's mode (poly, mono, legato) applies with the arpeggio off.
- **The stick's modulation** (left stick up in PLAY) adds a vibrato of its own, half a semitone at full.
- **Depths and locks.** Slide, raw, sweep, slide time, detune, vibrato, delay, and rate can be moved by the modulation sources and locked on pattern steps; wave, arp, speed, and frame are selectors (depth mode shows "fixed"), and a pattern step can lock them: a step can change the wave, or turn the arpeggio on.
- **The picture:** the amusement arcade at the end of the pier, at night, with the big wheel behind it. Engine: the game screen in the window draws one cycle of the sound (six for noise) in pixels (blue, wave), as fine as a line at clean and in coarse blocks at raw, its grid and frame showing how coarse (orange, raw); the bulbs round the sign, the arpeggio's notes as pips inside it with the sounding one large, and the lit bulbs chasing round a frame at a time (green, arp; with it off, a group lit for each sounding voice); a rocket over the pier at each note, falling for a slide down onto the key, rising for one up to it, its trail as long as the slide (white). Row 2: the pulse's width as a bar under the screen, with the widths it passes marked when it sweeps (blue); the chase's spacing in the same bulbs (green, speed); how long the rocket's trail hangs (white, slide time); a ghost of the picture beside it on the screen (orange, detune). Vibrato: the neon wave on the sign beside the door, as deep as the vibrato (blue), after a straight run as long as the delay (green); the big wheel, with as many cars as the vibrato is fast, turning while it sounds (white); the bulbs round the door, five a side at 50 Hz and six at 60 (orange). The screen brightens with the chip's volume, in its steps; the near water is the waveform; a car on the wheel lights for each sounding voice.

### Silt, the granular synth

One sample from the library played as a cloud of grains: short pieces, 10 ms to a second long, taken from one place in it, up to eight at once for each key. The key sets the pitch; where in the sample the grains come from is a control of its own. Pick it like any instrument (it comes after Arcade). Its sample is chosen, heard, kept by name, and recorded exactly as Drift's is (above). Pages: ENGINE, AMP (as every synth's), GRAINS.

| Page | Blue | Green | White | Orange | Second row (R2) |
|---|---|---|---|---|---|
| **engine** | **sample**: any in the library | **position**: where in it the grains come from | **size**: a grain's length, 10 ms to 1 s | **density**: how many sound at once, 0.25 to 8. Turning the size keeps it, so the cloud stays as thick | **tune** (-24 to +24 semitones), **scan** (moves the place by itself, -100 to +100 % of the sample's own speed; the centre is frozen; past an end it goes round), **scatter** (how far round the place grains fall, up to 2 s; off at the bottom), **spread** (stereo) |
| **grains** | **waver**: each grain's own detuning, up to 2 semitones | **reverse**: the share of grains read backwards | **shape**: the grain's window: flat, a bell (the centre), or a pluck | **tone**: a low-pass, 150 Hz to 20 kHz; off at the top | **interval** (some grains moved by -12, +12, both, +24, +7, +7 +12, +5 +12, or +12 +19), **share** (how many of them), **timing** (how uneven the time between grains is), **clock** (free, or a grain on every 1/4 to 1/32, triplets too) |

- **A note starts with its cloud already full**, so the AMP page's attack alone says how it comes in, however long the grains are. With the clock on it starts with one grain, on the note.
- **The clock** sets the time between grains, so density then does nothing; a size longer than the step overlaps the next (up to eight deep). Timing still pushes them off the grid; put it at 0 for a strict rhythm.
- **The same place on the tape makes the same cloud** every time, live, printed, or exported. The same note elsewhere makes another; on a still tape every note is another.
- **Even grains hum.** With timing at 0 and no scatter, grains of one frozen moment repeat at their own rate, which is heard as a tone or a beating. Timing or scatter smooths it.
- **The stick's modulation** (left stick up in PLAY) stirs: the grains fall wider and waver a little.
- **Depths and locks.** Everything but sample, tune, interval, and clock can be moved by the modulation sources; a pattern step can lock those too.
- **The picture:** the sea floor by lamplight. Engine: the floor's profile is the sample's outline (blue), a lamp on a line hangs over the place (green), the silt it stirs up is the grains, each over the place it is reading, as bright as it is loud, with a short streak the way it reads (white), and a shoal has a fish for each grain at once (orange). Row 2: the water's surface (blue, tune), an arrow from the lamp, or a ring when frozen (green, scan), two stakes in the floor (white, scatter), two strings of bubbles (orange, spread). Grains: the kelp waves (blue, waver), some of the shoal swims back (green, reverse), a shell has the window's outline (white, shape), light falls from above (orange, tone). Row 2: rungs of bubbles by the lamp (blue, interval), how many are filled (green, share), a row of pebbles (white, timing), a bell on the lamp's line (orange, clock).

### Breaker, the drive

Drive and distortion, from a warm overdrive to a hard fuzz, with a speaker cabinet's colour to blend in. Pick it like any effect (Select + up / down on FX 1 or FX 2; it comes after Barnacle, before Spindrift), or put it on a send bus or the master effect in MIX: the master's drive stage is Breaker in the master effect slot. One page, DRIVE.

| Colour | Main row | Second row (R2) |
|---|---|---|
| Blue | **drive**: how hard, from nearly clean to far past the knee; each kind has its own range | **kind**: *warm* (a soft, tube-like curve), *crunch* (a harder knee, an amp pushed), *fuzz* (hit much harder, so the wave turns square), *fold* (past full scale the wave folds back on itself, and folds again as drive rises: bright, vocal, synth-like) |
| Green | **tone**: a tilt after the drive, dark (highs down 12 dB) through flat (the middle) to bright (highs up 8 dB) | **tight**: 20 Hz to 1 kHz. The lows below it go round the drive untouched, so a bass or a kick keeps its weight and only its upper part is driven. At the bottom nearly everything is driven |
| White | **cabinet**: how much of a speaker cabinet's colour is blended in: a box thump, a presence peak, and a steep roll-off that takes the fizz away | **size**: the cabinet, from a small practice speaker (thin, boxy, dark above 3 kHz) to a big closed cabinet (full, open to 6 kHz) |
| Orange | **mix**: dry to wet (equal power); parallel drive keeps a drum's punch | **bias**: pushes the curve off centre, so it adds even harmonics (warmer, rounder); on fuzz it starves the quiet end of each note, which sputters and gates |

- **The level holds.** Turning drive up changes the tone, not the loudness: the driven part is brought back to the level it went in at, whatever the kind or drive (within about 2 dB on a steady tone, and on noise). Within a phrase a driven sound is squashed and its tails sustain, as a real drive's do, so a whole phrase can read a few decibels louder at the top of the range than at the bottom.
- **Clean highs.** The curve runs at twice the sample rate, so high notes driven hard do not grow a haze of out-of-tune tones; the cabinet takes off what is left.
- **No delay on the dry sound.** Mix at zero is the input exactly. The driven part arrives about 1.4 samples (30 microseconds) after it, too little to hear.
- **Depths and locks.** Drive, tone, cabinet, mix, tight, size, and bias can be moved by the modulation sources and locked on pattern steps; kind is a selector (depth mode shows "fixed"), and a pattern step can lock it: a step can turn fuzz on.
- **The picture:** a beach at the end of the day, a sea wall of concrete blocks on the right, and waves rolling in to break on it. Each wave is a cycle of the sound drawn through the drive's own curve: a round swell when clean, a steep wall of water with a flattened top as the drive bites, a square cliff for fuzz, a crest that dips and curls for fold; it leans forward and throws spray as it is squashed harder (blue). The sun, low and red on the horizon for dark, high with rays for bright (green); the sea wall, standing higher out of the water the more of the cabinet is in (white); a surfer, on the sand with the dry sound and out on the wave with the effect (orange). Row 2: the wave's shape is the kind (blue); a sandbar under the break, standing higher as tight rises (green); the wall's blocks, small for a small speaker and big for a big cabinet (white); a windsock on the wall, limp with no bias and standing out with full (orange). The waves roll in while sound comes in, taller the harder the drive is pushed; spray flies where they hit the wall; the ripple in the foreground is the output.

### Spindrift, the pitch and shimmer

Two pitch-shifted voices a set interval from the sound, detuned apart to thicken it, and a shimmer: a diffuse tail whose sound is shifted again each time round, so it climbs as it rings (or sinks, for an interval down). Pick it like any effect (it comes after Breaker), or put it on a send bus or the master. One page, SHIMMER.

| Colour | Main row | Second row (R2) |
|---|---|---|
| Blue | **interval**: -24, -12, -7, -5, 0, +3, +4, +5, +7, +12, +19, or +24 semitones (an octave up to start) | **decay**: how long the tail rings, 0.3 to 20 s |
| Green | **detune**: moves one voice up and the other down, up to 25 cents each: at unison a thick double, on an interval a wider harmony | **tone**: the tail, dark (its highs die fast) to bright (they ring on) |
| White | **shimmer**: the voices alone (0) through both to the tail alone (all the way up) | **rise**: how much of the tail is shifted and fed back into it: none leaves a plain wash of the voices' pitch, full keeps it climbing |
| Orange | **mix**: dry to wet (equal power) | **spread**: the two voices panned apart, and the tail from mono to wide stereo |

- **For a pad:** an octave up (or a fifth), shimmer most of the way up, a long decay, tone bright, rise half way or more. **For a lead:** a fifth or an octave, shimmer low, mix a third or so: a harmony. **Subtle:** unison, detune a quarter to a half, shimmer low, spread wide: a double.
- **Held notes stay in tune.** Each voice is read from a delay line by two taps that take turns; where one takes over, it is placed where it best matches what the other was playing, so a held note keeps its pitch (within a couple of cents) instead of wobbling at each splice.
- **The voices are late.** A shifted voice comes about 15 ms after the dry sound (the price of shifting pitch in real time); the dry sound itself is not delayed, and nothing is shifted to make up for it. With some dry in the mix it reads as a double a hair behind. Prints are taken before the effects, so they are not affected.
- **At unison** the climbing loop is off (it would only make the tail ring on its own notes); rise then does nothing.
- **Depths and locks.** Detune, shimmer, mix, decay, tone, rise, and spread can be moved by the modulation sources and locked on pattern steps; interval is a selector (depth mode shows "fixed"), and a pattern step can lock it, so a pattern can change the harmony step by step.
- **The picture:** a headland at dusk, someone on the cliff flying a kite, the sea below throwing up spindrift. Above the waves ride their echoes, the shifted voices: copies of the water's own line, as high above it as the interval (or sunk below it for an interval down), their waves as much shorter (or longer) (blue); the echo's twin, drawn apart as the detune grows (green); the spray climbing off the sea, as much as the shimmer gives the tail (white); the kite, lying on the cliff top with the dry sound and flying high with the effect (orange). Row 2: the mist bank on the horizon, taller for a longer decay (blue); glints in the spray, more as the tone brightens (green); how high and fast the spray climbs (white, rise); two marker posts at either side of the spray, further apart, and the echoes drawn apart left and right, as the spread widens (orange). The sea's line is the output; the echoes are drawn at the shifted pitch, as tall as the voices are loud; the spray is as thick as the tail is loud.

### Eddy, the granular delay

What went past a moment ago comes back in grains: short pieces, 20 to 500 ms long, read from the last 2.7 seconds. Left plain they add up to a clean echo; from there they can be moved in pitch, turned round, scattered, left out, put on the tape's grid, or held for good. Pick it like any effect (it comes last, after Spindrift), or put it on a send bus or the master. Two pages.

| Page | Blue | Green | White | Orange | Second row (R2) |
|---|---|---|---|---|---|
| **echo** | **time**: 30 ms to 2 s (while sync is free) | **feedback**: how much of what comes back goes round again, 0 to 100 % | **size**: a grain's length, 20 to 500 ms | **mix**: dry to wet (equal power) | **sync** (free, or the delay as a note: 1/16, 1/8 t, 1/8, 1/8 dotted, 1/4 t, 1/4, 1/4 dotted, 1/2), **tone** (a low-pass each pass goes through, 300 Hz to 20 kHz), **density** (how many grains sound at once, 0.5 to 8), **freeze** (off, on) |
| **grains** | **interval**: off, -12, -7, +7, +12, +-12, +7 +12, any (a fifth or an octave, up or down) | **share**: how many of the grains are moved | **reverse**: how many play backwards | **spread**: each grain to its own side | **clock** (free, or a grain on every 1/4 to 1/32, triplets too), **scatter** (how much further back than the delay a grain may reach, up to 0.5 s, and how uneven they come), **shape** (the grain's edges: 0 chopped, 100 smooth), **gaps** (the share of grains left out) |

- **Freeze** holds what is in the delay, at least half a second of it, and goes on playing grains of it for as long as it is on; it neither fades nor builds up, and nothing new goes in. Play over it: the dry sound carries on. Turn it off and the held sound rings out by the feedback. It is a parameter like any other, so a pattern step can lock it, a move can throw it (F1 while you turn it), and a quick slot can hold a sound with it on. With scatter and a size of 200 ms or more the held loop turns into a steady texture; with scatter at 0 it repeats as it was.
- **Each pass goes through the grains again**, so with an interval the repeats climb (or sink) further each time, by as many grains as the share says.
- **In time:** sync sets the delay and clock the grains, each by the tape's tempo and speed; while the tape plays, the clock's grains start on the tape's own grid. For chopped repeats set both, take size down to under the clock's step, and shape to 0; gaps then makes a rhythm of it, the same one at the same place on the tape every time. With the clock on, density does nothing.
- **A grain that is long and fast, or reversed, needs more behind it** than a short delay has: it then reads from further back, by whole delays when sync is on, so it stays in time.
- **A new time, tempo, or pitch** is heard from the next grain on: nothing bends and nothing clicks.
- **Depths and locks.** Everything but sync, freeze, interval, and clock can be moved by the modulation sources; a pattern step can lock those too.
- **The picture:** an eddy behind a rock in a tidal stream, seen from the bank. Echo: the rim, wider for a longer delay (blue); the current winding in, more turns for more feedback (green); leaves going round, one for each grain, as long as the grains (white); a paper boat, going by on the stream with the dry sound, caught in the eddy with the wet (orange). Row 2: mooring posts round the rim, more for a longer note (blue, sync); glitter on the water (green, tone); how many leaves (white, density); a frost star on the rock, and with freeze on, ice over the eddy, which stands still (orange). Grains: rings over the water or sunk in it, as far as the grains are moved (blue, interval), with leaves riding them (green, share); the arrows along the rim, some turned back (white, reverse); two rocks, further apart (orange, spread). Row 2: pebbles, as many as grains in a beat (blue, clock); foam outside the rim (green, scatter); the grain's outline on the bank (white, shape); a row of reeds, some bent away (orange, gaps). A leaf lifts off the water when its grain is moved up and sinks when it is moved down. The near bank's edge is the output.

### Recording a sample

On Drift's SAMPLE cell, or the pad page's sample cell, step past the last sample to the **record** row, and press A: the record panel opens over the scene, the microphone starts to listen, and its meter moves. While the panel is up, the parameter band is the panel's own four cells, moved by the sticks and the D-pad like any page's (Y or X, or a stick, touches a cell; the D-pad steps the last one touched; Select + a colour puts it back).

| Colour | Listening, waiting, recording | The take, before it is kept |
|---|---|---|
| Blue | **gain**: -12 to +36 dB, digital (the system's mixer is never touched); 1 dB a D-pad step | **in**: where the kept stretch starts; 10 ms a D-pad step, 100 ms up / down |
| Green | **threshold**: -60 to -6 dBFS, where a recording that starts on sound starts (grey while start is "at once") | |
| White | **start**: at once, or on sound | **out**: where the kept stretch ends |
| Orange | **normalise**: on (a kept recording is raised to -1 dBFS, by +36 dB at most) or off (kept as heard) | **normalise**, the same switch |

| Control | Listening | Waiting for sound | Recording | The take |
|---|---|---|---|---|
| A | Record, or with start "on sound", wait for sound | Record now | Stop: the take waits to be trimmed (at 30 s it stops by itself) | Hear it as it will be kept; again, stop |
| B | Close the panel | Stop waiting | Stop and let it go | Let it go |
| R1 | | | | **Keep**: the keyboard names it |
| L1 | | | | Let it go |

- **The meter** reads -60 to 0 dBFS after the gain. The part the gain adds is drawn in blue, and a thin bar under it shows what comes in before the gain. The top decibel is full scale: it lights red, with "clip", while the gain is clipping what comes in (it holds for a second). The threshold is the green line across it.
- **Start on sound.** A arms the panel ("waiting for sound"); the recording starts at the first sample, after the gain, that reaches the threshold, with the tenth of a second before it kept in front, so the attack is whole. A while waiting records at once (with that tenth of a second too).
- **The take.** When a recording stops, the panel shows its outline (scaled to its own loudest, so a quiet take shows too), with the stretch to keep between the blue **in** and the white **out** marks, its length, whether the gain clipped it anywhere, and what keeping it will do (in orange: "normalised: +18 db", or "kept as heard"). A plays the stretch through the engine exactly as it will be kept (trimmed, normalised or not), a playhead moving along it; it is heard on the focused track by itself, dry, the track's own sound standing aside meanwhile.
- **Keeping.** R1 brings up the keyboard with a made-up name (two seaside words). R1 there keeps it: the stretch is cut out (faded over 2 ms at an end that was trimmed, so a cut never clicks), normalised if the switch is on, written to `<data>/samples`, added to the library, and put on the sampler it was made for (Drift's sample, or the shown pad), as one undo step ("recording"). L1 on the keyboard goes back to the take. The making, writing, and reading back happen in the background: the frame that keeps it does not wait.
- Leaving the room, the slider, or another track while a take waits keeps it under the name offered, as leaving while naming does.
- Gain, threshold, start, and normalise are the player's, kept in `state.json`, not in the tape. Every take has its DC removed.
- The microphone's stream is opened once when the app starts and kept open, so opening the panel does not touch the sound card and the output carries on without a click. What it hears is thrown away unless the panel is up or a microphone take is running. (`--mic-standby 0` in `args.txt` opens it only when it is wanted, as before wave 7.) With no microphone the panel does not open, and the status strip says "no microphone". On the Brick Pro the microphone is the left capture channel (MIC1).

- **While a move plays a parameter** (see "Moves" under NOTES), its cell wears a band over how far the move goes and a ring where it is now, and the picture follows it. Turning the cell sets the sound's own value, heard again where no move plays; the status strip says so ("cutoff moves in the clip: f1 records over it").
- **The last-touched parameter** is the one a stick last moved, a colour button last pressed, or fine adjust last stepped. It wears a rounded outline round its whole box, in its own colour. Before anything on a page has been touched it is blue.
- **Swapping keeps settings.** The instrument list is every synth, then every drum module; an effect slot's list is "empty", then every effect; MOD A's and MOD B's are "empty", then every source. A module that comes back to a slot comes back as it was set when it left (its modulation depths too), per track and slot, including when it left or returned by undo or redo. This memory lasts while the tape stays open; it is not saved with the tape.

### MOD A and MOD B

The two pages after FX 2 hold the track's two modulation sources, A and B. Each can move any of the instrument's and the two effects' parameters, each by its own depth, and **B can also move A's own parameters** (its rate, shape, and so on). A cannot move B, so nothing goes round in a loop. Hold Select on either page for its pick list: empty, Buoy, Gull, Wake, Tiller. Choosing one is an undo step; its settings are knobs like any other.

| Source | Main row | Second row |
|---|---|---|
| **Buoy**, an LFO | rate (0.02 to 20 Hz), shape (sine, triangle, ramp up, ramp down, square), phase (0 to 360 degrees), fade (0 to 10 s) | sync, trigger, polarity, smooth (0 to 100 %) |
| **Gull**, random values | rate (0.05 to 30 steps a second), glide (0 to 100 % of a step), chance (that a step takes a new value), loop (off, or a pattern of 2 to 32 steps) | sync, trigger, polarity, seed (1 to 64) |
| **Wake**, an envelope follower | attack (0.5 to 500 ms), release (10 ms to 5 s), gain (-12 to +36 dB), floor (-72 to -12 dBFS: the level that reads as nothing) | listen (pre fx, post fx), hold (0 to 500 ms), polarity, mode (follow, gate) |
| **Tiller**, stick motion | length (1/4 to 8 bars), smooth (0 to 100 %), start (0 to 100 % of the loop), steps (off, or held at 2 to 32 steps a loop) | axis (up & down, left & right, reach), trigger (free, key, once), polarity, way (forward, backward, there & back) |

- **sync** is free, or a length from 8 bars down to 1/32 (with 1/4, 1/8, and 1/16 triplets; bars of 4/4). Synced, the rate cell shows the length instead of a rate. While the tape plays, a synced Buoy or Gull takes its place from the tape, so it does the same thing every time the tape passes the same place, through loops, locates, and prints. Stopped, it runs on at the tempo.
- **trigger** key: Buoy starts its cycle again at each note the track starts (live or from a clip; a chord is one start), and the fade starts again too; Gull takes a new value at each note instead of on a clock.
- **polarity**: bipolar swings both ways about the parameter's own value; unipolar pushes one way only (Wake's default: silence leaves the parameter where it is set).
- **Wake** reads the track's peak level, before its effects (the instrument and the tape) or after them, on a decibel scale from the floor to full scale. In gate mode it reads all or nothing: is the track above the floor.
- **smooth** (Buoy) rounds the shape's corners within the cycle and keeps its full height, at every rate, free or synced: at 100 % a square or a ramp becomes a triangle and a triangle nearly a sine. A sine has no corners and stays as it is. **glide** (Gull) arrives at each value by the end of its step, so it never shortens the swing either.
- **The picture** on each MOD page is the source's own scene, with the list of what that source moves beside it: each parameter with its depth and its slot (instrument, fx 1, fx 2, or, for B, source a). A list longer than the panel ends "and N more".
  - **Buoy:** a buoy riding a swell whose profile is the LFO's shape, drawn over the last cycles; the buoy stands at the output now. Blue the swell's line (rate: its wavelength), green the topmark (shape: ball, cone, can), white the moon (phase: how full), orange the sun (fade: it rises with the fade-in). Second row: blue the marker posts of the tempo grid (sync), green a bell under the topmark (key trigger), white the datum line the swell rides about (polarity), orange the oil slick that calms the water (smooth).
  - **Gull:** a gull whose height is the output, its recent flight trailing behind it. Blue its wingbeat (one beat a step), green the flight path (glide), white the gusts (chance), orange the jetty posts, one a step of the pattern (loop). Second row: blue the harbour clock (sync), green a fishing boat it follows (key trigger), white the datum line (polarity), orange the signal flag (seed).
  - **Wake:** a boat whose wake behind it is the output over the last few seconds. Blue the bow wave (attack), green how far back the wake lasts (release), white the size of the boat (gain), orange the floor mark on the tide gauge, where the level now also shows. Second row: blue the lighthouse beam (listening after the effects), green the anchor (hold), white the datum line (polarity), orange the boom across the water (gate mode).
  - **Tiller:** a small boat, seen from above, steered along the recorded course; it stands where the loop is now, its tiller over as far as the stick was. Blue the buoys, one a beat (length; one a bar for 8 bars), green the course (smooth), white a flag where the loop begins (start), orange the posts it is held at (steps). Second row: blue the compass (axis), green the bell (key and once), white the datum line (polarity), orange the chevrons (way). With nothing recorded the boat lies at its mooring.

### Tiller: recording a stick motion

On a MOD page that holds Tiller, L3 records a gesture of the left stick instead of setting depths.

| Control | Action |
|---|---|
| L3 (click) | Arm it: "push the left stick". Nothing is recorded yet, so there is time to start the tape |
| Left stick | The first push begins the recording. It runs for one loop (**length**, so set that first), is heard as it is made, and stops by itself |
| L3 while it records | Stop here. The part of the loop not reached keeps the gesture it had |
| L3 while armed | Give it up |
| F2 | The gesture there was before (a recording is one undo step) |

- **In time.** With the tape playing (and trigger on free) every moment is kept at the place in the loop where the tape was, so it does not matter when the first push comes. The loop is counted from the tape's start: 2 bars begin at bars 1, 3, 5. With the tape stopped, or trigger on key or once, the loop begins at the first push and runs at the tape's tempo.
- While it is armed or recording neither stick turns a cell; when it ends, the left one does not until it has been let go.
- Going to another page, track, room, or PLAY ends a recording there and keeps it, as L3 does. Recording puts **start** back to 0 and **way** to forward.
- **Afterwards** the length plays the same gesture faster or slower, and the axis can be changed: both of the stick's are always recorded. **Unipolar** gives how far the stick was from the middle, either way.
- The gesture is kept with the sound: in the tape and in a patch, and when another source is tried and Tiller comes back. A version before this one opens such a tape, shows the source as missing, and loses the gesture if it saves it.

### Depths

L3 is source A, R3 is source B.

| Control | Action |
|---|---|
| L3 (tap) | On an instrument or effect page: depth mode for A. The four cells become depths, how far A moves each parameter, -100 % to +100 %. Tap L3 again to leave. |
| R3 (tap) | The same for B. On MOD A it sets how far B moves A's own parameters. |
| R3 (tap) while A's depths show, or L3 while B's do | Switch to the other source |
| Either stick, while latched | Set the depths of its two colours |
| L3 held + right stick | A quick change of A's white and orange depths; letting go ends it |
| R3 held + left stick | The same for B's blue and green |
| D-pad | Step the last-touched depth by 1 % (left / right) or 10 % (up / down) |
| Colour (hold) + D-pad | Fine adjust of that colour's depth |
| Select + colour | That depth back to 0 |

- **Depth mode says so.** A banner across the foot of the scene names it ("DEPTH A" or "DEPTH B" in a solid tag), names the source and shows its output, and says how to leave ("tap l3: done") and how to switch ("r3: depth b"). On MOD A it adds "moving a". The hint bar says the same, and outside depth mode it offers "L3 depth a" and "R3 depth b" for each source the track has.
- A press shorter than 0.3 s with nothing else done is a tap. Holding a click instead is depth mode only while it is held. The stick under a held click rests: its two cells do not move while it is held, nor for a quarter of a second after it is let go.
- Depth mode belongs to the page it was latched on: another page ends it. On MOD A only R3 works (A cannot move itself); on MOD B neither does (nothing moves B), and the status strip says so.
- Selectors read "fixed": they have no depth. The underline still shows the value.
- Every block (1.3 ms) a modulated parameter is sent its own value plus each depth times its source's output, the sum held within its range. B is worked out first, then A with whatever B did to it. The scenes and dials show the result.
- **The marks:** every modulated parameter wears a soft band behind its underline over the range the two sources sweep it together, and a ring where it is now. Once the track has a source B, each source's own sweep is a firmer strip along the band: A's along its top edge, B's, paler, along its bottom edge. In depth mode the strip of the source being set is at full strength. Without a source in a slot (or with it switched off) its depths are kept but do nothing and show no mark.
- Setting a depth is like turning a knob: no undo step.

### PATCH

The last page of SOUND is the patch list. A patch is the whole track sound: the instrument with its settings, both effect slots, both modulation sources with their settings and depths (B's on A's parameters too), and the octave. It does not hold the track's level or pan.

| Control | Action |
|---|---|
| D-pad up / down, or the blue cell | Move the highlight |
| D-pad left / right, or the green cell | Filter: all, this instrument (shown by its name), mine, lo-fi, synth-pop, house, hip-hop (wraps round) |
| A | Load the highlighted patch onto the focused track (one undo step, named after the patch) |
| X | Keep the track's sound as a new patch in your folder |
| B (hold) | Delete the highlighted patch: held for half a second, with a ring filling in its row. Only your own. A tap deletes nothing and says so. |
| Select + X | Rename the highlighted patch on the keyboard (see "The keyboard" under the system sheet). Only your own. |
| Select (held) | The track's eight quick slots, in place of the patch's details |
| Select + D-pad up / down, or the white cell | Pick a slot |
| Select + A | Keep the track's sound in the slot. Over a filled one: held for half a second, with a ring; a tap says so |
| Select + B (hold) | Empty the slot: held for half a second, with a ring |
| L2 (hold) | Borrow PLAY: try the sound without leaving the page |
| Y + D-pad | Fine adjust of the highlight |
| Select + Y | Highlight back to the top |

- Loading names the track's sound after the patch. The list marks the track's patch with a dot and your own patches with a ring. The panel on the right shows the chain (instrument, effects, sources: "Buoy + Gull" for two), style, and octave.
- A patch made before modulation has no source and no depths, and loads exactly as it did; loading it onto a modulated track takes the modulation away, as it takes the effects. A patch with one source loads it as A, and empties B.
- New patches get two seaside words, numbered when taken ("reef wave", "reef wave 2"): the same words new tapes get. They live in `<data>/patches`, one JSON file each; the shipped ones are in the app's `assets/patches`. A style filter would hide a new patch, so after saving the list turns to "mine". Saving, deleting, and renaming are not undo steps.
- **Deleting:** the ring stops if the highlight moves, another button is pressed, or the page changes, and nothing is deleted. Shipped patches stay.
- **Renaming:** the keyboard opens on the patch's name. A name follows the rules for tapes: lower-case letters, digits, spaces, and hyphens, up to 24 characters, and it needs a letter or a digit. A name another patch has (yours or a shipped one; capitals do not count) is refused with a word in the status strip, and the keyboard stays up for another try. The file is renamed with the patch. Every track whose sound came from it takes the new name, so the list still marks it. Shipped patches keep their names.
- While the keyboard is up it has the D-pad, A, B, X, Y, R2, L1, and R1, and the sticks do nothing, so the list under it stays put; Start, F1, and F2 work as ever. Anything that leaves EDIT on this page (the slider, L2, Menu, another track or room) gives the rename up, as L1 does.
- A Drift patch names its sample, so it still finds it when your own samples shift the slot numbers; loaded, the sound names it too. A name the library does not have leaves the patch's slot number, as before.
- A Flotsam patch holds all sixteen pads, each with its sample by name and its settings. A pad whose sample is not on the device is silent and keeps the name.

## TAPE

The machine, a ruler with the bars and the markers, the chord lane, and the eight tracks under a fixed playhead. This is where a song is arranged: pieces of tape are selected, cut, lifted, copied, dropped, joined, printed, and bounced here. A **piece** is a clip (notes, drawn as an outline) or a region (audio, drawn solid). A clip with moves shows the widest of them as a faint line behind its notes.

| Parameter | Main row | Second row (R2 held) |
|---|---|---|
| Blue | Position (scrub) | Tempo |
| Green | Loop length, 1 to 32 bars | Loop start |
| White | Tape speed (catches on 1.00) | Zoom: 1, 2, 4, 8, 16, 32, or 64 bars across |
| Orange | Click level | Snap: the grid, or free |

**A hold guards whatever takes work off the tape.** Lifting, printing, bouncing, dropping over other pieces, and deleting a marker happen only after the button has been held for half a second; a ring fills at the playhead meanwhile, and letting go early calls it off. The tap of the same button does something harmless instead. In the hint bar a small ring between two words separates the tap from the hold: "copy (ring) lift".

| Control | Tap | Hold (half a second) |
|---|---|---|
| D-pad left / right | The playhead one grid step | |
| D-pad up / down | Focus the previous / next track. Up from track 1: the **chord lane** | |
| L1 / R1 | The playhead a bar back / on | |
| A | Loop on / off at this bar. With a selection: the selection becomes the loop | |
| B | **Copy** | **Lift**: copy, and take off the tape |
| X | **Split** at the playhead | **Print** the clip under the playhead to audio |
| Y | Copy | |
| Select (hold) + move | Stretch a selection | |
| Select (tap) | Let the selection go | |
| Select + Y | **Drop** what was copied or lifted, at the playhead | Drop **over** pieces that are in the way |
| Select + X | **Join** | **Bounce** the other tracks onto this one |
| Select + A | Drop a **marker** at the playhead | Delete the marker at the playhead |
| Select + B | **Sample** the selection: see "Sampling the tape" | |
| Select + L1 / R1 | The playhead to the previous / next marker | |
| L3 | The playhead to the **start of the tape** | |
| R3 | Tape **speed** back to 1.00 | |
| Select + L3 | **Loop length** back to 2 bars (an undo step, as the green stick's are) | |
| Select + R3 | The **click** off | |
| Select + R2 (held) + left stick | The **clips' settings**: follow the chords, and the chord they were written on (see "Clips that follow the chords") | |
| R2 (held) + A, on a toy | **Re-roll** the toy (see "Toys" under NOTES) | |
| R2 (held) + X, on a toy | **Vary** on or off | |
| R2 (held) + Y, on a toy | | Turn it **into notes** |

The three R2 edits act on the toy under the playhead, or on every toy in the selection at once; anywhere else the buttons do under R2 what they do without it. There is no erase: a lift that is never dropped is one. Every edit is one undo step (F2).

### What an edit applies to

- **With a selection:** the selection, on every track it covers.
- **With no selection:** the piece under the playhead on the focused track. That is the clip there, or the region where there is no clip. Right at a cut, the piece after the cut is the one meant.

### The selection

- Hold **Select** and move: the selection runs from where the playhead was when Select went down to where it is now, and from the track that was focused then to the one focused now. The D-pad and the blue stick stretch it. The shoulders do not: with Select held, L1 / R1 jump to the previous / next marker, and the selection starts again from there.
- Its edges fall on **the grid**, which follows the zoom: a bar from eight bars across, a beat at four, half a beat at two, a quarter of a beat at one. The D-pad's left and right move by the same step, and the hint bar names it. With **snap** set to "free" (R2 + orange) the edges are exactly where the playhead is, for cuts made by ear with the stick.
- Stretched over tracks only (Select + up / down), it takes the span of the piece under the playhead, or one grid step on empty tape.
- It stays when Select is let go, as a pale band with a bright edge, until Select is tapped or the selection is lifted. Moving the playhead or the focus does not change it.
- While there is a selection, F1 punches into it: see "Recording".

### Split, join, lift, copy, drop

- **Split** cuts the piece under the playhead in two at the playhead, clips to the tick and audio to the frame. With a selection it cuts at both of the selection's edges, on every track it covers, so the selection holds whole pieces.
  - A note that sounds across the cut stays in the left piece and ends at the cut. It does not start again on the right.
  - A looping clip goes on looping on both sides, in step.
  - Audio plays through a cut without a dip, reversed or not.
- **Join** closes a seam. With the playhead on a seam, that seam; inside a piece, the seam at its end, or failing that the one at its start. With a selection, every seam inside it (the selection's own edges stay cut).
  - Two clips that touch always join, but for toys: a toy joins only a piece it was cut from. A note the cut shortened stays short (undo brings it back).
  - Two pieces of audio join only when the second carries on the first: the same recording, with nothing missing between them. Otherwise: "two recordings: bounce to make one".
- **Copy** (Y, or a tap of B) takes the piece or the selection into the hand. The corner of the screen says how much is in hand. Nothing changes on the tape.
- **Lift** (B held) copies and takes it off the tape. A selection is cut out of whatever it crosses.
- **Drop** (Select + Y) lays what is in hand down at the playhead: its first track on the focused track, the others on the tracks below. The playhead moves to the end of what was dropped, so drops follow one another.
  - A drop replaces what it lands on over its whole length, but only like for like: notes replace notes, audio replaces audio. Notes dropped over audio leave the audio playing under them.
  - A tap drops only onto free tape. Where pieces are in the way it says so; hold to drop over them.
  - Tracks that would fall below track 8 are left out, and it says how many fitted.
- What is in hand is kept when another tape is opened, but only the notes: audio belongs to the tape it was recorded on.

### Print and bounce

- **Print** (X held) turns the clip under the playhead into audio, through the machine's record stage. The instrument's moves are in the audio; the effects' and the modulation sources' stay in a clip without notes over it, since those play live after a print. The clip's notes are gone from the tape afterwards (undo brings them back), which is why it wants the hold.
- **Bounce** (Select + X held) mixes what is heard in the selection on every other track into audio on the focused track. With no selection it takes the loop.
  - It is the other tracks as they are heard: their effects, levels, pans, mutes, solos, and sends. The master's own stages and the machine's wobble and hiss are left out, since the new audio plays back through them; the machine's record stage is applied, as for a print.
  - **The tracks it mixed are muted, not erased.** One undo takes the bounce away and lets them be heard again.
  - It never covers audio that is already on the focused track: lift that first, or focus an empty track.
- Both run in the background ("printing", "bouncing" in the status strip). Until the audio lands, the tape cannot be edited: every edit, undo, redo, recording, and the system sheet answer "printing: one moment". Playing, the transport, the playhead, rooms, the sound's parameters, and the mixer carry on.

### Sampling the tape

- **Select + B**, with a selection, renders what is heard in it on the tracks it covers into a new sample for Drift and Flotsam: those tracks after their levels, pans, and effects, with their sends, as a bounce takes them; the other tracks silent; through the machine's record stage, without the master's own stages and the machine's wobble and hiss (the sample is played through those later, once). Without a selection it says "select what to sample". Nothing on the tape changes, so it needs no hold and is no undo step.
- It renders in the background while the **keyboard** names it, offering two seaside words. **R1** keeps it under the name typed: it is written to `<data>/samples/<name>.wav` and is in both samplers' lists at once. A name another sample has, or had before it was renamed (tapes may still say it), is refused, and the keyboard stays. The writing happens in the background; the sample is in the lists a moment later. **L1** lets it go. Leaving the room (Menu, the slider) keeps it, under the name typed or the one offered.
- A silent stretch makes no sample ("nothing to sample: it was silent"). A sample is **30 seconds at most**: a longer selection gives its first 30 seconds, and says so. When the tracks are mono and centred the sample is mono, which takes half the memory.
- While the keyboard is up it has the D-pad, A, B, X, Y, L1, R1, and the sticks do nothing; Start, F1, and F2 work as ever.

### The chord lane

The row above the first track holds the song's chords, each over its stretch of tape. **Up** from track 1 reaches it, **Down** goes back; the focus stays on track 1 meanwhile (it is what F1, PLAY, and the clock's sound use). Chords there sound nothing by themselves: clips that follow them move with them (below).

| On the lane | Action |
|---|---|
| A, on empty lane | **Place** a chord at the playhead (on the grid): a bar long, or as far as the next chord. The outline shows which and where. The playhead goes on to its end, so presses follow one another, and the kept list goes down in its order |
| A, on a chord | The **clock face** on it |
| A, with a selection | Place the chord over the whole selection. Where chords are in the way: hold |
| Green (left stick up/down) | On a chord: change it, through the kept list. On empty lane: which chord A places next |
| White (right stick left/right) | The chord's length, a grid step a push. Growing takes ground from the chords after it |
| B, X, Y | Copy (tap) and lift (hold), split, copy: as on a track, for the chord under the playhead or the selection |
| Select + Y | Drop. Copied chords land on the lane wherever the cursor is |

- **Which chords.** The kept list of the chord surface; while nothing is kept, the seven chords of the key. A chord sounds for a moment as it is picked or placed.
- **A selection** may start on the lane or be stretched up to it (Select + Up from track 1): copy, lift, split, and drop then take the chords together with the tracks. On the lane alone it takes only chords.
- One turn of a stick is one undo step, and so is every edit.

### Clips that follow the chords

A clip can move with the chord lane, so one riff serves a whole song and a chord changed later takes every clip with it. Hold **Select** and **R2** together, in NOTES for the clip under the cursor, in TAPE for the clip under the playhead or for every clip the selection covers at once:

| Colour | Parameter |
|---|---|
| Blue (left stick left/right) | **Follow chords**: off; **with the root** (the whole clip shifts by the root's smallest movement, and its shape is kept: bass lines, riffs); **stay close** (each chord note goes to the nearest place the new chord has for it, no two to the same: C E G is C F A over F and C E A over Am: parts, arpeggios) |
| Green (left stick up/down) | **Written on**: the chord the notes were written over. When following is switched on it is the lane's chord at the clip's start, or the key's first chord where the lane is empty; change it when the riff was meant over another |

- **What a note becomes.** With the root, a note of the written chord becomes the same member of the sounding chord: root to root, third to third (a suspended chord's second or fourth stands for its third), fifth to fifth, seventh to seventh, or the nearest chord note when the new chord has no such member. Any other note keeps its step of the key, counted from the chord's root; where a borrowed chord alters that step (the F sharp of D7 in C major) the altered one is played. A note outside the key keeps its distance from the nearest step. Staying close, the notes between the chord's go along with the chord note below them, so a run stays a run.
- **The chord at a note's start decides**; a note held across a change goes on sounding. A note up to 25 ms (at 120 BPM) before a change already takes the coming chord. A pattern or a looping clip is moved pass by pass, by where each falls. Where the lane is empty the clip plays as written. A change of key moves following clips as a change of chord does.
- Clips on drum tracks never follow. Moves and step locks are not touched.
- **NOTES** shows the lane's chords over the roll, the notes as written, and a thin line where each one sounds when a chord moves it (on a pattern, for the pass that is playing). The caption says "follows close from C". Notes placed with A and written by step entry are heard as they will play. **TAPE** draws a following clip as it plays.
- **Recording onto a following clip** keeps what was heard: a note overdubbed, folded into a pattern, or written by step entry is stored as the note that sounds there as it was played. For the few pitches no written note leads to, the note is stored as played and stands still ("fixed") while the rest follow. A take that replaces the clip follows nothing.
- **Joining** two clips that follow in different ways writes both out as they sound; the one clip follows nothing. A print and a bounce hold what is heard.

### Markers

- **Select + A** drops a marker at the playhead: a small flag on the ruler with a line down the tracks. They are numbered in tape order and saved with the tape.
- **Select + L1 / R1** jump to the previous / next marker. Before the first marker lies the start of the tape.
- **Select + A held** on a marker deletes it.
- Markers keep their bars when the tempo changes.

### Scrubbing, zoom, loop

- **Scrubbing.** With the tape stopped, the blue stick pulls it across the head and what passes is heard, regions and clips, at the speed and in the direction of travel; a centred stick is silence. A full push moves half of what the lanes show each second, so the speed follows the zoom: zoom in for fine work. Up to four times the tape's speed everything keeps its true pitch; faster, the tape fades and clips fall silent, so winding is quiet. Scrubbing never wraps at the loop, never clicks, and stops at the tape's ends. With the tape running, the stick drags the playhead through it instead: the playhead follows the stick, and the tape plays on from wherever it is dragged to, a short stretch at a time (about twelve a second), joined without clicks, so the place can be found by ear.
- D-pad and shoulder moves are silent.
- **Zoom** is the view, not the tape: no undo step, and it is remembered between sessions, as snap is. The ruler thins out its bar lines and goes from sixteenth ticks to beats to bars as it zooms out; close up it numbers the beats.
- **The loop** set from a selection can be any length; the green cell then shows what it is ("3 bars", "2.5 bars").
- **Tape speed** catches on 1.00 as the stick passes it.

### Recording

F1 starts (and starts the tape if it is stopped). Play in PLAY, or hold L2 in EDIT. F1 again or Start stops. With the loop on, each pass is laid down at the loop's end and plays back on the next pass.

**Recording works like tape.** A take is a clip of its own, over the bars that hold its notes (a note held across a bar line counts for both bars), one clip for each unbroken run of them. It cuts away whatever clips were there, and only there: a clip it covers in part keeps its notes outside the cut, and the bars in which nothing was played are left exactly as they were, with the loop on or off.

- **Within one recording** (from F1 until it stops), the loop's passes layer: a later pass adds its notes to the take's clip, and takes in the bars it newly plays, cutting what was there only then. Take clips that come to touch become one.
- **Over a pattern**, what is played folds onto its steps, as in the NOTES room, and the pattern is never cut. A take that lands partly on a pattern folds those notes and goes round it with the rest.
- **Over a toy** a take cuts as over any clip, and the pieces left play on as they did.
- **Audio is left alone:** a take over a printed region leaves the region playing under it.
- A recording in which nothing was played changes nothing. Every pass laid down is one undo step, "record".

**The record mode: replace or overdub.** What is described above is **replace**, the default. In **overdub** what is played is added into the clips already there, and nothing is cut:

- A note that starts on a clip goes into that clip, as a note placed in the NOTES room does (one of the same pitch at the same place is replaced). On a clip that loops, it lands where it was heard in the loop.
- A note held past a clip's end makes the clip grow to the end of the bar the note ends in, but never over the next clip: there the clip stops, and so does the note. Notes played later in the grown part go into the clip too.
- A toy that is played over becomes the notes it was making, and what was played goes in with them.
- A note on empty tape makes a take clip, as replace does, over the bars that hold its notes, but only over the empty tape there: it goes round every clip, and a note held into one stops at it.
- Patterns fold, loop passes layer, a punch limits it all to the selection (a clip does not grow past it), and audio is left alone, as in replace.

The mode is the **record** row of the system sheet (the player's, kept between sessions). **Select + F1** starts a take in the other mode, for that take only; the next F1 records as set. While Select is held the hint bar's F1 says which ("replace" or "overdub"). In TAPE with a selection, Select + F1 punches into it in the other mode. A take's mode is fixed when it starts: changing the row meanwhile does not change it.

#### Recording moves

While F1 records notes, **anything a hand does to the track's sound is recorded as a move**: a curve for that parameter, kept in the clip (see "Moves" under NOTES for changing it afterwards).

| Where | What to do |
|---|---|
| SOUND, slider at EDIT | Move any cell of the instrument, the effects, or MOD A and B with its stick (the D-pad and fine adjust work too) |
| SOUND or any room at PLAY | The right stick's tone offset, while playing |
| NOTES with the moves showing | The right stick, up and down, on the parameter in the strip |

- What the hand does is heard at once, and the next pass of the loop plays it. The cell wears a **red dot** while the hand has it, and the status strip says "rec move: cutoff".
- **In replace**, the pass is the hand's from the first touch: let go, and the parameter stays where it was left until the loop comes round (or recording stops). **In overdub** only the moment it moves is replaced: a quarter of a second after the hand is still, the move that was there is back. The tone offset springs back by itself in both.
- What is not touched in a pass keeps the move it had, and the notes stay as they are. Several parameters may be moved in one pass, and each pass, notes and moves together, is one undo step.
- **The sound's own settings do not change** while F1 records: the move is in the clip, and the sound is as it was wherever no move plays. (With F1 off, or with **record as** on track sound or microphone, a cell is a knob as ever. A stick still pushed when F1 stops does nothing more until it is let go.)
- A parameter moved during a count-in or a pre-roll starts the take where it was put.
- Where there is no clip, one is made over the bars of the move. It may hold no notes at all: over a printed region it moves the effects.
- On a clip that loops, and on a pattern, a move lands in the loop where it was heard; of a long one, the last pass stays.
- In replace, recording **notes** over a clip cuts away what the bars held, moves included, as tape does; the moves made in the same recording stay. Overdub keeps everything.
- A move is placed like a note, earlier by the output's delay and the reaction time, and thinned to the few points that make its shape.

**The record light** wears a small plus at its upper right whenever a take would be an overdub, or is one: beside the stop or play mark in the setting's mode, and in red beside the red light while an overdub is recording. In replace there is no plus. The F1 hint says "overdub" (or "punch over") instead of "rec" (or "punch").

The recording options in the system sheet:

- **count-in** (off, 1 bar, 2 bars) and **count-in style** (click, pre-roll). They apply when F1 starts a stopped tape; F1 while the tape is already running punches in at once. Notes played during the count are heard and not recorded. F1 or Start during the count calls it off.
  - **click:** the bars are clicked at the tempo with the tape standing still, each bar's first click higher. Then the tape starts and recording begins on the downbeat.
  - **pre-roll:** the tape goes back by the bars and plays up to the record point, clicking as a count does, and recording begins at the point. A note struck up to a thirty-second note early is taken as meant for the point and starts there. Called off, the tape goes back to the point. Where the tape has no room before the point (within a bar or two of its start), the click style is used for that take.
- **rec quantize** (off, 1/32, 1/16, 1/16 triplet, 1/8, 1/8 triplet): note starts are pulled to the grid as each pass is merged; lengths stay as played.
  - **quantize swing** (0 to 75 %): every second grid line of a bar comes late by this share of a grid step. 33 % on eighths is a triplet shuffle.
  - **quantize strength** (0 to 100 %): how far a note is pulled towards its line. At 100 % it lands on it.
  - Swing and strength are also what X uses in the NOTES room.
- **rec click** (on, off): the click is heard while recording even when the click level is "off"; with a click level set, that level is used. A count-in or a pre-roll always clicks.
- **record** (replace, overdub): what a take does to the clips it lands on (above).
- **record as** (notes, track sound, microphone): what F1 records. See "Recording sound" below.

**Punch in and out.** In the TAPE room, with a selection, F1 records only inside the selection, on the focused track (the hint bar says "punch"). From any other room F1 records as usual.

- From a stopped tape the count-in or the pre-roll leads up to the selection's start, as it leads up to any record point. With the count-in off, a playhead standing before the selection plays up to it from where it is; one inside or after it goes to the selection's start.
- While the tape runs, recording waits for the selection (or begins at once inside it). Past the selection it does not start.
- At the selection's end recording stops by itself ("punch out") and the tape plays on. A note still held there ends there.
- The take covers only the bars that hold its notes, as every recording does, and never reaches outside the selection: a bar the selection covers in part is cut only where they overlap.
- With the loop on, the tape goes round as usual and only the notes inside the selection are kept.
- F1 or Start during the lead-in calls it off, with the playhead at the selection's start.

### Recording sound: the track's playing, or the microphone

The system sheet's **record as** row says what F1 records: **notes** (everything above, the default), **track sound**, **microphone**, or **chords** (see "Recording chords"). Track sound and microphone record audio straight onto the tape, like a four-track: a take, laid as a region on the focused track, in time with the tape. The row is the player's, kept between sessions, and cannot be changed while a recording runs.

F1, Select + F1, Start, the count-in, the pre-roll, the punch, and the loop work as they do for notes. The status strip says "recording the track's sound" or "recording the microphone", then counts the take at its right ("sound 0:12", "mic 1:05"), and says "take: 12.3 s" when the take is on the tape.

| Record as | What goes onto the tape |
|---|---|
| track sound | Everything the focused track's instrument makes while the recording runs: what is played (keys, chords, pads, the arpeggio, bends, parameters turned meanwhile) and what the track's clips play. It is taken where a print is taken: before the track's effects, level, pan, and sends. On playback the take runs through them as the playing did, so it sounds as it sounded and the effects can still be changed. |
| microphone | The microphone, mono, with the record panel's gain (see "Recording a sample"). The panel's threshold, start on sound, and normalise are for samples and do nothing here. A take that reached full scale says "take: 12.3 s, clipped". |

- **Where a take lands.** A take of the track's sound lies exactly where it sounded. A microphone take is moved back by the time the sound took to get out of the speaker and in through the microphone, so that it lies where it was performed against what was heard.
- **The microphone hears the speaker.** With the speaker on, the tape and the click are in the take. Headphones keep them out.
- **The machine.** A take goes through the tape machine's record stage as a print does, and is written at the tape's speed: recorded at half speed, it plays back at half speed as it sounded.
- **A take is one undo step** ("record"): F2 takes it off the tape and brings back what it covered. Select + F2 puts it back.

**Replace and overdub** (the **record** row, or Select + F1 for one take the other way):

- **Replace:** the take cuts away the audio it covers on that track, as a region dropped over others does. A take of the track's sound also cuts away the clips it covers: what they played is in the take, and would otherwise sound twice. A microphone take leaves the clips playing.
- **Overdub:** the audio the take covers is kept and heard with the new: it is mixed into the new take, sample for sample, and the track still holds one piece at any point. Undo brings the earlier audio back as it was (the earlier takes are never changed). A take of the track's sound cuts the clips it covers in overdub too, for the same reason as in replace.
- Other tracks are never touched.

**Count-in and pre-roll** apply when F1 starts a stopped tape, as for notes. With the click style the tape stands still while the bars are counted; with pre-roll it plays up to the point. Either way the take begins exactly at the point: what sounds before it is heard and not recorded, and a note or a voice already sounding at the point is in the take from the point on. Nothing is pulled to the point, as an early note is.

**Punch.** In the TAPE room with a selection, the take is laid exactly over the selection, to the sample, whatever was played before or after it. Recording stops by itself at the selection's end ("punch out") and the tape plays on. A region's edges are faded over 2 ms on playback, so a punch does not click.

**The loop.** With the loop on, the recording goes round with the tape and every pass is laid down as a take of its own, which is heard from the loop's first sample on the next pass. Within one recording the passes stack, in replace as in overdub: each pass carries the passes before it, as the passes of notes layer. What was on the track before the recording began is cut away (replace) or carried too (overdub). Each pass is one undo step, so F2 peels them off one at a time. Stopping in the middle of a pass lays down what was played of it and leaves the rest of the loop as the pass before left it. With a selection as well, only the part of each pass inside the selection is recorded.

**Limits.**

- A take is held in memory: 11.5 MB a minute. A recording may run to the end of the tape, or as long as the memory the system can spare allows with 96 MB kept free; at that length it stops by itself ("the take is full"), what was recorded is laid down, and the tape plays on. With less than five seconds' room it does not start ("not enough memory to record").
- A take shorter than a twentieth of a second is not laid down ("nothing recorded").
- The microphone serves one thing at a time: with the record panel open F1 says "the record panel has the microphone", and while a microphone take runs the panel says "the tape has the microphone". Without a microphone: "no microphone", and nothing starts.
- A print or a bounce is refused while a recording runs, and the tape does not save itself until the take is down.

### Recording chords

**Record as: chords** sends the chord surface's chords to the chord lane instead of their notes to the track. The focused track must play chords (Select + L1 / R1 in PLAY); on another F1 only says so. Everything F1 does otherwise (the count-in, the pre-roll, the loop, a punch into TAPE's selection, Select + F1 for the other mode) works as it does for notes.

- **Each chord starts on the beat nearest to where it was struck** and lasts until the next one. The last lasts to the bar line nearest to the stop, or to the end of the loop. The lane is harmony: a chord pushed a little ahead of the bar is still the bar's.
- A chord **bent or added to while it is held** (the stick, a shoulder) counts as a new chord from its beat once it has lasted an eighth of a second; the moment in which a stick is let go before its button leaves nothing. A chord already sounding when the recording begins, latched for instance, is its first.
- **Replace:** from its first chord on, the take is what the lane holds. **Overdub:** each chord gives way to the next one that is there already, and nothing after it is lost. Later passes of a loop layer into the first in either mode.
- The notes are not recorded, and neither are moves. The whole recording is one undo step, "record chords", however many times the loop went round.

## MIX

The pages follow the signal, in six sections. L1 / R1 turn the page; **D-pad up / down jump to the previous / next section**.

| Section | Page | Blue | Green | White | Orange | Second row (R2 held) |
|---|---|---|---|---|---|---|
| levels | 1-4, 5-8 | level of the four tracks | | | | their pans |
| sends | sends 1-4, sends 5-8 | send A of the four tracks | | | | their send B |
| send a | send a | the bus effect's own parameters, as in SOUND | | | | its second row |
| send b | send b | the same | | | | |
| master fx | master fx | the same | | | | |
| master | eq | low shelf | mid gain | mid frequency | high shelf | |
| | comp | threshold | ratio | attack | release | make-up (blue) |
| | out | return A | return B | master level | | |

| Control | Action |
|---|---|
| Y / X / B / A (tap) | On levels and sends pages: mute or unmute that colour's track |
| Select + tap | On levels and sends pages: solo that colour's track |
| Select + a colour held 0.3 s or longer | On levels and sends pages: reset that colour's value (a tap with Select is solo) |
| Select + a colour | On the bus, EQ, compressor, and out pages: reset that colour's value at once |
| D-pad left / right | Focus the previous / next track; a levels or sends page follows |
| D-pad up / down | The previous / next section; into levels or sends, the page with the focused track |
| Select (hold) | On send a, send b, master fx: after 0.4 s, the pick list of effects for that bus, upwards, "empty" at the bottom |
| Select + D-pad up / down | On those pages: the next / previous effect on the bus (one undo step); the pick list comes up at once |

- **The sends** are after the fader, so a track's level and mute act on what it sends. A send's value is its gain squared (as a fader with no unity notch): the top is unity. Each send bus holds one effect and comes back to the master at its **return** level, which behaves like a fader (0.0 dB is unity, the top about +5 dB). An empty bus returns nothing.
- **A new tape** has a reverb (Grotto) on send A and an echo (Cove) on send B, both with their mix fully wet, and every send at zero. An effect chosen for a send bus arrives fully wet too, and resetting its mix puts it back to fully wet; the master effect gets its module's own defaults, mix included.
- **Swapping keeps settings,** as in SOUND: an effect that comes back to a bus comes back as it was set when it left, while the tape stays open. Undo and redo of a swap change only that bus.
- **The master chain** runs in this order after the tracks and returns are summed: master effect, EQ, compressor, then the tape machine's hiss, the click, the limiter, and the master level. At their defaults the EQ is flat and the compressor's ratio is 1:1, "off", and both are then out of the signal altogether.
- **EQ:** the shelves are fixed at 100 Hz and 8 kHz, the bell's frequency runs from 100 Hz to 10 kHz; every gain is ±12 dB and lands on 0 dB near the middle. **Compressor:** threshold −48 to 0 dB, ratio 1:1 to 20:1, attack 1 to 100 ms, release 20 ms to 2 s (each the time to cover 63 % of a change), make-up 0 to +24 dB.
- **What the pictures show.** The console: each strip's level column and meter, pan rail, and the two send rails (A above B); the returns A and B with their bus's meter and effect; the master with its meter and, beside it, the compressor's gain reduction falling from the top. A bus page: the effect's scene, with the bus's meter at the right edge. The eq page: the curve, glowing with the level leaving the master. The comp page: the curve of level in to level out with the signal on it, the gain reduction, and the shape the attack and release give a burst.
- Knob turns, mutes, and solos are not undo steps; choosing a bus's effect is.
- **Printing** a clip to tape takes the instrument alone, so a printed track has no sends in it: they stay live in the mix, and the region goes through them as the clip did. A mixdown has everything: the sends, the returns, and the master chain.

## NOTES

The focused track's notes along the tape, with a cursor: a piano roll for a synth, and for a drum module the same piano roll with its sixteen pads for rows. It edits the same clips that recording writes. A pattern clip (below) is shown as its steps, and a toy as its own picture.

**The four colours are the cursor's four values.** Sticks move them at a rate (push further to go faster; the first step comes at once); the D-pad moves the cursor one step.

| Colour | Stick | Value | D-pad |
|---|---|---|---|
| Blue | Left stick, left/right | Time, in grid steps | Left / right: one step |
| Green | Left stick, up/down | Pitch, in rows (on a drum track, the pad) | Up / down: one row |
| White | Right stick, left/right | Note length, in grid steps | |
| Orange | Right stick, up/down | Velocity, 1 to 127 | |

- **On a note** (or with notes selected), white and orange change those notes, and their two cells wear the outline. One turn of the stick is one undo step.
- **On empty tape** they set what the next note placed will get, shown by the cursor's box (as long as the note will be) and the meter at the right edge. Shaping a note does not change what the next one gets.
- **The picture:** the cursor's column is blue and its row green; its box is white; the velocity meter is orange. The tape outside every clip is dimmed, and a clip has a line along its top and at its ends. Bar numbers and the loop are on the ruler. The view scrolls, a bar and a row at a time, to keep the cursor in it.
- **With the tape stopped the playhead follows the cursor**, so Start plays from where the work is. (Step entry that walks out of the loop's end leaves the playhead at the loop's start: Start plays what was entered.)
- **R3 shows the clip's moves** under the notes: see "Moves" below. The caption counts them ("2 moves").
- **Entering the room** puts the cursor at the playhead. If the track has no clip there, it starts at the nearest clip instead: the one before, else the one after.

### EDIT

| Control | Action |
|---|---|
| A (tap) | Place a note (or a hit) at the cursor; it sounds. On a note: sound it. |
| A (hold) + move | Drag the note under the cursor, or the note just placed. With notes selected: drag them all. One undo step, however far. A note also sounds when its pitch changes. |
| B | Delete the note under the cursor, or the selected notes |
| X | Quantize the selected notes, or every note of the clip under the cursor |
| Y | Copy the selected notes. In a pattern: copy the cursor's step, or the steps the selection spans (see "Pattern clips") |
| L1 / R1 | The cursor a bar back / on. In a pattern: out of it, a bar before its start or just after its end |
| Select (hold) + move | Stretch a selection from where the cursor was to where it is |
| Select (tap) | Let the selection go |
| Select + X | Select every note of the clip under the cursor. On empty tape: the shelf of toys (see "Toys") |
| Select + Y | Paste at the cursor. What was pasted is selected, and the cursor moves on by the stretch that was copied, so pastes follow one another. Steps copied from a pattern go onto steps (see "Pattern clips"). |
| Select + A | On empty tape: a new pattern of sixteen steps at the cursor, each as long as the room's grid (eight where the next clip leaves only room for those). On a clip, held for half a second with a ring: turn it into a pattern, its steps the room's grid, or a pattern back into notes. A tap there does nothing. |
| Select + B (hold) | Delete the clip under the cursor: held for half a second, with a ring that fills. A tap deletes nothing. |
| Select + L1 / R1 | Jump to the previous / next clip on the track |
| L3 (tap) | In a pattern: lock mode on and off (below) |
| R3 (tap) | The moves on and off (below) |
| R2 (hold) | The view row, below; in a pattern, its shape: the step's length, the steps, and the repeats |
| Select + R2 (hold) + left stick | The clip's settings: whether it follows the chord lane, and the chord it was written on (see "Clips that follow the chords" under TAPE) |

- **Rows are the notes of the tape's scale.** A note off the scale is drawn between two rows, thinner, and the cursor stops on it when it moves up or down through that column, so it can be edited like any other. Dragged a row, it joins the scale. The view row switches to all twelve semitones; there the scale's rows are lit and the others dark.
- **On a drum track the rows are the sixteen pads**, pad 1 at the bottom, each named in the gutter by the drum module for its kit ("1 kick", "2 snare"); a module that gives no names shows the numbers. On Flotsam a pad is named by its sample ("3 hat"), a slice of a chopped sample by its number ("5 slice 5"), and a pad with no sample by its number alone. Everything else is as for notes: a hit has a length (white) and a velocity (orange), A places it or picks it up, B deletes it, and selections, copy and paste, quantize, and dragging work the same.
- **Moving a selection up or down is transposing it**, by rows: scale steps in the scale view, semitones in the all-twelve view (pads on a drum track). To transpose a clip: Select + X, then hold A and move. The selection keeps its shape: when one note would leave the tape or the rows, the whole selection stops.
- **Quantize** uses the room's grid (the lines on the screen) and the player's quantize swing and strength from the system sheet. A note stays in its clip. "Already on the grid" means nothing moved.
- **Where a note goes.** Into the clip under it. Where there is none, a clip is made for it: over the loop when the loop is on and the cursor is inside it, otherwise over the bar under the cursor. A clip that touches that ground grows to take it in instead of a new one being made, so stepping on past the end of a clip makes the clip longer; a pattern never grows this way. A note made longer than its clip makes the clip grow to the end of the bar the note ends in. Growing never trims another clip: the note is cut to the room there is. A clip that loses its last note stays, empty; Select + B held deletes it.
- **A selection is a mode.** While notes are selected, A moves them rather than placing a note; tap Select to let them go.
- **What is heard.** A note sounds for a quarter of a second when it is placed, when A picks it up, and when a drag changes its pitch; in a pattern, with its step's locks. Not while recording: the recorder would take the sound down as something played.
- What was copied is kept when another tape is opened, so a phrase can be carried across.
- While a clip is being printed these edits answer "printing: one moment", like every other edit of the tape.

### The view row (R2 held)

| Colour | Parameter | In a pattern |
|---|---|---|
| Blue | Position: the tape is pulled and heard as in TAPE, at a speed set by the bars across this room, and the cursor comes along | **Step**: the length of a step, 1/4, 1/8, 1/8 triplet, 1/16, 1/16 triplet, 1/32 (right is shorter, as the grid's list). The loop stretches or squeezes; every note keeps its step and its share of it, and the pattern keeps its number of passes, as far as the next clip lets it. A push, an undo step. |
| Green | Rows: the scale's notes, or all twelve (not on a drum track) | The same |
| White | Grid step: 1/4, 1/8, 1/8 triplet, 1/16, 1/16 triplet, 1/32 | **Steps**: 1 to 64, odd counts too, at a rate (twelve a second at a full push; a short push is one). More repeat the pattern into the new steps; fewer keep the first steps and drop the rest. The clip keeps its length, or grows to one whole pass. One turn of the stick is one undo step, worked from where it began, so steps a turn drops come back if it turns back. |
| Orange | Bars across: 1, 2, 4, 8 | **Repeats**: its length on the tape, a push a stop: whole passes, and for a loop that is not a whole number of bars, whole bars from its start too ("2 bars" shows where the stop is a bar line). Never under one pass or over the next clip. An undo step. |

The view is the player's: no undo steps, and it is remembered between sessions. Blue in a pattern is its step rather than the position, since the pattern's shape needs the row's other cells as well; leave the pattern (L1 / R1) to pull the tape.

### PLAY: step entry

With the slider at PLAY **and the tape stopped**, the eight keys write notes, or on a drum track the eight pads write hits. (With the tape running they simply play, so recording works here as in any room. L2 held in EDIT borrows PLAY without writing, to try notes out.)

| Control | Action |
|---|---|
| A key or pad | Sounds, and is written at the cursor with the current length and velocity. The cursor moves on one grid step when it is let go. |
| Keys or pads held together | A chord, or several hits, on one step: the cursor moves on when the last is let go. One undo step. |
| Left stick, right | A rest: the cursor moves on a step. Left: back a step. Held, it repeats. |
| L2 | Tie: the notes of the last step are held through the cursor's step, and the cursor moves on |
| L1 / R1 | Octave down / up, or on a drum track the pad bank (1 to 8, 9 to 16), as in every room |
| R2 (hold) | Borrow EDIT: the cursor, A, B, and the sticks, to fix something or set the length and velocity |

- In a pattern the cursor goes round its loop: after the last step comes the first.

### Pattern clips

A pattern is the step sequencer, as a clip on the tape: a loop of 1 to 64 steps, each a sixteenth unless another length was chosen (1/4, 1/8, 1/8 triplet, 1/16, 1/16 triplet, 1/32), that repeats for as long as the clip is stretched; a loop that is not a whole number of bars still fills its clip, the last pass cut short. Each step holds notes, or hits on several pads, and can hold **locks**: values for any parameter of the track's instrument and its two effects that hold for that step alone. A step without a lock plays the sound's own value; the track's modulation moves a locked value as it moves the sound's own. A step with notes also has a **chance** (that its notes play, 0 to 100 %) and a **ratchet** (its notes play 2, 3, or 4 times, evenly across the step). Patterns are cut, joined, lifted, dropped, bounced, and printed like any clip (a print keeps the instrument's locks; the effects stay live, without theirs).

- **The step view:** NOTES shows the pattern's loop across the whole width, its steps numbered on the ruler, with the same rows as the roll (or the pads) and the same edits. A step that plays by chance has paler notes and a short meter under its number, full at 100 % (blue on lock mode's step page); a ratchet cuts each of its notes into as many strokes, where they play. Under the steps is the **lock strip**: a dot over each step that holds a lock on anything, and four rows for the four parameters of the lock page (the last one shown), with a faint box and a bar as high as the lock on each step that holds one; for the step page, its rows are chance (where it is under 100 %) and ratchet. The caption says "pattern", its steps (and their length when not sixteenths), and how many times it plays ("x 2.7" for a length between passes). On the tape the pattern's repeats are drawn too, a notch where each starts, and each pass shows what it plays: a step that rests there by chance is left out, and a ratchet's repeats are ticks of their own.
- **The cursor** goes a step at a time; past the last step (or before the first) it leaves the pattern onto the tape. A note put on a pattern goes onto its nearest step in the first pass, and a pattern never grows by itself. A note that joins a step with notes on it takes their chance and ratchet.
- **Recording** over a pattern folds what is played onto its steps, and never cuts the pattern, in either record mode (see "Recording" under TAPE).
- **Chance is the same every time.** Whether a step's notes play on a pass is decided by the track and where that pass of the step falls on the tape, not by a die thrown as it plays: the tape plays the same way every time it is played, and a print, a bounce, and an export hold just what was heard. A tape loop over a pattern plays the same each time round, as tape does; for variety, let the pattern repeat (R2 orange): each pass falls somewhere else. A step's notes play or rest together. A copy of a pattern dropped elsewhere throws its own dice; a cut or a join changes nothing that is heard.
- **Turning a pattern into notes** (Select + A held) writes out what it plays: the steps their chance let play on each pass, and a ratchet's repeats as notes of their own.

**Copying steps** (in a pattern, outside lock mode):

| Control | Action |
|---|---|
| Y | Copy the cursor's step, or the steps the selection spans: every note on them, whatever its row, with their chance and ratchet, and their locks |
| Select + Y | Lay the steps copied on the cursor's step and those after it, round the loop, each replacing what was there (notes and locks); the cursor moves on past them, so pastes follow one another |
| Select (hold) + move, then Y with Select still held | Fill the stretch: its steps become copies of those copied, repeated as often as they fit. A selection of notes, once Select is let go, is filled the same way. |

- A lock goes only onto the module it was set on: copied to a track whose instrument or effect is another, those locks are left out, and the status strip says how many.
- Steps pasted outside a pattern are laid down as plain notes: no chance, no ratchet, no locks.

**Lock mode** (L3 tap, in a pattern): the four colours are a page of the cursor's step. It opens on the **step page**, and then the track's sound: moving a colour there locks that parameter on the cursor's step. The cells show the step's value; a locked one (on the step page, a chance under 100 % or a ratchet) wears the outline.

| Page | Blue | Green | White | Orange |
|---|---|---|---|---|
| **step** (first) | **chance**: 0 to 100 %, at a rate; one undo step a turn | **ratchet**: off, 2, 3, 4 times; a push a step, an undo step | | |
| the sound's pages | the page's parameters, locked on the step | | | |

The step page's cells are grey on a step with no notes, and moving them says "nothing on this step".

| Control | Action |
|---|---|
| Sticks | Set the colour's value on the cursor's step: its chance or ratchet, or a lock from where the parameter stands. One undo step a turn. |
| R2 (hold) | The page's second row (the step page has none) |
| L1 / R1 | The previous / next page: the step page, the instrument's pages, then FX 1's, then FX 2's. The caption names the module and the page. |
| D-pad left / right | The step back / on, round the loop |
| A | Hear the step: its notes, with its locks |
| Y | Copy the cursor step's locks (only the locks) |
| X | Lay the locks copied on the cursor's step, replacing its own, and move on a step: X after X fills a run |
| Select + Y, X, B, or A | Clear that colour's lock on this step. On the step page: Select + Y puts the chance back to 100 %, Select + X the ratchet off. |
| B (hold) | Clear every lock on this step: held for half a second, with a ring. A tap says to hold. |
| L3 (tap) | Lock mode off. Leaving the pattern ends it too. R3 changes over to the moves. |

### Toys: the ring, the bell buoys, and the rock pool

A toy is a clip that makes its own notes. It lies on a track like any clip, plays the same each time the tape passes and in every export, and can be turned into plain notes. **Select + X on empty tape** opens the shelf: Left / Right choose, **A** lays the toy at the cursor (four bars of it, or as far as the next clip), B puts the shelf away.

With the cursor on a toy its picture takes the place of the notes and moves with the tape. The strip under it is one whole pass: a row for each ring, buoy, or wall, and the tape's place in it.

| Control | Action |
|---|---|
| The sticks | The four values of the page. A turn of a stick is one undo step |
| D-pad | The outlined value (the last one touched): Left / Right one step, Up / Down ten |
| R2 (hold) | The page's second row |
| L1 / R1 | The page before / after |
| **A** | **Re-roll**: everything set stays, and the roll is new. One undo step, so F2 brings the last roll back |
| **X** | **Vary** on or off. Off: every pass is the same. On: every pass has a roll of its own, taken from the toy's roll and where the pass falls on the tape, so the tape still plays the same every time |
| **Select + A (hold)** | **Turn into notes**: an ordinary clip holding exactly what the toy played over its length |
| Select + B (hold) | Delete the toy |
| Select + Left / Right | Leave the toy: the tape before it, or just after it |
| Select + L1 / R1 | The previous / next clip |
| R3 | The clip's moves, over the notes the toy plays (which are only to look at) |

- **What the notes are.** On a drum track each part plays a pad. On a synth track it plays a **voice** of the chord the chord lane holds where the note starts: voice 1 is the chord's lowest note, and voices past its highest go round again an octave up. Where the lane has no chord the voices climb the tape's scale in thirds from the **base** note. The base also sets the octave the chords are played in: C4 leaves them where the lane has them. The top right corner says which of these is going on. A track's sound can be changed from a synth to a drum module and back: the toy keeps its voices and its pads apart.
- **A pass** is how long the toy goes before it starts again: one beat to sixteen bars. The clip can be longer than a pass (it repeats) or shorter.
- **Copy, split, lift, drop, print, and bounce** work on a toy as on any clip. A toy cut in two goes on in each half as it was, and the halves join again; a toy joins nothing else ("a toy joins its own pieces only": turn it into notes first).
- **Recording over a toy**: in replace a take cuts it like any clip, and what is left plays on as it did. In overdub a toy you play over becomes the notes it was making, and what you played goes in with them. Moves recorded over a toy go into it, and it stays a toy.
- The keys play over a toy and write nothing into it, and a note pasted onto one is left out.
- A tape with a toy on it cannot be opened by a version before this one, which says it was saved by a newer version. Turned into notes it can.

**The ring** (Euclidean rhythms): four rings, one to a colour, turning under one needle. Each has a number of steps and a number of hits spread over them as evenly as they go.

| Page | Blue, green, white, orange | With R2 |
|---|---|---|
| hits | Rings 1 to 4: how many hits (0 is silent) | Their steps, 1 to 32 |
| turn | How many steps each ring is turned round | How hard each plays |
| plays | The voice, or the pad, of each | |
| clip | Pass, note length, **scatter**, base | A step's length (blue), the clip's length (orange) |

- **Scatter** is what the roll does to a ring: it leaves hits out, adds soft ones, and moves the accents. At 0 it says **exact**: the ring plays just what it shows, and a re-roll changes nothing and says so.
- In the picture a small dot is a ghost the roll added and an open circle a hit it left out.

**The bell buoys**: a row of buoys rocking on a swell, each a little slower than the one before, ringing at the top of the swing. Their times are simple fractions of the beat, so they drift apart and fall back into step.

| Page | Blue | Green | White | Orange |
|---|---|---|---|---|
| swell | Buoys, 1 to 8 | Swell: how hard they ring | Swing: how long the first takes, over and back | Spread: how much longer each swings than the last, in parts of the first one's swing |
| plays | What buoy 1 plays (R2: 5) | 2 (6) | 3 (7) | 4 (8) |
| clip | Pass | Note length | Stray: how far apart the roll lets them start. **Exact**: all together | Base (R2: the clip's length) |

**The rock pool**: pebbles bouncing in a ring of walls that turns, each wall ringing when it is hit, harder for a harder knock. The roll is the throw. When a pebble has made no sound for two beats, a wave washes in and throws it again.

| Page | Blue | Green | White | Orange |
|---|---|---|---|---|
| pool | Pebbles, 1 to 6 (R2: bounce) | Gravity | Walls, 3 to 8 | Spin, either way |
| plays | What wall 1 plays (R2: 5) | 2 (6) | 3 (7) | 4 (8) |
| clip | Pass | Note length | Grid the hits land on: free, or 1/32 to 1/8 | Base (R2: the clip's length) |

### Moves

A **move** is a curve for one parameter of the track's sound, kept in the clip: the clip plays it, loops it, and takes it along when it is cut, copied, or dropped. Any parameter of the instrument (its amp page among them), of FX 1 and FX 2, and of MOD A and MOD B can have one, as many as a clip needs. They are recorded with F1 (see "Recording moves" under TAPE) or made here.

A tap of **R3** shows them: a strip under the notes with one parameter's curve, its range written at the left edge and its name at the top. The four colours are then:

| Colour | Stick | Value |
|---|---|---|
| Blue | Left stick, left/right | Time, in grid steps (R2's row has the grid, as for the notes) |
| Green | Left stick, up/down | Height: where A puts a point. Moving in time, the cursor rides along the curve |
| White | Right stick, left/right | Move: which parameter, a push a step, in the order of SOUND's pages |
| Orange | Right stick, up/down | The value of the point under the cursor, or of the points selected. Where there is no point it makes one, so a curve is bent by pushing up or down anywhere along it. While F1 records, it moves the parameter itself |

| Control | Action |
|---|---|
| D-pad left / right | The cursor a grid step |
| D-pad up / down | The height by 5 % (a selector: one choice) |
| A (tap) | Put a point at the cursor |
| A (hold) + move | Drag the point under the cursor, the one just put, or with a selection all of its points |
| X (hold) + move | **Draw**: the curve follows the cursor, sticks or D-pad, replacing what it passes |
| B | Delete the point under the cursor, or the selected points |
| Select (hold) + move | Select a stretch; a tap lets it go |
| Select + X | Select the whole of the move |
| Y | Copy the stretch selected, or with none the whole move |
| Select + Y | Paste at the cursor, onto any parameter; the cursor moves on, so pastes follow one another |
| Select + B (hold) | Clear this parameter's move from the clip: half a second, with a ring |
| L1 / R1 | The previous / next page of the sound |
| Select + L1 / R1 | The previous / next parameter this clip moves |
| R3 (tap) | Back to the notes. L3, in a pattern, changes over to lock mode |

- Each of these is one undo step, however far a drag, a drawing, or a turn goes.
- Between points a move is a straight line; before the first and after the last it stays level. A **selector** (a wave, an algorithm, a sync) stays on each point's choice until the next, and never passes through the ones between.
- Where the clip has no move of the parameter, a dashed line shows the sound's own value. Outside every clip, A makes a clip for the point as it does for a note.
- **On a pattern** a move runs over the loop, beside the locks. A step's lock wins for that step; the strip shows it as a bar. A pattern turned into notes keeps the sound of both, as one move.
- **What acts on what:** a hand recording, then a step's lock, then the move, then the sound's own value; the modulation sources (Buoy, Gull, Wake) swing about whichever it is.
- **A move belongs to its module.** With another instrument or effect in the slot (or a patch loaded with one) it sleeps: it stays in the clip, does nothing, and wakes when the module is back. The strip says "asleep: a move made for Tide". A patch with the same module plays the moves with its own settings under them.
- A note tried out here with the tape stopped sounds with the moves at the cursor.
- A tape whose moves an older version would play wrongly (on a pattern, of a selector or a modulation source, or asleep) is refused by versions before this one, which say it was saved by a newer version.

## System sheet (Menu tap)

| Group | Rows |
|---|---|
| Help | controls (the controls card for the room you were in), guide (a QR code to the web guide, and the welcome again) |
| The tape | tempo, key, scale, machine, character |
| The player | note layout, count-in, count-in style, rec quantize, quantize swing, quantize strength, rec click, record (replace, overdub), record as (notes, track sound, microphone, chords), tips (on, off) |
| Actions | tapes, samples, new tape, save now, export mix, export mix + tracks, updates (on the Brick Pro), quit |

- The sheet opens on **tempo**, as it always has; the two help rows are just above it, in sight.
- D-pad up / down selects; left / right changes a value. The list is longer than the sheet: it scrolls to keep the selected row in sight, with a bar at its right edge and a mark at whichever end has more.
- L1 / R1 change the tempo by ten. On the swing and strength rows they change that row by ten instead; left / right there is one at a time. On the character row left / right step 5 % and L1 / R1 50 %.
- **Character** (the row under the machine, set a little in) is how strongly the machine's character is applied, from 0 to 200 %, one amount per tape whatever the machine. 100 % is the machine as designed, and a tape at 100 % sounds exactly as it did before there was a setting. Towards 0 the machine fades to clean (at 0 it is clean: nothing at all is done to the sound); past 100 % every part of it is stronger: more saturation, wobble, dropouts, noise, and buzz, narrower bands (an octave narrower at 200 %), fewer bits and a slower converter, a deeper honk, more smear. The level stays within a few tenths of a decibel of the machine's own. The clean machine has no character: its row is drawn dim, without arrows, and left / right only say so.
  - A change glides: the transport keeps its place, and the machine's sound crossfades over 21 ms to the new amount, so it can be turned while the tape plays.
  - Prints and bounces bake in the amount in effect, as they bake in the machine. It is part of the sheet's "settings" undo step, and saved with the tape (only when it is not 100 %).
- A runs an action. B or a Menu tap closes.
- Every tape value changed while the sheet is open becomes one undo step, "settings".
- The player's preferences are not part of the tape: they take effect at once, are never undo steps, and are kept in `state.json` in the data folder for the next session, together with the TAPE room's zoom and the NOTES room's view.
- "save now" writes in the background ("saving" in the status strip, then "saved"). The tape also saves itself 20 seconds after the last change, and on leaving.

### The controls card

"controls", the first row, opens one drawn page for the room you were in and the slider's position: the Brick, with the essential controls of that room labelled, each stick's four directions in the colours they move, the shoulder buttons in a strip above it as seen from above (they are on the back), and a small QR code to that room's map in the web guide. The drawn screen names the room and the slider, and the layer's note when it has one.

| Control | Action |
|---|---|
| Select (held) | That room's Select layer, every control it changes, for as long as it is held. At PLAY: the chords' Select layer on the chord surface, else what Select does everywhere |
| R2 (held) | That room's R2 layer (TAPE, MIX, NOTES). In SOUND, where R2 is a tap, the base with R2 drawn held. At PLAY on the keys or pads, where R2 borrows EDIT, the room's EDIT layer |
| Menu (held) | The rooms and the tracks (no compass while the card is up) |
| The slider | The card follows it: PLAY shows the keys, the pads (a drum track), the chords (the chord surface), or in NOTES step entry |
| B | Close the card and the sheet: back to the room |
| Start | Play / stop, as ever |

- Nothing else does anything while the card is up: the buttons neither play nor edit, and the sticks move nothing. The tape may go on playing.
- On SOUND's PATCH page, on TAPE's chord lane, and with the clock face open the card shows their own controls. Select and R2 held together in TAPE and NOTES show the clips' settings.
- The base view adds what works everywhere (Start, F1, F2, Menu, the slider) to the room's essentials; a held view labels every control of its layer, the essentials brighter.
- The labels and the drawing come from the guide's own files (`guide/brick.json`, `guide/maps.json`).

### The guide card and the welcome

"guide", the second row, shows a large QR code to the players' guide on the web, its address in words, and what is there. **A** shows the welcome again; **B** goes back to the sheet.

**The welcome** comes at the first start on a Brick (a data folder with no `state.json`): the gull, a few words on what NamiReel is, a QR code to the guide's quick start, and **A: begin**. A file `welcome.txt` in the data folder (`/mnt/SDCARD/NamiReel/` on the Brick) makes it greet you by name: its first line is the name, the rest a short note shown under it. The file is only read, never changed. The welcome shows once; a start cut short before A shows it again. If an update is offered at that start, its card comes after the welcome. Deleting `state.json` (which also forgets the player's settings) brings the welcome back at the next start.

### First-day tips

During your first five sessions (starts of the app), the status strip offers one short tip at a quiet moment: when nothing has been pressed for five seconds, nothing is recording, no message is showing, and nothing is open over the room. The gull says it, in the middle of the strip where the counter is.

- A tip belongs to the room and the slider's position (and, at PLAY, to keys, chords, or pads). It goes the moment anything is pressed, when a message wants the strip, or after ten seconds; the next waits at least 45 seconds.
- None is shown twice in a session, and tips you have not seen come first; which you have seen is kept in `state.json`.
- After five sessions they stop by themselves. The **tips** row turns them off, or back on for good.

### Updates

The **updates** row, just above **quit**, is there on the Brick Pro when the build has an update address (and in scripted runs, with a made-up updater). Its value is the version that runs, or "0.8.1 is out" when a newer one is on offer. A opens the updates card: the running version and its lane (stable or test), what the last check found, and rows:

| Row | A |
|---|---|
| check now | Looks at the lane again, in the background |
| install 0.8.1 | There when a newer version is on offer: installs it (its first note is beside the row) |
| go back to 0.8.0 | There when a version is kept from before: **hold A** for half a second, with a ring, to go back to it. A tap only says to hold. NamiReel restarts on it, and the version gone back from is not offered by itself again. |

D-pad up / down selects; B goes back to the sheet.

**At start**, when a newer version is out and the answer comes before anything has been pressed, a card says what is new in three lines: **A** installs it, **B** leaves it for later (a later start offers it again; the updates row has it meanwhile). Once something has been pressed, nothing interrupts until the next start. The card has the buttons while it is up.

**Installing** keeps the card up: the four steps (download, check, unpack, test), a bar, and how much has come. B stops a download; what came is kept and the next install carries on from there. The other steps take a moment and cannot be stopped. When the new version is in place, checked, and has passed its own test, the card says "restarting into 0.8.1" and NamiReel quits and starts again on it (the tape is saved first, as on leaving). If anything fails, the card says why and that nothing changed: the version you have runs as before.

**After the launcher went back by itself** (a new version that did not start, twice), a card says which version did not start and which runs again. A or B closes it.

Nothing about updates ever touches tapes, samples, patches, exports, settings, or `args.txt`.

### Tapes

A new tape gets a name of two seaside words at once ("reef wave"), so nothing interrupts. Tapes made before that are called "tape-001" and so on, and work as ever. A tape's name is its folder's name, under `<data>/tapes`.

"tapes" in the system sheet opens the tape browser: every tape with its length and how long ago it was saved, the open one marked with a dot.

| Control | Action |
|---|---|
| D-pad up / down | Move the highlight |
| A | Open the highlighted tape. The open tape is saved first. |
| X | A new tape |
| Y | Copy the highlighted tape: "reef wave" gives "reef wave 2" |
| Select + X | Rename it, on the keyboard below |
| Select + B (hold) | Delete it: held for half a second, with a ring. A tap deletes nothing. |
| B | Back to the system sheet |

- A deleted tape is moved to `<data>/trash`, whole, and can be put back by hand. The open tape cannot be deleted: open another first.
- Renaming or copying the open tape saves it first; its undo history is kept.
- Opening, copying, and renaming run in the background where they write files; the status strip says when they are done.

### Samples

"samples" in the system sheet (under "tapes") opens the sample browser: every sample in the library, in groups under headings: **yours** (your own loose samples, by name), each of **your kits** (in pad order), **shipped**, and each **shipped kit**. Each row has the sample's name, its length, and, when the open tape plays it, a dot and the tracks that do ("T1 T3"). The highlighted sample's outline is on the right, with its channels and rate, and whether it is yours or shipped.

| Control | Action |
|---|---|
| D-pad up / down | Move the highlight (round at the ends) |
| L1 / R1 | The previous / next group |
| A | **Hear** the highlighted sample: alone, whole, dry, at unity, on the focused track; A again stops it |
| Select + X | **Rename** it, on the keyboard (yours only) |
| Select + B (hold) | **Delete** it: held for half a second, with a ring (yours only). A tap deletes nothing and says so |
| B | Back to the system sheet |

- **Opening the browser looks at the samples folder again**: files and kit folders copied to the card since the app started come in, a file that changed is read again, and one taken away goes (see "Samples and kits on the card").
- **Renaming** follows the rules for tapes: lower-case letters, digits, spaces, and hyphens, up to 24 characters, with a letter or a digit. A name another sample has is refused, and so is a name a sample was renamed *from* (tapes may still say it: see below); a sample may have an old name of its own back. The file is renamed with it, and every sound of the open tape that names it (in its undo history too) takes the new name; renaming is not an undo step. A kit's file keeps its folder and the number at the front of its file name, so it keeps its pad.
- **Old names still work.** Each rename is kept in `<data>/samples/renamed.json`, old name to new. A tape or patch on the card that still says the old name plays the sample under its new name; a tape opened takes the new names at once (it is written with them when it is next saved for another reason). A record that would lead back to itself goes when a sample has its old name back.
- **Deleting** moves the file to `<data>/trash/samples` (a kit's file to a folder of the kit's name there), never over a file already there. When the open tape plays it, the status strip says so as the hold starts, and after: "deleted reef wave: t1 silent there". Those sounds keep the name and are silent, as for a sample that is not on the device; putting the file back brings the sound back at the next start. Deleting is not an undo step. Its memory is given back when the app next starts.
- **Shipped samples and kits** can be heard but neither renamed nor deleted.
- While a rename or a delete is being done (in the background), another waits: "one moment".

### The keyboard

Four rows of ten keys: digits, the letters as on a typewriter with a hyphen, and at the end of the last row space, delete, and done. Names are lower case, up to 24 characters.

| Control | Action |
|---|---|
| D-pad | Move over the keys (round at the edges; held, it repeats) |
| A | Type the key under the highlight |
| B | Delete the last character (held, it repeats) |
| X | Space |
| R1 | Done |
| L1 | Cancel |

A name that is empty or already taken is refused with a word in the status strip, and the keyboard stays up.

### Export

"export mix" writes the song as a WAV file (48 kHz, 16-bit stereo) into `<data>/exports`, named after the tape; a second export of the same tape gets a number rather than writing over the first. "export mix + tracks" also writes one file for each track that is heard, that track alone ("reef wave track 3.wav"), all the same length.

- **The range:** the loop when it is on, exactly. Otherwise from the start of the tape to the end of its last piece, and on until echoes and releases have died away (ten seconds at most), with a short fade at the very end.
- The mix is what the tape plays: effects, mixer, master, and machine. Muted tracks are left out of the mix and get no file.
- The sheet stays up when an export starts; B closes it.
- It runs in the background with its progress in the status strip ("exporting 40 %"). Nothing is locked: the tape can be played, edited, or changed for another meanwhile, and the export is of the tape as it was when it started. Leaving the app gives an unfinished export up.

## Samples and kits on the card

- **Your samples** are the WAV files in `<data>/samples` (on the Brick Pro `/mnt/SDCARD/NamiReel/samples`), read when the app starts, in name order, after the ones shipped with the app. Samples made by sampling the tape or recording are written there and join the library at once.
- **Copied in while the app runs** (wave 7): the folder is looked at again, in the background, when the sample browser opens and when you come to a page with a sample list (Drift's engine page, Flotsam's pad page) or Flotsam's kit page. New files and kit folders join the library ("3 samples from the card"); a file that has changed is read again and replaces its sample (a loose one keeps its slot); a file or kit folder taken away goes, and sounds that played it go silent and keep its name. New loose files take the slots after the others; the next start puts every file in name order again, as ever.
- `<data>/samples/renamed.json` keeps the renames made in the app (see "Samples" under the system sheet). It is not a sample, and the app reads it at the start.
- **A folder of WAVs inside it is a kit**: its first sixteen files in name order go to pads 1 to 16, named "<folder>/<file>". The app ships six. Three are Shingle's drums printed through the tape machines: "dry dock" (the clean kit on the cassette), "net loft" (boxy, on the tired reel-to-reel), and "pier head" (electro, through the 12-bit sampler). Three came later: "signal box" (a chip's drums and beeps, by Arcade), "tar barrel" (dusty drums driven hard), and "wreck bell" (struck metal and glass, by Beacon, over soft drums). Kit files are never among Drift's 32 slots, so they do not move a slot an older sound plays; Drift reaches them by name.
- **Textures:** the app also ships twelve sounds beyond Drift's first eight, named "textures/<file>": nine long, slowly changing ones that loop without a seam (harbour drone, far choir, bowed iron, tide wash, rain on slate, drowned bells, ice creak, fog organ, short wave) and three played ones (felt key, shell flute, pluck box). They come after your own loose samples in the lists and take none of Drift's slots, so older sounds keep what they played. All are tuned to C; harbour drone lies two octaves lower.
- **What loads:** mono or stereo WAV, 8, 16, 24, or 32-bit integer, 32 or 64-bit float, A-law, mu-law, and Microsoft and IMA ADPCM, at any rate from 1 kHz to 384 kHz (played at their own rate). A file with more than two channels, or one that cannot be read, is skipped with a line in the log; a kit goes on with the files it could read. A file longer than 30 seconds is cut to its first 30.
- **Room:** samples are held in memory as floats (a second of stereo is 384 KB), 128 MB of them at most. Files past that are left out at start-up (the log says so), and sampling or recording says "no room for more samples".
- **A sample that is not on the device** (a tape or patch made elsewhere, or a file moved away): Drift plays nothing at that slot and shows "missing"; a Flotsam pad is silent and keeps its name. The names are kept, so putting the file back brings the sound back.

## Desktop keyboard

| Brick Pro | Key |
|---|---|
| D-pad | W A S D |
| X / Y / B / A | I / J / K / L (I top, J left, K bottom, L right) |
| L1 / R1 | Q / E |
| L2 / R2 | 1 / 3 |
| Left stick | T (up) F (left) G (down) H (right) |
| Right stick | Arrow keys |
| L3 / R3 | Z / C |
| Start / Select / Menu | Enter / Tab / Esc |
| F1 / F2 | F1 / F2 |
| Slider | Space flips it |

Stick keys ramp up over about 150 ms; hold Left Shift for half deflection. Ctrl+Q, closing the window, or "quit" in the system sheet leaves the app.
