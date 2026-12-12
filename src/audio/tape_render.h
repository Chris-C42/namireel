// SPDX-License-Identifier: GPL-3.0-or-later
// Offline passes over the tape besides print (audio/engine.h): a bounce of several tracks onto
// one, and a mix rendered a piece at a time for export. Both drive the same Renderer as the
// realtime engine. Never call any of this on the audio thread.
#pragma once

#include <cstdint>
#include <memory>

#include "audio/renderer.h"
#include "audio/snapshot.h"
#include "engines/registry.h"
#include "model/project.h"
#include "model/takes.h"

namespace nr {

// ---- bounce ----

// The project a bounce onto `toTrack` is rendered from: everything as it is heard (levels,
// pans, mutes, solos, effect slots, sends), except that
//   - the track being bounced to plays nothing, and its solo does not silence the others;
//   - the loop is off, so the range is rendered straight through;
//   - the master's own stages (its effect, EQ, drive, compressor, and level) are set flat: the
//     take will play back through them, and should not go through them twice;
//   - the machine's transport and playback stages are left out for the same reason: the take
//     gets its wobble, hiss, and high-frequency loss when it is played, once.
Project bounceSource(const Project& project, int toTrack);

// Mixes tape frames [frameFrom, frameTo) of bounceSource(project, toTrack) into a new take in
// `out`: through the project's machine's record stage, as a print goes, with a short fade at
// the end. Place the take as a region at frameFrom. The render starts cold at the range's
// start: a note or an echo already ringing there is not in it. Returns 0 when the range is
// empty or nothing in it sounded. `in` and `out` may be the same store.
TakeId bounceRange(const Project& project, const TakeStore& in, const ModuleRegistry& registry, int toTrack,
                   int64_t frameFrom, int64_t frameTo, TakeStore& out);

// A bit for each track other than `toTrack` that is heard (not muted, and soloed when any
// track is) and has a clip or a region inside the range: what a bounce mixes down and then
// mutes.
uint32_t bounceSources(const Project& project, int toTrack, int64_t frameFrom, int64_t frameTo);

// ---- a mix, a piece at a time ----

// One pass over the tape from a frame on. render() gives the next stretch each time it is
// called, in pieces of any size, and the pieces set end to end are exactly what renderMix()
// gives for the same frames: the whole mix at rate 1 with the metronome off, the loop followed
// if the arrangement has it on. A song can so be written to storage without ever being held in
// memory.
class MixPass {
public:
    MixPass(const Project& project, const TakeStore& takes, const ModuleRegistry& registry, int64_t frameFrom);
    // From a snapshot made earlier (makeSnapshot), which holds its takes: for a pass that
    // starts long after the project was looked at, when the take store may hold another tape.
    MixPass(const SnapshotPtr& snapshot, const ModuleRegistry& registry, int64_t frameFrom);
    ~MixPass();
    MixPass(const MixPass&) = delete;
    MixPass& operator=(const MixPass&) = delete;

    void render(float* outInterleaved, int64_t frames);

private:
    std::unique_ptr<Renderer> renderer_;
    float l_[kBlock], r_[kBlock];
    int at_ = kBlock;   // the next unread frame of the block in hand; kBlock = none left
};

// Interleaved float samples to 16-bit, with triangular dither of one step. `noise` carries the
// dither's state from one piece to the next; start it anywhere.
void floatToPcm16(const float* in, int64_t samples, int16_t* out, uint32_t& noise);

// The project with only one track heard: every other track muted and no solos. For a stem.
Project soloedProject(const Project& project, int track);
// A bit for each track that is heard in the mix (mutes and solos) and has anything on it.
uint32_t heardTracks(const Project& project);

}  // namespace nr
