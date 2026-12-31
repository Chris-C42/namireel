// SPDX-License-Identifier: GPL-3.0-or-later
#include "model/compare.h"

namespace nr {

namespace {

template <typename T>
bool equalLists(const std::vector<T>& a, const std::vector<T>& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (!equal(a[i], b[i])) return false;
    }
    return true;
}

// Everything in an arrangement except the lanes.
bool sameSettings(const Arrangement& a, const Arrangement& b) {
    return a.bpm == b.bpm && a.sigNum == b.sigNum && a.sigDen == b.sigDen && a.root == b.root &&
           a.scale == b.scale && a.swing == b.swing && a.machine == b.machine && a.character == b.character &&
           a.loop == b.loop &&
           a.loopIn == b.loopIn && a.loopOut == b.loopOut && equalLists(a.chords, b.chords) &&
           equalLists(a.progression, b.progression) && a.markers == b.markers;
}

}  // namespace

bool equal(const Note& a, const Note& b) {
    return a.start == b.start && a.length == b.length && a.pitch == b.pitch &&
           a.velocity == b.velocity && a.chance == b.chance && a.ratchet == b.ratchet &&
           a.micro == b.micro && a.glide == b.glide && a.fixed == b.fixed;
}

bool equal(const AutoPoint& a, const AutoPoint& b) { return a.tick == b.tick && a.value == b.value; }

bool equal(const AutoLane& a, const AutoLane& b) {
    return a.slot == b.slot && a.param == b.param && a.curve == b.curve && a.hold == b.hold && a.module == b.module &&
           equalLists(a.points, b.points);
}

bool equal(const ChordRef& a, const ChordRef& b) {
    return a.root == b.root && a.scale == b.scale && equal(a.chord, b.chord);
}

bool equal(const Clip& a, const Clip& b) {
    return a.id == b.id && a.start == b.start && a.length == b.length &&
           a.loopLength == b.loopLength && a.follow == b.follow && equal(a.written, b.written) && a.drum == b.drum &&
           a.steps == b.steps && equalLists(a.notes, b.notes) && equalLists(a.lanes, b.lanes) && sameToy(a.toy, b.toy);
}

bool equal(const Region& a, const Region& b) {
    return a.id == b.id && a.take == b.take && a.start == b.start && a.offset == b.offset &&
           a.length == b.length && a.gain == b.gain && a.reversed == b.reversed;
}

bool equal(const TrackLane& a, const TrackLane& b) {
    if (a.clips.size() != b.clips.size()) return false;
    for (size_t i = 0; i < a.clips.size(); ++i) {
        const Clip* x = a.clips[i].get();
        const Clip* y = b.clips[i].get();
        if (x == y) continue;
        if (!x || !y || !equal(*x, *y)) return false;
    }
    return equalLists(a.regions, b.regions);
}

bool equal(const Chord& a, const Chord& b) {
    return a.degree == b.degree && a.quality == b.quality && a.extensions == b.extensions &&
           a.voicing == b.voicing && a.octave == b.octave && a.nudge[0] == b.nudge[0] &&
           a.nudge[1] == b.nudge[1] && a.nudge[2] == b.nudge[2] && a.nudge[3] == b.nudge[3];
}

bool equal(const ChordEvent& a, const ChordEvent& b) {
    return a.start == b.start && a.length == b.length && equal(a.chord, b.chord);
}

bool equal(const ModuleState& a, const ModuleState& b) {
    return a.id == b.id && a.on == b.on && a.params == b.params && a.depth == b.depth && a.depthB == b.depthB &&
           a.sample == b.sample && sameKit(a.kit, b.kit) && sameMotion(a.motion, b.motion);
}

bool equal(const Sound& a, const Sound& b) {
    if (!samePerform(a.perform, b.perform)) return false;
    return a.name == b.name && equal(a.instrument, b.instrument) && equal(a.fx[0], b.fx[0]) &&
           equal(a.fx[1], b.fx[1]) && equal(a.mod, b.mod) && equal(a.modB, b.modB) && a.octave == b.octave &&
           a.surface == b.surface;
}

bool equal(const Strip& a, const Strip& b) {
    return a.level == b.level && a.pan == b.pan && a.send[0] == b.send[0] &&
           a.send[1] == b.send[1] && a.mute == b.mute && a.solo == b.solo;
}

bool equal(const Master& a, const Master& b) {
    return equal(a.fx, b.fx) && equal(a.sendFx[0], b.sendFx[0]) && equal(a.sendFx[1], b.sendFx[1]) &&
           a.eq[0] == b.eq[0] && a.eq[1] == b.eq[1] && a.eq[2] == b.eq[2] && a.eq[3] == b.eq[3] &&
           a.drive == b.drive && a.comp[0] == b.comp[0] && a.comp[1] == b.comp[1] && a.comp[2] == b.comp[2] &&
           a.comp[3] == b.comp[3] && a.comp[4] == b.comp[4] && a.sendReturn[0] == b.sendReturn[0] &&
           a.sendReturn[1] == b.sendReturn[1] && a.level == b.level;
}

bool equal(const Arrangement& a, const Arrangement& b) {
    if (!sameSettings(a, b)) return false;
    for (int t = 0; t < kTracks; ++t) {
        const TrackLane* x = a.tracks[t].get();
        const TrackLane* y = b.tracks[t].get();
        if (x == y) continue;
        if (!x || !y || !equal(*x, *y)) return false;
    }
    return true;
}

bool equal(const Project& a, const Project& b) {
    if (a.name != b.name || a.focusTrack != b.focusTrack || a.tapeRate != b.tapeRate ||
        a.metronome != b.metronome || a.nextId != b.nextId) {
        return false;
    }
    if (a.arrangement != b.arrangement) {
        if (!a.arrangement || !b.arrangement || !equal(*a.arrangement, *b.arrangement)) return false;
    }
    for (int t = 0; t < kTracks; ++t) {
        if (!equal(a.sounds[t], b.sounds[t]) || !equal(a.strips[t], b.strips[t])) return false;
        if (!samePhrases(a.phrases[size_t(t)], b.phrases[size_t(t)])) return false;
        for (int k = 0; k < kQuickSlots; ++k) {
            const Sound* x = a.quick[size_t(t)][size_t(k)].get();
            const Sound* y = b.quick[size_t(t)][size_t(k)].get();
            if (x != y && (!x || !y || !equal(*x, *y))) return false;
        }
    }
    return equal(a.master, b.master);
}

bool identical(const Arrangement& a, const Arrangement& b) {
    if (!sameSettings(a, b)) return false;
    for (int t = 0; t < kTracks; ++t) {
        if (a.tracks[t] != b.tracks[t]) return false;
    }
    return true;
}

}  // namespace nr
