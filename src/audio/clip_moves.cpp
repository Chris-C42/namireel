// SPDX-License-Identifier: GPL-3.0-or-later
// A clip's moves in the renderer (model/automation.h), and the hand that records them.
//
// Each block, after the pattern locks and before the track's clip notes, moveParams() finds the
// clip under the tape where the block ends and sends the value each of its moves has there. Read
// at that place and sent before the notes, a move that jumps with a step is there when the step's
// notes start, as a lock is. A selector's move goes from point to point and never in between.
//
// What a parameter is told, the first of these that applies:
//   1. where a hand holds it (Renderer::holdParam, while a move is being recorded);
//   2. a pattern step's lock on it (audio/pattern_locks.cpp);
//   3. the move of the clip under the tape, if its module is in the slot (Snapshot says which are);
//   4. the sound's own value, which a knob turned meanwhile changes for afterwards.
// Modulation acts on top of any of them, so a move of a modulated parameter moves the middle of
// its swing. A move of a modulation source's own parameter takes the place of that source's
// setting, and B's depth on A acts on it (ModTrack::baseA).
//
// Everything happens on block edges and depends only on the tape position, so the output does not
// depend on the device's buffers or on the thread count. Nothing here allocates or locks.
#include <cmath>

#include "audio/renderer.h"
#include "model/automation.h"

namespace nr {

namespace {

// Index of the clip covering a tick, or -1.
int clipUnder(const TrackLane& lane, double tick) {
    int lo = 0, hi = (int)lane.clips.size();   // the first clip that starts after the tick
    while (lo < hi) {
        const int mid = (lo + hi) / 2;
        if ((double)lane.clips[(size_t)mid]->start <= tick) lo = mid + 1;
        else hi = mid;
    }
    if (lo == 0) return -1;
    const Clip& c = *lane.clips[(size_t)lo - 1];
    return tick < (double)(c.start + c.length) ? lo - 1 : -1;
}

}  // namespace

void Renderer::moveParams(int track, bool running, double tick) {
    TrackState& st = tracks_[track];
    const TrackSnap& ts = snap_->tracks[(size_t)track];
    uint32_t now[kSoundSlots] = {};
    float source[kModSources][kParamsPerModule] = {};
    bool any = false;

    const int ci = running && !ts.lane->clips.empty() ? clipUnder(*ts.lane, tick) : -1;
    if (ci >= 0 && ts.clips[(size_t)ci].moves) {
        const Clip& c = *ts.lane->clips[(size_t)ci];
        const ClipAux& aux = ts.clips[(size_t)ci];
        double local = tick - (double)c.start;
        if (local < 0.0) local = 0.0;
        if (aux.content > 0 && aux.content < c.length) local = std::fmod(local, (double)aux.content);
        for (size_t i = 0; i < c.lanes.size(); ++i) {
            if (!aux.plays[i]) continue;
            const AutoLane& lane = c.lanes[i];
            const uint32_t bit = 1u << lane.param;
            if ((st.held[lane.slot] | now[lane.slot]) & bit) continue;
            if (lane.slot < 3 && (st.slots[lane.slot].locked & bit)) continue;
            const float raw = laneValueAtTime(lane, local);
            if (!(raw >= 0.f)) continue;   // kNoLock: the sound's own value here
            const float v = raw <= 1.f ? raw : 1.f;
            now[lane.slot] |= bit;
            any = true;
            if (lane.slot >= kSlotMod) {
                source[lane.slot - kSlotMod][lane.param] = v;
                continue;
            }
            SlotState& sl = st.slots[lane.slot];
            if ((sl.valid & bit) && v != sl.sent[lane.param]) {
                sendParam(track, lane.slot, lane.param, v);
                sl.sent[lane.param] = v;
            }
        }
    }
    for (int slot = 0; slot < kSoundSlots; ++slot) {
        for (uint32_t bits = st.held[slot]; bits; bits &= bits - 1u) {
            int i = 0;
            while (!(bits & (1u << i))) ++i;
            const uint32_t bit = 1u << i;
            const float v = st.heldAt[slot][i];
            now[slot] |= bit;
            any = true;
            if (slot >= kSlotMod) {
                source[slot - kSlotMod][i] = v;
                continue;
            }
            SlotState& sl = st.slots[slot];
            if ((sl.valid & bit) && v != sl.sent[i]) {
                sendParam(track, slot, i, v);
                sl.sent[i] = v;
            }
        }
    }

    for (int slot = 0; slot < 3; ++slot) {
        SlotState& sl = st.slots[slot];
        sl.autoNow |= now[slot];   // so automate() and the snapshots leave the parameter alone
        // What moved in the last block and does not in this one goes back to the sound's own
        // value, before the notes of this block too, unless a lock has it now.
        const uint32_t ended = sl.curved & ~now[slot] & ~sl.locked;
        for (uint32_t bits = ended; bits; bits &= bits - 1u) {
            int i = 0;
            while (!(bits & (1u << i))) ++i;
            if (!(sl.valid & (1u << i)) || sl.base[i] == sl.sent[i]) continue;
            sendParam(track, slot, i, sl.base[i]);
            sl.sent[i] = sl.base[i];
        }
        sl.curved = now[slot];
    }
    const ModTrack& mt = modTracks_[track];
    if (any || (mt.moved[kModA] | mt.moved[kModB])) {
        moveSource(track, kModA, now[kSlotMod], source[kModA]);
        moveSource(track, kModB, now[kSlotModB], source[kModB]);
    }
}

// The moves of one modulation source's own parameters: `now` says which there are this block.
void Renderer::moveSource(int track, int which, uint32_t now, const float* values) {
    ModTrack& mt = modTracks_[track];
    Modulator* m = which == kModB ? mods_.modB[track] : mods_.mod[track];
    const uint32_t was = mt.moved[which];
    mt.moved[which] = now;
    for (uint32_t bits = was | now; bits; bits &= bits - 1u) {
        int i = 0;
        while (!(bits & (1u << i))) ++i;
        const uint32_t bit = 1u << i;
        const bool on = (now & bit) != 0;
        const float before = mt.move[which][i];
        if (on) mt.move[which][i] = values[i];
        if (on && (was & bit) && before == values[i]) continue;
        if (which == kModA && (mt.maskOnA & bit)) {
            mt.sentOnA[i] = -1.f;   // B moves this one: modulate() sends it from its new middle
            continue;
        }
        const float v = on ? values[i] : (which == kModB ? mt.paramsB[i] : mt.params[i]);
        if (m && paramAt(m->info(), i)) m->setParam(i, v);
    }
}

}  // namespace nr
