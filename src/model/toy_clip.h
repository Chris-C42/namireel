// SPDX-License-Identifier: GPL-3.0-or-later
// Toy clips: a sequencer toy (model/toy.h) laid on the tape as a clip, and the notes it makes.
//
// A toy clip is a clip with a toy and no notes. Clip::loopLength is the length of a pass, and
// the toy plays pass after pass for as long as the clip runs, the last one cut short where the
// clip ends. Cut in two, each half goes on playing what it played there: Toy::offset is how far
// into a pass the clip begins, so passes keep their places on the tape, and with `vary` their
// rolls. Moves loop over a pass as they loop over a pattern.
//
// toyNotes() is the one place its notes come from. The renderer's snapshot, TAPE's drawing, the
// toy's own view in NOTES, and "turn into notes" all use it (the first three through the cache in
// audio/toy_play.h), so they cannot disagree. It depends on the toy, the clip, the chord lane under
// the clip, the tape's key and scale, whether the track plays pads, and where each pass falls on
// the tape, and on nothing else; it uses whole numbers only.
//
// What a hit plays:
//   - on a drum track, the pad its thing is set to;
//   - on a synth track where the chord lane holds a chord, that voice of the chord sounding where
//     the note starts: voice 0 is its lowest note, and voices past its highest go round again an
//     octave up. The toy's base sets the octave: at C4 the chord is where the lane has it;
//   - on a synth track with no chord there, a step of the tape's scale: voice 0 is the scale note
//     nearest the base and each voice is two steps above the one before, so neighbours are thirds.
// Two hits on one note at once are one note, the harder.
//
// Like edit.h, the functions that edit return a new arrangement, identical() (compare.h) to the
// input when there is nothing to do.
#pragma once

#include <cstdint>
#include <vector>

#include "model/edit.h"
#include "model/toy.h"

namespace nr {

constexpr int kFirstPadNote = 36;

bool isToy(const Clip& c);
// The length of a pass; 0 for a clip that is not a toy.
int32_t toyPassTicks(const Clip& c);
// The tape tick at which the pass covering a tape tick began. It may lie before the clip.
int64_t toyPassStart(const Clip& c, int64_t tapeTick);

// The note a voice plays at a tape tick (see the top of this file).
int toyVoiceNote(const Toy& toy, const Arrangement& a, int64_t tapeTick, int voice);
// The notes a toy clip plays over its whole length, from its start, in order. `pads`: its track
// plays a drum module. For any other clip nothing.
void toyNotes(const Clip& c, const Arrangement& a, bool pads, std::vector<Note>& out);
// The clip as it plays: an ordinary clip in the same place with the toy's notes, and its moves
// written out pass by pass.
Clip playedToy(const Clip& c, const Arrangement& a, bool pads);

// ---- making and changing one ----

// The lengths a pass is offered, given the tape's beat and bar: 1 and 2 beats, then 1, 2, 3, 4, 6,
// 8, 12, and 16 bars. Ascending, each once.
std::vector<int32_t> toyPassChoices(const Arrangement& a);
// A new toy clip at `at` with passes of `pass` ticks, `length` ticks long or as far as the next
// clip and the end of the tape let it. Nothing happens where a clip is, or with less than a beat of
// room. idOut gets the clip's id, or 0.
ArrangementPtr addToy(const Arrangement& a, int track, int64_t at, const Toy& toy, int32_t pass, int64_t length,
                      IdSource& ids, uint32_t* idOut = nullptr);
// The toy of a clip changed: its numbers, seed, or vary. Where it begins in its pass stays.
ArrangementPtr setToy(const Arrangement& a, uint32_t clipId, const Toy& toy, IdSource& ids);
ArrangementPtr rerollToy(const Arrangement& a, uint32_t clipId, IdSource& ids);
// The length of a pass. The clip keeps its own length; moves are cut or repeated to the new pass.
ArrangementPtr setToyPass(const Arrangement& a, uint32_t clipId, int32_t pass, IdSource& ids);
// The clip made this long, at least one tick and no further than the next clip.
ArrangementPtr setToyLength(const Arrangement& a, uint32_t clipId, int64_t length, IdSource& ids);
// The toy clip replaced by an ordinary one that plays exactly the same.
ArrangementPtr toyToNotes(const Arrangement& a, uint32_t clipId, bool pads, IdSource& ids);
// Before notes are recorded over a track in overdub: every toy one of them starts on becomes
// notes, so that they can go in with what it played. `notes` start at tape ticks.
ArrangementPtr toysUnderToNotes(const Arrangement& a, int track, const std::vector<Note>& notes, int64_t from,
                                int64_t to, bool pads, IdSource& ids);

// ---- for the edits of edit.h and tape_edit.h ----

// The toy of a clip whose start moves on by `shift` ticks while its contents stay where they are
// on the tape. Null for a clip without one.
ToyPtr shiftedToy(const Clip& c, int64_t shift);
// The one toy clip that two touching pieces were cut from, or false when they were not.
bool rejoinToy(const Clip& left, const Clip& right, Clip& out);

}  // namespace nr
