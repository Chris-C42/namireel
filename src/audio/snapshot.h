// SPDX-License-Identifier: GPL-3.0-or-later
// An immutable copy of what the renderer needs from a project.
//
// The control thread makes a snapshot after every edit and hands it to the engine. The audio
// thread only reads it: no field changes after makeSnapshot() returns, and reading it never
// allocates. Takes are held by pointer, so the samples stay alive as long as the snapshot does.
#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

#include "audio/machine.h"
#include "core/types.h"
#include "engines/module.h"
#include "model/chord_follow.h"
#include "model/project.h"
#include "model/takes.h"

namespace nr {

constexpr int kRegionFadeFrames = 96;   // 2 ms at each region edge

// One region with its take resolved and its edges worked out.
struct RegionPlay {
    Region region;                    // as in the arrangement
    TakePtr take;                     // never null
    const int16_t* pcm = nullptr;     // take->pcm.data(): interleaved stereo
    int64_t takeFrames = 0;
    int64_t start = 0, end = 0;       // on the tape, in frames; end is one past the last frame
    int32_t fadeIn = 0, fadeOut = 0;  // fade lengths in frames; 0 where a neighbour carries on the same audio
    int64_t plainFrom = 0, plainTo = 0;   // tape frames [from, to) that need no fade and lie inside the take
    float scale = 0.f;                // region gain / 32768
};

// Search margins for one clip, so the renderer need not look at every note in every block.
struct ClipAux {
    int64_t content = 0;   // ticks that repeat: loopLength when the clip loops, else its length
    int32_t before = 0;    // a note may sound this many ticks after its written start (swing, micro, ratchets)
    int32_t after = 0;     // ... or this many ticks before it (negative micro)
    int32_t longest = 0;   // the longest note, in ticks: how far before the tape position a note
                           // that is still sounding can have started (for playing backwards)
    bool moves = false;    // some of its lanes are moves (model/automation.h) ...
    std::vector<uint8_t> plays;   // ... and which: one per lane, 1 for a move whose module is in its slot
    // Wave 12: a clip that follows the chord lane, and the chord it was written against taken apart.
    FollowMode follow = FollowMode::Off;
    ChordHarmony written;
};

struct TrackSnap {
    std::shared_ptr<const TrackLane> lane;   // never null; no null clips; toys as the notes they play (audio/toy_play.h)
    std::vector<ClipAux> clips;              // one per lane->clips entry
    std::vector<RegionPlay> regions;         // sorted by start; regions without audio are left out
    ModuleState instrument;                  // module id, starting parameter values, on flag, depths
    std::shared_ptr<const ModuleData> instrumentData;   // what the instrument keeps besides (audio/module_data.h); may be null
    std::array<ModuleState, 2> fx;
    ModuleState mod;                         // the modulation source (engines/module.h, Modulator)
    ModuleState modB;                        // the second source, which can also move the first
    std::shared_ptr<const ModuleData> modData, modDataB;   // what the sources keep besides; may be null
    Strip strip;
    // Wave 12, for a track that plays the chord lane: its part, as one clip (model/lane_part.h) in
    // a list of its own, with its aux; empty otherwise.
    std::vector<std::shared_ptr<const Clip>> laneClip;
    std::vector<ClipAux> laneAux;
    PhrasePtr phrase;                        // the phrase its keys play live (audio/performer.h); may be null
};

struct Snapshot {
    ArrangementPtr arrangement;              // never null
    double bpm = 120.0;
    double framesPerTick = 25.0;
    int sigNum = 4, sigDen = 4;
    float swing = 0.f;

    bool loop = false;                       // as set in the arrangement
    int64_t loopIn = 0, loopOut = 0;         // ticks
    int64_t loopInFrame = 0, loopOutFrame = 0;
    bool loopValid = false;                  // loop is on and long enough to play

    std::vector<ChordHarmony> chords;        // the chord lane taken apart, one per arrangement->chords entry

    MachineSpec machine;                     // a copy; unknown ids fall back to nami.clean
    std::array<TrackSnap, kTracks> tracks;
    Master master;
};

using SnapshotPtr = std::shared_ptr<const Snapshot>;

// Call on the control thread. Takes that are missing from the store play as silence.
SnapshotPtr makeSnapshot(const Project& project, const TakeStore& takes);

// A snapshot of an empty tape: what an engine holds before the first setSnapshot().
SnapshotPtr makeEmptySnapshot();

}  // namespace nr
