// SPDX-License-Identifier: GPL-3.0-or-later
// The renderer's side of modulation: see audio/modulation.h.
#include "audio/modulation.h"

#include <cmath>

#include "audio/renderer.h"
#include "core/slots.h"

namespace nr {

namespace {

// A source's output held to -1..1; NaN becomes 0.
inline float sourceValue(float v) { return v >= -1.f ? (v <= 1.f ? v : 1.f) : (v < -1.f ? -1.f : 0.f); }

}  // namespace

void ModTrack::hear(const float* left, const float* right, int frames, bool post) {
    float peak = post ? levelPost : levelPre;
    for (int i = 0; i < frames; ++i) {
        const float l = std::fabs(left[i]), r = std::fabs(right[i]);
        peak = l > peak ? l : peak;
        peak = r > peak ? r : peak;
    }
    if (post) levelPost = peak;
    else levelPre = peak;
}

void Renderer::modSetParam(int track, int source, int index, float value) {
    if (track < 0 || track >= kTracks || index < 0 || index >= kParamsPerModule) return;
    const float v = value >= 0.f ? (value <= 1.f ? value : 1.f) : 0.f;
    ModTrack& mt = modTracks_[track];
    if (source == kModB) {
        mt.paramsB[index] = v;
        if (Modulator* m = mods_.modB[track])
            if (paramAt(m->info(), index) && !(mt.moved[kModB] & (1u << index))) m->setParam(index, v);
        return;
    }
    mt.params[index] = v;
    if (mt.moved[kModA] & (1u << index)) return;   // a clip's move has it: the sound's value is for afterwards
    if (mt.maskOnA & (1u << index)) {
        // B moves this one: the next block sends it its new base, moved.
        mt.sentOnA[index] = -1.f;
        return;
    }
    if (Modulator* m = mods_.mod[track])
        if (paramAt(m->info(), index)) m->setParam(index, v);
}

void Renderer::modSync(int track, const TrackSnap& ts, bool swapped, bool swappedB) {
    ModTrack& mt = modTracks_[track];
    TrackState& st = tracks_[track];
    Modulator* m = mods_.mod[track];
    Modulator* mb = mods_.modB[track];

    // The sources' own parameters. A new instance came loaded with them; a parameter of A that
    // B moves is sent again, moved, at the next block.
    for (int i = 0; i < kParamsPerModule; ++i) {
        const float v = ts.mod.params[(size_t)i];
        if (!swapped && v != mt.params[i] && m && paramAt(m->info(), i) && !((mt.maskOnA | mt.moved[kModA]) & (1u << i)))
            m->setParam(i, v);
        mt.params[i] = v;
        const float vb = ts.modB.params[(size_t)i];
        if (!swappedB && vb != mt.paramsB[i] && mb && paramAt(mb->info(), i) && !(mt.moved[kModB] & (1u << i))) mb->setParam(i, vb);
        mt.paramsB[i] = vb;
    }
    // A new instance holds the sound's values: a move in progress is sent to it at the next block.
    if (swapped) mt.moved[kModA] = 0;
    if (swappedB) mt.moved[kModB] = 0;
    if (swapped || swappedB) {
        mt.keys = 0;
        mt.levelPre = mt.levelPost = 0.f;
    }
    mt.active = m && ts.mod.on;
    mt.activeB = mb && ts.modB.on;
    mt.listen = (mt.active && m->wantsLevel()) || (mt.activeB && mb->wantsLevel());
    if (!mt.active) mt.value = 0.f;
    if (!mt.activeB) mt.valueB = 0.f;

    // The targets, from the depths of the three slots. Every one is sent again at the next block.
    uint32_t mask[3] = {0, 0, 0};
    int count = 0;
    for (int slot = 0; slot < 3 && (mt.active || mt.activeB); ++slot) {
        const ModuleState& ms = slot == kSlotInstrument ? ts.instrument : ts.fx[(size_t)(slot - 1)];
        const ModuleInfo* info = nullptr;
        if (slot == kSlotInstrument && mods_.instrument[track]) info = &mods_.instrument[track]->info();
        if (slot != kSlotInstrument && mods_.fx[track][slot - 1]) info = &mods_.fx[track][slot - 1]->info();
        if (!info) continue;
        for (int i = 0; i < kParamsPerModule; ++i) {
            const float d = mt.active ? ms.depth[(size_t)i] : 0.f;
            const float db = mt.activeB ? ms.depthB[(size_t)i] : 0.f;
            if ((d == 0.f && db == 0.f) || !(st.slots[slot].valid & (1u << i))) continue;
            const ParamInfo* p = paramAt(*info, i);
            if (!p || p->curve == ParamCurve::Stepped) continue;   // selectors are never modulated
            ModTarget& t = mt.targets[count++];
            t.slot = (uint8_t)slot;
            t.index = (uint8_t)i;
            t.depth = d;
            t.depthB = db;
            t.sent = -1.f;
            mask[slot] |= 1u << i;
        }
    }
    mt.count = count;

    // What is no longer modulated gets its own value back. (A slot whose module was swapped
    // has a new instance that already has it; telling it again does no harm.)
    for (int slot = 0; slot < 3; ++slot) {
        const uint32_t gone = mt.mask[slot] & ~mask[slot];
        mt.mask[slot] = mask[slot];
        if (!gone) continue;
        for (int i = 0; i < kParamsPerModule; ++i)
            if (gone & (1u << i)) sendParam(track, slot, i, st.slots[slot].sent[i]);
    }
    mt.dirty[0] = mt.dirty[1] = mt.dirty[2] = 0;

    // B moving A's own parameters. Selectors are left alone here too.
    uint32_t onA = 0;
    if (mt.activeB && m) {
        for (int i = 0; i < kParamsPerModule; ++i) {
            const float d = ts.mod.depthB[(size_t)i];
            if (d == 0.f) continue;
            const ParamInfo* p = paramAt(m->info(), i);
            if (!p || p->curve == ParamCurve::Stepped) continue;
            onA |= 1u << i;
            mt.depthOnA[i] = d;
            mt.sentOnA[i] = -1.f;
        }
    }
    const uint32_t goneA = mt.maskOnA & ~onA;
    mt.maskOnA = onA;
    if (goneA && m)
        for (int i = 0; i < kParamsPerModule; ++i)
            if ((goneA & (1u << i)) && paramAt(m->info(), i)) m->setParam(i, mt.baseA(i));
}

void Renderer::modulate(int track, double p0, bool running) {
    ModTrack& mt = modTracks_[track];
    Modulator* m = mods_.mod[track];
    Modulator* mb = mods_.modB[track];
    const bool a = mt.active && m, b = mt.activeB && mb;
    if (!a && !b) {
        mt.keys = 0;
        mt.levelPre = mt.levelPost = 0.f;
        return;
    }
    const Snapshot& s = *snap_;
    ModInput in;
    in.clock.bpm = s.bpm;
    in.clock.beat = p0 / (s.framesPerTick * (double)kPPQ);
    in.clock.playing = running;
    in.clock.tapeRate = rate_;
    in.keys = mt.keys;
    in.levelPre = mt.levelPre;
    in.levelPost = mt.levelPost;
    mt.keys = 0;
    mt.levelPre = mt.levelPost = 0.f;

    // B first, so that what it does to A's own parameters is in A's value for this block.
    float vb = 0.f;
    if (b) {
        vb = sourceValue(mb->tick(in));
        mt.valueB = vb;
        if (m) {
            for (uint32_t bits = mt.maskOnA; bits; bits &= bits - 1u) {
                int i = 0;
                while (!(bits & (1u << i))) ++i;
                const float out = modulatedValue(mt.baseA(i), mt.depthOnA[i], vb);
                if (out == mt.sentOnA[i]) continue;
                m->setParam(i, out);
                mt.sentOnA[i] = out;
            }
        }
    }
    float v = 0.f;
    if (a) {
        v = sourceValue(m->tick(in));
        mt.value = v;
    }

    TrackState& st = tracks_[track];
    for (int k = 0; k < mt.count; ++k) {
        ModTarget& t = mt.targets[k];
        const float base = st.slots[t.slot].sent[t.index];
        // One source alone is sent exactly what one source always was.
        const float out = t.depthB == 0.f ? modulatedValue(base, t.depth, v)
                                          : (t.depth == 0.f ? modulatedValue(base, t.depthB, vb)
                                                            : modulatedValue2(base, t.depth, v, t.depthB, vb));
        if (out == t.sent && !(mt.dirty[t.slot] & (1u << t.index))) continue;
        // Straight to the module: sendParam() is for the renderer's own values.
        if (t.slot == kSlotInstrument) {
            if (mods_.instrument[track]) mods_.instrument[track]->setParam(t.index, out);
        } else if (mods_.fx[track][t.slot - 1]) {
            mods_.fx[track][t.slot - 1]->setParam(t.index, out);
        }
        t.sent = out;
    }
    mt.dirty[0] = mt.dirty[1] = mt.dirty[2] = 0;
}

}  // namespace nr
