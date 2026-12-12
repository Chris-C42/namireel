// SPDX-License-Identifier: GPL-3.0-or-later
// Laying a recording made straight to tape onto a track (wave 7): the pure half of it, as
// edit.h's functions are. The app's TakeRecorder (app/take_recorder.h) gathers the sound;
// these say what goes into the take and what the take does to the track.
//
// Replace and overdub (ui/rooms/prefs.h, RecordMode).
//   - Replace is tape: the take's region goes onto the track and cuts away the regions it
//     covers, silence included, exactly as a region dropped there would (insertRegion).
//   - Overdub is sound on sound. A track's regions never overlap, so two layers cannot lie on
//     one stretch of one track; instead what the track's regions already hold over the take's
//     stretch is added into the take before it is laid down (mixRegionsInto), and the one new
//     region carries both. The old audio is added sample for sample, with each region's gain,
//     direction, and edge fades as it plays, and without a second pass through the machine's
//     record stage: an overdub costs what was there nothing but headroom (the sum is held to
//     full scale). The takes underneath are untouched, so undo brings the old regions back.
//
// Clips. A take of a track's own sound holds everything its instrument made while the
// recording ran: what was played by hand and what the track's clips played. Left in place,
// those clips would sound twice, once from the take and once live, so the take cuts them
// away over its stretch too (`cutClips`), in either mode: they are in the audio now, as a
// printed clip is. A take from the microphone leaves the track's clips alone.
#pragma once

#include <cstdint>
#include <vector>

#include "model/edit.h"
#include "model/takes.h"

namespace nr {

// The fade at each free edge of a region as it plays (audio/snapshot.h, kRegionFadeFrames).
constexpr int kTakeEdgeFadeFrames = 96;

// Adds what `track`'s regions hold over tape frames [frameStart, frameStart + pcm.size() / 2)
// into `pcm` (interleaved 16-bit stereo), each sample held to full scale. Returns true when
// any region reached into the stretch. Regions whose take is missing from the store add
// nothing. With onlyFrom and onlyTo, only tape frames [onlyFrom, onlyTo) are added to.
bool mixRegionsInto(const Arrangement& a, const TakeStore& takes, int track, int64_t frameStart,
                    std::vector<int16_t>& pcm, int64_t onlyFrom = INT64_MIN, int64_t onlyTo = INT64_MAX);

// Puts a take on a track as one region over tape frames [frameStart, frameStart + frames),
// cutting away the regions it covers and, with `cutClips`, the clips too. The part off the
// tape is left out. The arrangement comes back unchanged (identical()) for take 0 or no frames.
ArrangementPtr layAudioTake(const Arrangement& a, int track, TakeId take, int64_t frameStart, int64_t frames,
                            bool cutClips, IdSource& ids);

}  // namespace nr
