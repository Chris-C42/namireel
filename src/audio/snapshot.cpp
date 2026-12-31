// SPDX-License-Identifier: GPL-3.0-or-later
#include "audio/snapshot.h"

#include "model/audio_take.h"

#include <algorithm>

#include "audio/module_data.h"
#include "audio/toy_play.h"
#include "core/slots.h"
#include "model/automation.h"
#include "model/lane_part.h"
#include "model/pattern.h"

namespace nr {

namespace {

constexpr int64_t kMinLoopFrames = 4 * kBlock;   // shorter loops would wrap more than once per block

// Clamps to 0..1; anything that is not a number becomes 0.
float clean01(float v) { return v >= 0.f ? (v <= 1.f ? v : 1.f) : 0.f; }

ModuleState cleanState(const ModuleState& in) {
    ModuleState out = in;
    for (float& v : out.params) v = clean01(v);
    for (float& d : out.depth) d = d >= -1.f ? (d <= 1.f ? d : 1.f) : (d < -1.f ? -1.f : 0.f);   // NaN: 0
    for (float& d : out.depthB) d = d >= -1.f ? (d <= 1.f ? d : 1.f) : (d < -1.f ? -1.f : 0.f);
    return out;
}

Strip cleanStrip(const Strip& in) {
    Strip out = in;
    out.level = clean01(in.level);
    out.pan = clean01(in.pan);
    out.send[0] = clean01(in.send[0]);
    out.send[1] = clean01(in.send[1]);
    return out;
}

// An overdub bakes what a region plays into a new take with the same edge fades.
static_assert(kRegionFadeFrames == kTakeEdgeFadeFrames, "model/audio_take.h must fade as regions play");

bool sameAudioContinues(const RegionPlay& a, const RegionPlay& b) {
    if (a.end != b.start || a.region.take != b.region.take) return false;
    if (a.region.reversed != b.region.reversed || a.region.gain != b.region.gain) return false;
    return a.region.reversed ? b.region.offset + b.region.length == a.region.offset
                             : a.region.offset + a.region.length == b.region.offset;
}

void fillClips(TrackSnap& ts, const Sound& sound) {
    ts.clips.reserve(ts.lane->clips.size());
    for (const std::shared_ptr<const Clip>& cp : ts.lane->clips) {
        const Clip& c = *cp;
        ClipAux aux;
        aux.content = (c.loopLength > 0 && c.loopLength < c.length) ? c.loopLength : c.length;
        // A pattern's ratchets spread across the step (model/pattern.h, ratchetSpan): a repeat
        // can start, and the last end, as far as a step after the note's start.
        const int64_t step = patternStep(c);
        int64_t late = 0, early = 0, longest = 1;
        for (const Note& n : c.notes) {
            const int64_t span = n.ratchet > 1 ? std::max<int64_t>(n.length > 0 ? n.length : 0, step) : 0;
            const int64_t l = (n.micro > 0 ? n.micro : 0) + span;
            const int64_t e = n.micro < 0 ? -(int64_t)n.micro : 0;
            if (l > late) late = l;
            if (e > early) early = e;
            if (n.length > longest) longest = n.length;
            if (span > longest) longest = span;
        }
        aux.longest = (int32_t)std::min<int64_t>(longest, 1 << 30);
        // 121: swing never moves a note later than 120 ticks, plus one tick for rounding.
        aux.before = (int32_t)std::min<int64_t>(late + 121, 1 << 30);
        aux.after = (int32_t)std::min<int64_t>(early + 1, 1 << 30);
        for (const AutoLane& l : c.lanes) aux.moves = aux.moves || (l.curve && !l.points.empty());
        if (aux.moves) {
            aux.plays.reserve(c.lanes.size());
            for (const AutoLane& l : c.lanes)
                aux.plays.push_back(l.curve && !l.points.empty() && l.slot < kSoundSlots && l.param < kParamsPerModule &&
                                    curveAwake(l, slotModule(sound, l.slot)));
        }
        if (c.follow != FollowMode::Off && !c.drum) {
            aux.follow = c.follow;
            aux.written = harmonyOf(c.written);
        }
        ts.clips.push_back(std::move(aux));
    }
}

// The part of a track that plays the chord lane.
void fillLanePart(TrackSnap& ts, const Arrangement& a, const Sound& sound, int track) {
    std::shared_ptr<const Clip> part = lanePart(a, sound.perform, sound.octave, track);
    if (!part) return;
    ClipAux aux;
    aux.content = part->length;
    aux.before = 121;   // the swing, as in fillClips
    aux.after = 1;
    for (const Note& n : part->notes) aux.longest = std::max(aux.longest, n.length);
    ts.laneClip.push_back(std::move(part));
    ts.laneAux.push_back(std::move(aux));
}

void fillRegions(TrackSnap& ts, const TakeStore& takes) {
    for (const Region& r : ts.lane->regions) {
        if (r.length <= 0 || r.take == 0) continue;
        TakePtr take = takes.get(r.take);
        if (!take || take->frames() <= 0) continue;
        RegionPlay p;
        p.region = r;
        if (!(p.region.gain == p.region.gain)) p.region.gain = 1.f;
        p.take = take;
        p.pcm = take->pcm.data();
        p.takeFrames = take->frames();
        p.start = r.start;
        p.end = r.start + r.length;
        p.scale = p.region.gain / 32768.f;
        ts.regions.push_back(std::move(p));
    }
    std::stable_sort(ts.regions.begin(), ts.regions.end(),
                     [](const RegionPlay& a, const RegionPlay& b) { return a.start < b.start; });

    const size_t n = ts.regions.size();
    for (size_t i = 0; i < n; ++i) {
        RegionPlay& p = ts.regions[i];
        const int64_t len = p.region.length;
        const int32_t fade = (int32_t)std::min<int64_t>(kRegionFadeFrames, len / 2);
        // A region cut in two plays through the cut without a dip.
        p.fadeIn = (i > 0 && sameAudioContinues(ts.regions[i - 1], p)) ? 0 : fade;
        p.fadeOut = (i + 1 < n && sameAudioContinues(p, ts.regions[i + 1])) ? 0 : fade;

        // The stretch of tape that maps to frames the take really has.
        const int64_t validFrom = p.region.reversed ? p.start + p.region.offset + len - p.takeFrames
                                                    : p.start - p.region.offset;
        const int64_t validTo = validFrom + p.takeFrames;
        p.plainFrom = std::max(p.start + p.fadeIn, validFrom);
        p.plainTo = std::min(p.end - p.fadeOut, validTo);
        if (p.plainTo < p.plainFrom) p.plainTo = p.plainFrom;
    }
}

std::shared_ptr<const TrackLane> usableLane(const std::shared_ptr<const TrackLane>& lane) {
    static const std::shared_ptr<const TrackLane> kEmptyLane = std::make_shared<TrackLane>();
    if (!lane) return kEmptyLane;
    bool ok = true;
    for (const std::shared_ptr<const Clip>& c : lane->clips)
        if (!c) ok = false;
    if (ok) return lane;
    auto fixed = std::make_shared<TrackLane>();
    for (const std::shared_ptr<const Clip>& c : lane->clips)
        if (c) fixed->clips.push_back(c);
    fixed->regions = lane->regions;
    return fixed;
}

}  // namespace

SnapshotPtr makeSnapshot(const Project& project, const TakeStore& takes) {
    auto snap = std::make_shared<Snapshot>();
    Snapshot& s = *snap;

    s.arrangement = project.arrangement ? project.arrangement : std::make_shared<const Arrangement>();
    const Arrangement& a = *s.arrangement;

    s.bpm = a.bpm > 0.0 ? clamp(a.bpm, kMinBpm, kMaxBpm) : 120.0;
    s.framesPerTick = framesPerTick(s.bpm);
    s.sigNum = a.sigNum > 0 ? a.sigNum : 4;
    s.sigDen = (a.sigDen == 1 || a.sigDen == 2 || a.sigDen == 4 || a.sigDen == 8 || a.sigDen == 16) ? a.sigDen : 4;
    s.swing = clean01(a.swing);

    s.loop = a.loop;
    s.loopIn = a.loopIn;
    s.loopOut = a.loopOut;
    s.loopInFrame = clamp<int64_t>(ticksToFrames(a.loopIn, s.bpm), 0, kTapeFrames);
    s.loopOutFrame = clamp<int64_t>(ticksToFrames(a.loopOut, s.bpm), 0, kTapeFrames);
    s.loopValid = a.loop && s.loopOutFrame - s.loopInFrame >= kMinLoopFrames;

    s.chords.reserve(a.chords.size());
    for (const ChordEvent& e : a.chords) s.chords.push_back(harmonyOf(e.chord, a.root, a.scale));

    const MachineSpec* machine = findMachine(a.machine.c_str());
    s.machine = withCharacter(machine ? *machine : machineAt(0), a.character);   // the amount, baked in

    for (int t = 0; t < kTracks; ++t) {
        TrackSnap& ts = s.tracks[(size_t)t];
        ts.lane = laneAsPlayed(usableLane(a.tracks[(size_t)t]), a, project.sounds[(size_t)t]);   // toys as notes
        fillClips(ts, project.sounds[(size_t)t]);
        fillRegions(ts, takes);
        const Sound& sound = project.sounds[(size_t)t];
        ts.instrument = cleanState(sound.instrument);
        ts.instrumentData = instrumentData(ts.instrument);
        ts.fx[0] = cleanState(sound.fx[0]);
        ts.fx[1] = cleanState(sound.fx[1]);
        ts.mod = cleanState(sound.mod);
        ts.modB = cleanState(sound.modB);
        ts.modData = modulatorData(ts.mod);
        ts.modDataB = modulatorData(ts.modB);
        ts.strip = cleanStrip(project.strips[(size_t)t]);
        fillLanePart(ts, a, sound, t);
        ts.phrase = project.phrases[(size_t)t].current();
    }

    s.master = project.master;
    s.master.fx = cleanState(project.master.fx);
    s.master.sendFx[0] = cleanState(project.master.sendFx[0]);
    s.master.sendFx[1] = cleanState(project.master.sendFx[1]);
    s.master.level = clean01(project.master.level);
    for (float& v : s.master.eq) v = clean01(v);
    for (float& v : s.master.comp) v = clean01(v);
    for (float& v : s.master.sendReturn) v = clean01(v);
    return snap;
}

SnapshotPtr makeEmptySnapshot() {
    Project empty;
    TakeStore none;
    return makeSnapshot(empty, none);
}

}  // namespace nr
