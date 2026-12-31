// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/rooms/clip_row.h"

#include <cstdio>

#include "model/chord_follow.h"
#include "model/chord_play.h"
#include "model/music.h"

namespace nr {

namespace {

// The first of the clips that follows, or the first there is: what the cells show.
const Clip* shown(const Arrangement& a, const ClipRow::Clips& clips) {
    const Clip* first = nullptr;
    for (uint32_t id : clips) {
        const ClipHit hit = clipById(a, id);
        if (!hit) continue;
        const Clip* c = a.tracks[size_t(hit.track)]->clips[size_t(hit.index)].get();
        if (c->follow != FollowMode::Off) return c;
        if (!first) first = c;
    }
    return first;
}

bool mixedModes(const Arrangement& a, const ClipRow::Clips& clips) {
    int seen = -1;
    for (uint32_t id : clips) {
        const ClipHit hit = clipById(a, id);
        if (!hit) continue;
        if (seen >= 0 && seen != int(hit.clip->follow)) return true;
        seen = int(hit.clip->follow);
    }
    return false;
}

int placeOf(const Arrangement& a, const std::vector<Chord>& list, const ChordRef& ref) {
    if (ref.root != a.root || ref.scale != a.scale) return -1;   // written in another key
    for (size_t i = 0; i < list.size(); ++i)
        if (sameHarmony(list[i], ref.chord, a.root, a.scale)) return int(i);
    return -1;
}

int64_t runOf(const ClipRow::Clips& clips, int hue) {
    int64_t h = hue + 1;
    for (uint32_t id : clips) h = h * 1000003 + id;
    return h & 0x3FFFFFFFFFFF;
}

}  // namespace

bool trackPlaysPads(const Studio& s, int track) {
    if (track < 0 || track >= kTracks) return false;
    const ModuleState& m = s.doc.project().sounds[size_t(track)].instrument;
    const ModuleInfo* info = m.id.empty() ? nullptr : s.registry.find(m.id.c_str());
    return info && info->kind == ModuleKind::Drum;
}

CellInfo ClipRow::cell(const Studio& s, const Clips& clips, int hue) const {
    CellInfo c;
    if (hue > 1) return c;
    const Clip* clip = shown(s.arr(), clips);
    if (hue == 0) {
        c.name = "follow chords";
        c.steps = kFollowModes;
        c.inactive = !clip;
    } else {
        c.name = "written on";
        c.steps = 2;   // stepped; how many there are is worked out when it moves
        c.inactive = !clip || clip->follow == FollowMode::Off;
    }
    return c;
}

float ClipRow::norm(const Studio& s, const Clips& clips, int hue) const {
    const Clip* c = shown(s.arr(), clips);
    if (!c) return 0.f;
    if (hue == 0) return float(int(c->follow)) / float(kFollowModes - 1);
    if (c->follow == FollowMode::Off) return 0.f;
    const std::vector<Chord> list = writtenChoices(s.arr());
    const int at = placeOf(s.arr(), list, c->written);
    return at > 0 && list.size() > 1 ? float(at) / float(list.size() - 1) : 0.f;
}

std::string ClipRow::text(const Studio& s, const Clips& clips, int hue) const {
    const Clip* c = shown(s.arr(), clips);
    if (!c) return "no clip";
    if (hue == 0) return mixedModes(s.arr(), clips) ? "mixed" : followName(c->follow);
    if (c->follow == FollowMode::Off) return "-";
    return chordName(c->written.chord, c->written.root, c->written.scale);
}

bool ClipRow::step(Studio& s, const Clips& clips, int hue, int steps) {
    if (hue > 1 || steps == 0) return false;
    if (!shown(s.arr(), clips)) {
        s.say("no clip here that can follow");
        return false;
    }
    if (s.refusedWhileLocked()) return false;
    const Clip* now = shown(s.arr(), clips);
    char buf[64];
    if (hue == 0) {
        const int mode = clamp(int(now->follow) + steps, 0, kFollowModes - 1);
        const Arrangement& base = run_.base(s, runOf(clips, 0));
        if (!run_.put(s, "follow chords", setFollow(base, clips, FollowMode(mode)))) return false;
        const Clip* c = shown(s.arr(), clips);
        if (mode == 0) {
            s.say(clips.size() == 1 ? "follow off: as written" : "follow off");
        } else {
            std::snprintf(buf, sizeof buf, "follow %s, written on %s", followName(FollowMode(mode)),
                          c ? chordName(c->written.chord, c->written.root, c->written.scale).c_str() : "");
            s.say(buf);
        }
        return true;
    }
    if (now->follow == FollowMode::Off) {
        s.say("the clip does not follow the chords");
        return false;
    }
    const std::vector<Chord> list = writtenChoices(s.arr());
    const int n = int(list.size());
    int at = placeOf(s.arr(), list, now->written);
    at = at < 0 ? 0 : ((at + steps) % n + n) % n;
    ChordRef ref;
    ref.chord = list[size_t(at)];
    ref.root = s.arr().root;
    ref.scale = s.arr().scale;
    const Arrangement& base = run_.base(s, runOf(clips, 1));
    if (!run_.put(s, "written on", setWrittenChord(base, clips, ref))) return false;
    std::snprintf(buf, sizeof buf, "written on %s", chordName(ref.chord, ref.root, ref.scale).c_str());
    s.say(buf);
    return true;
}

}  // namespace nr
