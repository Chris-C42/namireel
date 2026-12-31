// SPDX-License-Identifier: GPL-3.0-or-later
// A track that plays the chord lane (PerformSettings::playLane, wave 12): its part, written out.
//
// The part is worked out from the lane and the track's perform settings when a snapshot is made,
// as the notes of a clip over the whole tape, and the renderer plays it as it plays any clip. So it
// is the same live, printed, bounced, and exported, at any speed and backwards, it follows jumps,
// loops, and stops as clips do, and the audio thread has nothing to work out.
//
//   - Each chord starts where it starts on the lane and is let go where it ends.
//   - Strum, arpeggio, and slop are the performer's own (audio/performer.h), with two
//     differences: the alternating strum turns with the chord's place on the lane, and every
//     random choice (slop, the random arpeggio) is a hash of the track and the note's place.
//   - Voice leading (PerformSettings::lead): a chord takes the inversion closest to the one
//     before it, unless it was given a voicing or nudges of its own, which are kept.
//   - The track's octave moves the part.
//
// Whole numbers throughout: which notes play, and when, is the same on every machine.
#pragma once

#include <cstdint>
#include <memory>

#include "model/project.h"

namespace nr {

constexpr int kMaxLanePartNotes = 60000;   // 12 minutes of the fastest arpeggio at 300 bpm fit

// The part of `track` with these settings; null when it plays none (the setting is off, or the lane
// is empty). `octave` is the track's.
std::shared_ptr<const Clip> lanePart(const Arrangement& a, const PerformSettings& perform, int octave, int track);

// Whether the track plays the lane and a chord lies in [tickFrom, tickTo).
bool playsLaneIn(const Project& p, int track, int64_t tickFrom, int64_t tickTo);
// Where the last chord ends, in ticks, when any track plays the lane; else 0.
int64_t laneEndTicks(const Project& p);

}  // namespace nr
