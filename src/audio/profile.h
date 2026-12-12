// SPDX-License-Identifier: GPL-3.0-or-later
// Where a block's time goes, for the benchmark (app/bench.h) and for sharing the tracks out
// between threads (audio/render_pool.h).
//
// The renderer always times each track's part of a block: two looks at the clock per track.
// With profiling switched on (Renderer::setProfiling) it also times each module inside a track
// and every stage after the tracks, and adds it all up here. Sums are in nanoseconds over
// `blocks` engine blocks; divide by blocks for the cost of one 64-frame block.
#pragma once

#include <chrono>
#include <cstdint>

#include "core/types.h"

namespace nr {

struct RenderProfile {
    uint64_t blocks = 0;
    uint64_t prepNs = 0;                 // the transport: where the block's samples sit on the tape
    uint64_t trackNs[kTracks] = {};      // each track's whole part: events, tape, instrument, effects, strip
    uint64_t trackMaxNs[kTracks] = {};   // ... the longest it took in one block
    uint64_t eventNs[kTracks] = {};      // of trackNs: clip notes, locks, automation, modulation
    uint64_t instNs[kTracks] = {};       // of trackNs: the instrument
    uint64_t fxNs[kTracks][2] = {};      // of trackNs: each effect slot
    uint64_t tapeNs[kTracks] = {};       // of trackNs: reading regions and the playback stage
    uint64_t tracksWallNs = 0;           // the tracks as the calling thread saw them: with several
                                         // threads this is less than the sum of trackNs
    uint64_t mixNs = 0;                  // summing the tracks into the master and the sends
    uint64_t busNs[2] = {};              // send A and B: effect and return
    uint64_t masterFxNs = 0;
    uint64_t chainNs = 0;                // the master's EQ and compressor
    uint64_t machineNs = 0;              // the machine's stage and the tape hiss
    uint64_t tailNs = 0;                 // click, limiter, master level, meters
};

// Nanoseconds on the steady clock. Cheap enough for the audio thread: a vDSO call on Linux.
inline uint64_t nowNs() {
    return (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

}  // namespace nr
