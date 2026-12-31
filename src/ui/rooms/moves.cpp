// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/rooms/moves.h"

#include "core/slots.h"
#include "engines/module.h"
#include "model/pattern.h"

namespace nr {

const ModuleInfo* moduleIn(const Studio& s, int track, int slot) {
    if (track < 0 || track >= kTracks || slot < 0 || slot >= kSoundSlots) return nullptr;
    const std::string& id = slotModule(s.doc.project().sounds[size_t(track)], slot);
    return id.empty() ? nullptr : s.registry.find(id.c_str());
}

bool movable(const ModuleInfo* info, int index) {
    return info && index >= 0 && index < kParamsPerModule && paramAt(*info, index) && !hostCell(*info, index);
}

void moveTargets(const Studio& s, int track, std::vector<MoveTarget>& out) {
    out.clear();
    for (int slot = 0; slot < kSoundSlots; ++slot) {
        const ModuleInfo* info = moduleIn(s, track, slot);
        for (int i = 0; info && i < kParamsPerModule; ++i) {
            if (!movable(info, i)) continue;
            MoveTarget t;
            t.slot = slot;
            t.index = i;
            t.info = info;
            t.param = paramAt(*info, i);
            out.push_back(t);
        }
    }
}

const AutoLane* moveUnderPlayhead(const Studio& s, int track, int slot, int index, ClipHit* clip) {
    if (track < 0 || track >= kTracks) return nullptr;
    const ClipHit hit = clipAt(s.arr(), track, s.playheadTick());
    if (!hit || hit.clip->lanes.empty()) return nullptr;
    if (clip) *clip = hit;
    return findCurve(*hit.clip, slot, index, slotModule(s.doc.project().sounds[size_t(track)], slot));
}

bool clipValue(const Studio& s, int track, int slot, int index, float* value) {
    if (!s.live.playing && !s.live.scrubbing) return false;
    ClipHit hit;
    const AutoLane* lane = moveUnderPlayhead(s, track, slot, index, &hit);
    if (!lane) return false;
    const Clip& c = *hit.clip;
    const int64_t local = clipLocal(c, s.playheadTick());
    float v = slot <= kSlotFx2 && isPattern(c) ? lockAt(c, stepAt(c, local), slot, index) : kNoLock;
    if (v < 0.f) v = laneValueAt(*lane, local);
    if (v < 0.f) return false;
    *value = clamp(v, 0.f, 1.f);
    return true;
}

bool playedValue(const Studio& s, int track, int slot, int index, float* value) {
    if (s.moves && s.moves->heldValue(track, slot, index, value)) return true;
    return clipValue(s, track, slot, index, value);
}

const ModuleState& playedState(const Studio& s, int track, int slot, const ModuleState& own, ModuleState& scratch) {
    // Most of the time there is nothing to look for: no hand on the sound, and no lanes in the clip.
    const ClipHit hit = clipAt(s.arr(), track, s.playheadTick());
    if (!s.rec.on && (!hit || hit.clip->lanes.empty())) return own;
    bool any = false;
    for (int i = 0; i < kParamsPerModule; ++i) {
        float v = 0.f;
        if (!playedValue(s, track, slot, i, &v)) continue;
        if (!any) {
            scratch.params = own.params;
            scratch.depth = own.depth;
            scratch.depthB = own.depthB;
            any = true;
        }
        scratch.params[size_t(i)] = v;
    }
    return any ? scratch : own;
}

bool takingMoves(const Studio& s, int track) { return s.moves && s.moves->takesMoves(track); }

}  // namespace nr
