// SPDX-License-Identifier: GPL-3.0-or-later
// Toy clips made ready to play (model/toy_clip.h).
//
// The audio thread never works a toy out: makeSnapshot() swaps each toy clip for the ordinary clip
// it plays as, and TAPE and NOTES draw the same one. A toy's notes are worked out once and kept
// here for as long as they are wanted: they are found again by the clip itself (clips are
// immutable and shared) and by what else they depend on, which is the key and scale, the chords
// over the clip, and whether its track plays pads. So an edit elsewhere on the tape, or a knob
// turned, makes no toy again.
//
// Any thread but the audio thread: there is a lock, held for a lookup and never while a toy is
// worked out.
#pragma once

#include <cstdint>
#include <memory>

#include "model/project.h"

namespace nr {

// True when a sound's instrument plays pads (ModuleKind::Drum): a toy on its track plays its
// pads, and on any other its chord voices. An empty slot and a module this build lacks count as a
// synth.
bool playsPads(const Sound& sound);

struct ToyPlay {
    Clip clip;                  // an ordinary clip with the toy's notes (playedToy)
    uint8_t low = 60, high = 60;   // the lowest and highest of them
};
using ToyPlayPtr = std::shared_ptr<const ToyPlay>;

// What a toy clip of this arrangement plays. Null for a clip without a toy.
ToyPlayPtr toyPlay(const std::shared_ptr<const Clip>& clip, const Arrangement& a, bool pads);

// A track's clips as they play: the lane itself when it holds no toy, else a copy with each toy
// swapped for its notes.
std::shared_ptr<const TrackLane> laneAsPlayed(const std::shared_ptr<const TrackLane>& lane, const Arrangement& a,
                                              const Sound& sound);

// How many toys have been worked out since the program started: the tests watch it.
uint64_t toysWorkedOut();

}  // namespace nr
