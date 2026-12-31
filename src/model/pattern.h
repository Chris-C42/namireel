// SPDX-License-Identifier: GPL-3.0-or-later
// Pattern clips: the step sequencer, as a kind of clip on the tape.
//
// A pattern is a looping clip (Clip::loopLength) whose loop is a number of steps (Clip::steps,
// 1 to 64). A step's length is the loop's divided by the count, so it needs no field of its own:
// a sixteenth unless another was chosen (kPatternSizes: 1/4 to 1/32, triplets included). The
// pattern repeats for as long as the clip runs, the last pass cut short where the clip ends, so
// a loop that is not a whole number of bars still fills its clip. Its notes sit on the step grid
// inside the loop; on a drum track a step holds hits on as many pads as it likes.
//
// Chance and ratchet belong to a step and are kept on its notes (Note::chance, Note::ratchet),
// every note of a step alike: a note that joins a step takes them from the notes already there.
// A step's notes play or rest together, decided by stepRoll() from the track and the place on
// the tape where that pass of the step falls: the same tape plays the same way every time, in
// a print, a bounce, and an export too, and a tape loop over a pattern repeats what it played.
// Variety comes from the pattern's own repeats, each of which falls somewhere else. A ratchet
// of 2 to 4 plays the step's notes that many times, evenly across the step (ratchetSpan).
//
// A step can also hold locks: values for parameters of the track's instrument and its two
// effects that hold for that step alone. Locks are the clip's automation lanes, kept flat over
// whole steps: two points at each step edge where the value changes (the later one wins), and
// kNoLock where a step has no lock, which leaves the parameter at the sound's own value.
// Modulation acts on top of either. Kept like this, everything that already knows looping
// clips and their lanes works on patterns unchanged: a cut turns the loop of the right piece
// and its lanes with it, a lift and a drop carry both, a print and a bounce play them. The
// renderer reads a pattern's lanes step by step (audio/pattern_locks.cpp): a lock arrives on
// the block edge where its step's notes start, just before them, and goes with the step.
//
// What edit.h's rewriteNotes does with a pattern: a note put anywhere on it is folded into the
// loop and moved to the nearest step (joining that step's chance and ratchet), and a pattern
// never grows to take a note in, so the piano roll cannot change how many times it repeats.
//
// A pattern may hold moves too (AutoLane::curve, model/automation.h): curves over its loop. Where
// a step has a lock on the same parameter, the lock wins for that step.
//
// Like edit.h, the functions are pure, and those that edit return a new arrangement that is
// identical() (compare.h) to the input when there is nothing to do.
#pragma once

#include <cstdint>
#include <vector>

#include "model/edit.h"

