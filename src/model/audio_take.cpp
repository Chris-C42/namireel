// SPDX-License-Identifier: GPL-3.0-or-later
// See audio_take.h.
#include "model/audio_take.h"

#include <algorithm>
#include <cmath>

#include "model/tape_edit.h"

namespace nr {

namespace {

inline int16_t held(float v) {
    v = v < -32768.f ? -32768.f : (v > 32767.f ? 32767.f : v);
    return (int16_t)std::lrintf(v);
}

}  // namespace

bool mixRegionsInto(const Arrangement& a, const TakeStore& takes, int track, int64_t frameStart,
                    std::vector<int16_t>& pcm, int64_t onlyFrom, int64_t onlyTo) {
    if (track < 0 || track >= kTracks || !a.tracks[(size_t)track]) return false;
    const std::vector<Region>& regions = a.tracks[(size_t)track]->regions;
    const int64_t frames = (int64_t)(pcm.size() / 2);
    const int64_t frameEnd = frameStart + frames;
    bool any = false;
    for (size_t i = 0; i < regions.size(); ++i) {
        const Region& g = regions[i];
        const int64_t gEnd = g.start + g.length;
        if (gEnd <= frameStart || g.start >= frameEnd || g.length <= 0) continue;
        const TakePtr take = takes.get(g.take);
        if (!take) continue;
        any = true;
        const int64_t takeFrames = take->frames();
        const int16_t* src = take->pcm.data();
        // The fades it plays with: none where a neighbour carries on the same audio.
        const int64_t fade = std::min<int64_t>(kTakeEdgeFadeFrames, g.length / 2);
        const int64_t fadeIn = (i > 0 && regionsJoin(regions[i - 1], g)) ? 0 : fade;
        const int64_t fadeOut = (i + 1 < regions.size() && regionsJoin(g, regions[i + 1])) ? 0 : fade;
        const int64_t from = std::max(std::max(g.start, frameStart), onlyFrom);
        const int64_t to = std::min(std::min(gEnd, frameEnd), onlyTo);
        for (int64_t f = from; f < to; ++f) {
            const int64_t k = f - g.start;   // frames into the region
            const int64_t at = g.reversed ? g.offset + g.length - 1 - k : g.offset + k;
            if (at < 0 || at >= takeFrames) continue;
            float gain = g.gain;
            if (k < fadeIn) gain *= ((float)k + 0.5f) / (float)fadeIn;
            const int64_t fromEnd = g.length - 1 - k;
            if (fromEnd < fadeOut) gain *= ((float)fromEnd + 0.5f) / (float)fadeOut;
            int16_t* out = pcm.data() + (f - frameStart) * 2;
            out[0] = held((float)out[0] + (float)src[at * 2] * gain);
            out[1] = held((float)out[1] + (float)src[at * 2 + 1] * gain);
        }
    }
    return any;
}

ArrangementPtr layAudioTake(const Arrangement& a, int track, TakeId take, int64_t frameStart, int64_t frames,
                            bool cutClips, IdSource& ids) {
    // Only what is on the tape.
    int64_t start = frameStart, offset = 0, length = frames;
    if (start < 0) {
        offset = -start;
        length += start;
        start = 0;
    }
    if (start + length > kTapeFrames) length = kTapeFrames - start;
    if (track < 0 || track >= kTracks || take == 0 || length <= 0) return insertRegion(a, -1, Region(), ids);   // unchanged

    ArrangementPtr base;
    const Arrangement* on = &a;
    if (cutClips) {
        // The clips the take covers are in its audio now.
        const TapeRange range = rangeFromFrames(a, start, start + length);
        base = eraseRange(a, track, range, kRangeClips, ids);
        on = base.get();
    }
    Region r;
    r.take = take;
    r.start = start;
    r.offset = offset;
    r.length = length;
    return insertRegion(*on, track, r, ids);
}

}  // namespace nr
