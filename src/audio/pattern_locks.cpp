// SPDX-License-Identifier: GPL-3.0-or-later
// A pattern clip's step locks in the renderer (model/pattern.h).
//
// Each block, before the track's clip notes, lockSteps() finds the pattern under the tape where
// the block ends and sends every lock that step holds. Reading where the block ends means a step
// that starts anywhere in the block has its locks set on the same block edge as its notes, and
// before them, so a note hears its own step's values from its first sample: an instrument that
// takes a value as a note starts (a drum kit's choice, say) plays the locked one. A lock the next
// step does not hold goes back to the sound's own value at once, before that step's notes too.
// Moves on a pattern (AutoLane::curve) come after the locks and leave a locked parameter alone:
// audio/clip_moves.cpp. The lanes of ordinary clips from before there were moves are left to Renderer::automate(), which reads them where the block
// starts, after the notes, as it always has.
//
// A lock is the parameter's base value, as automation is: the renderer keeps it as what it last
// sent the module, so the track's modulation moves it from there, and a knob turned meanwhile is
// kept for afterwards. When the tape stops or leaves the clip, every lock goes. Nothing here
// allocates or locks, and everything happens on block edges, so the output does not depend on
// how the device's callbacks cut the stream.
#include <cmath>

#include "audio/renderer.h"
#include "model/pattern.h"

namespace nr {

namespace {

// The pattern clip covering a tick, or null.
const Clip* patternAt(const TrackLane& lane, double tick) {
    const std::vector<std::shared_ptr<const Clip>>& clips = lane.clips;
    int lo = 0, hi = (int)clips.size();   // the first clip that starts after the tick
    while (lo < hi) {
        const int mid = (lo + hi) / 2;
        if ((double)clips[(size_t)mid]->start <= tick) lo = mid + 1;
        else hi = mid;
    }
    if (lo == 0) return nullptr;
    const Clip& c = *clips[(size_t)lo - 1];
    if (tick >= (double)(c.start + c.length) || !isPattern(c)) return nullptr;
    return &c;
}

// A lock lane's value at a tick inside its loop: that of the last point at or before it. A lock
// lane is flat between its points, and of two points at one tick the later one counts.
float lockValue(const AutoLane& lane, double tick) {
    const std::vector<AutoPoint>& p = lane.points;
    if (tick < (double)p.front().tick) return p.front().value;
    int lo = 0, hi = (int)p.size();   // the first point after the tick
    while (lo < hi) {
        const int mid = (lo + hi) / 2;
        if ((double)p[(size_t)mid].tick <= tick) lo = mid + 1;
        else hi = mid;
    }
    return p[(size_t)lo - 1].value;
}

}  // namespace

void Renderer::lockSteps(int track, bool running, double tick) {
    TrackState& st = tracks_[track];
    uint32_t now[3] = {0, 0, 0};
    const TrackSnap& ts = snap_->tracks[(size_t)track];
    const Clip* c = running && !ts.lane->clips.empty() ? patternAt(*ts.lane, tick) : nullptr;
    if (c && !c->lanes.empty()) {
        double local = tick - (double)c->start;
        if (c->loopLength < c->length) local = std::fmod(local, (double)c->loopLength);
        for (const AutoLane& lane : c->lanes) {
            if (lane.curve || lane.slot > 2 || lane.param >= kParamsPerModule || lane.points.empty()) continue;
            if (st.held[lane.slot] & (1u << lane.param)) continue;   // a hand is on it
            const float v = lockValue(lane, local);
            if (!(v >= 0.f)) continue;   // no lock on this step
            SlotState& sl = st.slots[lane.slot];
            const uint32_t bit = 1u << lane.param;
            now[lane.slot] |= bit;
            sl.autoNow |= bit;   // so automate() does not hand the parameter back meanwhile
            const float x = v <= 1.f ? v : 1.f;
            if ((sl.valid & bit) && x != sl.sent[lane.param]) {
                sendParam(track, lane.slot, lane.param, x);
                sl.sent[lane.param] = x;
            }
        }
    }
    // What the last step held and this one does not goes back to the sound's own value.
    for (int slot = 0; slot < 3; ++slot) {
        SlotState& sl = st.slots[slot];
        const uint32_t ended = sl.locked & ~now[slot];
        if (ended) {
            for (int i = 0; i < kParamsPerModule; ++i) {
                const uint32_t bit = 1u << i;
                if (!(ended & bit) || !(sl.valid & bit) || sl.base[i] == sl.sent[i]) continue;
                sendParam(track, slot, i, sl.base[i]);
                sl.sent[i] = sl.base[i];
            }
        }
        sl.locked = now[slot];
    }
}

}  // namespace nr