namespace nr {

constexpr int kPatternStepChoices = 3;
constexpr int kPatternSteps[kPatternStepChoices] = {8, 16, 32};   // what a new pattern fits itself to
constexpr int kDefaultPatternSteps = 16;
constexpr int kMinPatternSteps = 1;
constexpr int kMaxPatternSteps = 64;
constexpr int32_t kPatternStepTicks = kPPQ / 4;   // a new pattern's step when none is asked for: a sixteenth
// The step lengths a pattern is offered, coarse to fine: the NOTES room's grids.
constexpr int kPatternSizeChoices = 6;
constexpr int32_t kPatternSizes[kPatternSizeChoices] = {kPPQ, kPPQ / 2, kPPQ / 3, kPPQ / 4, kPPQ / 6, kPPQ / 8};
constexpr int kMaxPatternRepeats = 256;
constexpr int kMaxStepRatchet = 4;                // what a step is offered: 1 (once) to 4
constexpr int kMaxNoteRatchet = 32;               // what the renderer plays, whatever a file says

// ---- what a pattern is ----

bool isPattern(const Clip& c);
// Ticks in one step; 0 for a clip that is not a pattern.
int32_t patternStep(const Clip& c);
// The passes the clip plays, a last one cut short counting as one.
int patternRepeats(const Clip& c);
// The step (0..steps-1) a tick of the clip, counted from its start, falls in.
int stepAt(const Clip& c, int64_t clipTick);
// Where a tape tick lands on a pattern: folded into its first pass and moved to the nearest
// step. Just before the loop's end is nearest the next pass's first step, so it goes there.
int64_t patternPlace(const Clip& c, int64_t tapeTick);

// ---- making one ----

// A new pattern of `steps` steps of `stepTicks` and one repeat at `at` on a track. Where the
// next clip is closer than that, the most of kPatternSteps that fit. Nothing happens when a
// clip covers `at`, or when not even eight steps fit. idOut gets the new clip's id, or 0.
ArrangementPtr addPattern(const Arrangement& a, int track, int64_t at, int steps, IdSource& ids,
                          uint32_t* idOut = nullptr, int32_t stepTicks = kPatternStepTicks);

struct PatternChange {
    int moved = 0;      // notes moved onto a step
    int dropped = 0;    // notes after the first pass, which a pattern cannot hold
};
// An ordinary clip becomes a pattern from its start, keeping its length, over which the
// pattern repeats. The loop is `steps` steps of `stepTicks`, or the most of kPatternSteps the
// clip holds. The first pass's notes go to their nearest steps; notes after it are dropped,
// since a pattern holds one pass. Moves stay moves, over the loop. Other lanes (a pattern's locks
// written out) become locks: each step takes the value its lane had at the step's middle.
ArrangementPtr makePattern(const Arrangement& a, uint32_t clipId, int steps, IdSource& ids,
                           PatternChange* change = nullptr, int32_t stepTicks = kPatternStepTicks);
// A pattern becomes an ordinary clip that sounds the same: its notes written out over its whole
// length as they play (heardPatternNotes: chance decided, ratchets as notes of their own), and
// its locks as automation that holds flat where a step had a lock and leaves the sound alone
// (kNoLock) where it had none.
ArrangementPtr unmakePattern(const Arrangement& a, uint32_t clipId, IdSource& ids);

// What a clip's lanes play over one pass of its content, one lane a parameter: a pattern's locks
// laid into the moves of the same parameters. An ordinary clip's lanes as they are.
std::vector<AutoLane> playedLanes(const Clip& c);

// ---- its shape ----

// The number of steps (1 to 64). More steps repeat the pattern into the new ones, so it sounds
// as before; fewer keep the first steps and drop the rest. The clip keeps its length, or grows
// to one whole pass of the new loop as far as the next clip lets it.
ArrangementPtr setPatternSteps(const Arrangement& a, uint32_t clipId, int steps, IdSource& ids);
// The length of a step: the loop stretched or squeezed, with its notes and locks. A note keeps
// its step and its share of the step, in place and in length. The clip keeps its number of
// passes: its length is scaled the same way, as far as the next clip and the tape's end let it.
ArrangementPtr setPatternStepTicks(const Arrangement& a, uint32_t clipId, int32_t stepTicks, IdSource& ids);
// The clip made `repeats` passes long, as many as there is room for before the next clip and
// the end of the tape. Never fewer than one.
ArrangementPtr setPatternRepeats(const Arrangement& a, uint32_t clipId, int repeats, IdSource& ids);
// The clip made `length` ticks long, at least one tick and no further than the next clip.
ArrangementPtr setPatternLength(const Arrangement& a, uint32_t clipId, int64_t length, IdSource& ids);
// The next length up (dir > 0) or down from the clip's length now: a whole number of passes, or,
// for a loop that is not a whole number of bars, of bars from its start, whichever comes first.
// Never less than one pass nor past the next clip. The length now when there is none that way.
int64_t nextPatternLength(const Arrangement& a, uint32_t clipId, int64_t barTicks, int dir);
// How many whole passes there is room for where the pattern stands.
int patternRoom(const Arrangement& a, uint32_t clipId);

// ---- chance and ratchet ----

struct StepPlay {
    int chance = 100;   // percent
    int ratchet = 1;    // times the step's notes play within it
    int notes = 0;      // notes on the step; with none, the two above are the defaults
};
// A step's chance and ratchet: those of its first note.
StepPlay stepPlayOf(const Clip& c, int step);
// The clip with every note of a step given this chance (0..100) or ratchet (1..kMaxStepRatchet).
// A step without notes is left as it is.
Clip withStepChance(const Clip& c, int step, int chance);
Clip withStepRatchet(const Clip& c, int step, int ratchet);
// The dice for the notes of a pattern step that start at `tapeTick` on `track`: 0..99, the same
// every time. The notes play when it is below their chance.
uint32_t stepRoll(int track, int64_t tapeTick);
// Whether a pattern note starting at `tapeTick` plays.
bool patternNotePlays(const Note& n, int track, int64_t tapeTick);
// Repeat j (0 .. reps - 1) of a ratcheted pattern note, in ticks from the note's start: the
// repeats start evenly across the step, and each sounds for the note's share of the step; the
// last is held to the note's end when the note is as long as its step or longer. With one
// repeat that is the note as it is.
void ratchetSpan(int32_t step, int32_t length, int reps, int j, int64_t* on, int64_t* off);
// A clip's notes as they play over its whole length on `track`, from its start: for a pattern
// each pass's notes that their chance lets play, ratchets written out as notes of their own,
// every note with chance 100 and ratchet 1; for any other clip its notes written out once per
// pass. False when there would be too many.
bool heardPatternNotes(const Clip& c, int track, std::vector<Note>& out);
// True when a pattern holds a note with a chance below 100 or a ratchet: something a build
// from before wave 7 would play differently (model/project_io.h, format 3).
bool usesStepPlay(const Clip& c);

// ---- copying steps ----

// Steps taken from a pattern, to be laid on steps of this or another pattern.
struct CopiedSteps {
    int count = 0;              // steps held
    int32_t stepTicks = 0;      // how long they were
    bool notes = true;          // false: the steps' locks alone
    std::vector<Note> stepNotes;   // starts: the step's place among those held * stepTicks, plus where in it
    struct Lock {
        int step = 0;           // among those held
        uint8_t slot = 0, param = 0;
        float value = 0.f;
    };
    std::vector<Lock> locks;
    bool empty() const { return count <= 0; }
};
// `count` steps from `first`, round the loop: their notes (unless `notes` is false) and locks.
CopiedSteps copySteps(const Clip& c, int first, int count, bool notes = true);
// The clip with `span` steps from `at` (round the loop) made copies of the steps held, which
// repeat as often as they fit. What each of those steps held is replaced: its notes, when the
// copy has notes, and its locks on the slots `slots` allows (bit n: slot n; the others' locks
// are neither taken nor touched). Notes keep their share of a step whatever its length.
Clip pasteSteps(const Clip& c, int at, int span, const CopiedSteps& from, unsigned slots = 7u);

// ---- locks ----
//
// Slots are SoundSlot values (core/slots.h): 0 the instrument, 1 and 2 the effects.

// The lock a step holds on one parameter, or kNoLock.
float lockAt(const Clip& c, int step, int slot, int param);
// Bit n set when step n holds a lock on any parameter (steps 0..63).
uint64_t lockedSteps(const Clip& c);
// The clip with a lock on a step set to `value` (0..1), or cleared with kNoLock.
Clip withLock(const Clip& c, int step, int slot, int param, float value);
// The clip with every lock of a step cleared.
Clip withoutLocks(const Clip& c, int step);

// ---- notes ----

// Notes from the tape (starts are tape ticks) merged into a pattern, as recording does: each
// folded into the loop and moved to its step (patternPlace). A note on a step that already has
// one of the same pitch replaces it; one that joins notes on a step takes their chance and
// ratchet.
Clip foldIntoPattern(const Clip& c, const std::vector<Note>& tapeNotes);
// A note about to go onto a pattern step (its start in the clip's ticks) takes the chance and
// ratchet of a note of another pitch already there, if there is one.
void joinStep(const std::vector<Note>& notes, Note& n);

// For tape_edit's join: `k` is the one pattern that two touching pieces `left` and `right` were
// cut from, with its notes already checked. True, with k's lanes set from them, when the locks
// of the two pieces are what k's locks play over the same stretch.
bool rejoinPatternLanes(const Clip& left, const Clip& right, Clip& k);

}  // namespace nr
