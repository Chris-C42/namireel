// SPDX-License-Identifier: GPL-3.0-or-later
// The chord lane in the TAPE room (wave 12): the row above the first track, its edits, and the
// clip's settings on Select + R2. The edits themselves are model/chord_lane.h's; what the buttons do
// on the lane is written at the top of tape_room.h.
#include <algorithm>
#include <cmath>
#include <cstdio>

#include "model/chord_follow.h"
#include "model/chord_lane.h"
#include "model/chord_play.h"
#include "ui/kit/draw.h"
#include "ui/rooms/tape_room.h"

namespace nr {

// ---- the clips an edit of their settings applies to ----

std::vector<uint32_t> TapeRoom::clipsMeant(const Studio& s) const {
    std::vector<uint32_t> out;
    const Arrangement& a = s.arr();
    if (s.tapeSel.on) {
        for (int t = std::max(0, s.tapeSel.trackFrom); t <= s.tapeSel.trackTo && t < kTracks; ++t) {
            if (trackPlaysPads(s, t)) continue;
            for (const std::shared_ptr<const Clip>& c : a.tracks[size_t(t)]->clips)
                if (!c->drum && !c->toy && c->start < s.tapeSel.range.tickEnd && c->start + c->length > s.tapeSel.range.tickStart)
                    out.push_back(c->id);
        }
        return out;
    }
    if (onLane_ || trackPlaysPads(s, s.focus())) return out;
    const ClipHit hit = clipAt(a, s.focus(), playhead(s).tick);
    if (hit && !hit.clip->drum && !hit.clip->toy) out.push_back(hit.clip->id);
    return out;
}

// Select and R2 held together: the band is the clips' settings.
bool TapeRoom::clipRowShows(const Studio& s) const { return s.altRow && s.isHeld(Btn::Select); }

// ---- what is on the lane ----

int TapeRoom::laneIndex(const Studio& s) const { return laneIndexAt(s.arr(), playhead(s).tick); }

// The chord A places next.
Chord TapeRoom::lanePick(const Studio& s) const {
    const std::vector<Chord> list = laneChoices(s.arr());
    return list[size_t(clamp(pick_, 0, int(list.size()) - 1))];
}

std::string TapeRoom::laneName(const Studio& s, const Chord& c) const {
    char buf[32];
    return fullChordName(c, s.arr().root, s.arr().scale, buf, int(sizeof buf));
}

// ---- the lane's two cells: green the chord, white its length ----

CellInfo TapeRoom::laneCell(const Studio& s, int hue) const {
    CellInfo c;
    c.steps = 2;   // stepped: a push a step
    if (hue == 1) {
        c.name = laneIndex(s) >= 0 ? "chord" : "next chord";
    } else {
        c.name = "length";
        c.inactive = laneIndex(s) < 0;
    }
    return c;
}

float TapeRoom::laneNorm(const Studio& s, int hue) const {
    const Arrangement& a = s.arr();
    const int i = laneIndex(s);
    if (hue == 1) {
        const std::vector<Chord> list = laneChoices(a);
        const int at = i >= 0 ? choiceOf(a, list, a.chords[size_t(i)].chord) : pick_;
        return list.size() > 1 ? clamp(float(at) / float(list.size() - 1), 0.f, 1.f) : 0.f;
    }
    return i < 0 ? 0.f : clamp(float(double(a.chords[size_t(i)].length) / double(4 * s.ticksPerBar())), 0.f, 1.f);
}

std::string TapeRoom::laneText(const Studio& s, int hue) const {
    const Arrangement& a = s.arr();
    const int i = laneIndex(s);
    if (hue == 1) return laneName(s, i >= 0 ? a.chords[size_t(i)].chord : lanePick(s));
    if (i < 0) return "-";
    const int64_t length = a.chords[size_t(i)].length, bar = s.ticksPerBar();
    const int64_t beat = int64_t(kPPQ) * 4 / (a.sigDen > 0 ? a.sigDen : 4);
    char buf[32];
    if (length % bar == 0) std::snprintf(buf, sizeof buf, "%d %s", int(length / bar), length == bar ? "bar" : "bars");
    else if (length % beat == 0) std::snprintf(buf, sizeof buf, "%d %s", int(length / beat), length == beat ? "beat" : "beats");
    else std::snprintf(buf, sizeof buf, "%.2f beats", double(length) / double(beat));
    return buf;
}

bool TapeRoom::laneStep(Studio& s, int hue, int steps) {
    if (steps == 0) return false;
    const int i = laneIndex(s);
    if (hue == 1) {
        const std::vector<Chord> list = laneChoices(s.arr());
        const int n = int(list.size());
        if (i < 0) {
            // Nothing here: the chord to place.
            pick_ = ((clamp(pick_, 0, n - 1) + steps) % n + n) % n;
            ear_.play(s, list[size_t(pick_)]);
            return true;
        }
        if (s.refusedWhileLocked()) return false;
        const Chord was = s.arr().chords[size_t(i)].chord;
        const int at = choiceOf(s.arr(), list, was);
        // A chord that is not in the list (shaped, or played) gives way to the list's first or last.
        const int to = at < 0 ? (steps > 0 ? 0 : n - 1) : ((at + steps) % n + n) % n;
        const int64_t start = s.arr().chords[size_t(i)].start;
        const Arrangement& base = laneRun_.base(s, start * 4 + 1);
        if (!laneRun_.put(s, "change chord", setLaneChord(base, laneIndexAt(base, start), list[size_t(to)]))) return false;
        ear_.play(s, list[size_t(to)]);
        return true;
    }
    if (i < 0) {
        s.say("no chord here");
        return false;
    }
    if (s.refusedWhileLocked()) return false;
    // The end goes from grid line to grid line, and never closer than one step to the start.
    const ChordEvent e = s.arr().chords[size_t(i)];
    const int64_t g = gridTicks(s);
    const int64_t end = e.start + e.length;
    int64_t to = steps > 0 ? (end / g + steps) * g : ((end + g - 1) / g + steps) * g;
    to = clamp<int64_t>(to, e.start + std::min(g, e.length), tapeLengthTicks(s.arr()));
    if (to == end) return false;
    const Arrangement& base = laneRun_.base(s, e.start * 4 + 2);
    if (!laneRun_.put(s, "chord length", setLaneLength(base, laneIndexAt(base, e.start), to - e.start))) return false;
    // A playhead that stood in the part taken away comes back onto the chord.
    if (!s.transport && playhead(s).tick >= to) s.locate(s.frameAtTick(to - g > e.start ? to - g : e.start));
    return true;
}

// ---- the buttons ----

// A on empty lane, or with a selection: the next chord of the list goes there.
void TapeRoom::placeChord(Studio& s, bool over) {
    if (s.refusedWhileLocked()) return;
    const Arrangement& a = s.arr();
    ChordEvent e;
    e.chord = lanePick(s);
    if (s.tapeSel.on) {
        e.start = s.tapeSel.range.tickStart;
        e.length = s.tapeSel.range.tickEnd - e.start;
        if (!over && laneBlocked(s)) {
            s.say("in the way: hold to place it over");
            return;
        }
    } else {
        int64_t from = 0, to = 0;
        laneGround(a, edge(s).tick, s.ticksPerBar(), &from, &to);
        if (to <= from) {
            s.say("no room for a chord here");
            return;
        }
        e.start = from;
        e.length = to - from;
    }
    const std::string name = laneName(s, e.chord);
    if (!s.commit(("place " + name).c_str(), insertChordEvent(a, e))) return;
    s.say("place " + name);
    ear_.play(s, e.chord);
    // The kept list goes down in its order: the next press places the next one, after this one.
    if (!s.arr().progression.empty()) pick_ = (pick_ + 1) % int(s.arr().progression.size());
    if (!s.tapeSel.on && !s.transport && !s.live.playing) {
        s.locate(s.frameAtTick(e.start + e.length));
        if (selectHeld_) anchor_ = lastEdge_ = edge(s);
    }
}

bool TapeRoom::laneBlocked(const Studio& s) const {
    return s.tapeSel.on && !copyChords(s.arr(), s.tapeSel.range.tickStart, s.tapeSel.range.tickEnd).empty();
}

// A on a chord: the clock face on it.
void TapeRoom::openClock(Studio& s) {
    s.clockAsked.of = ClockRequest::Of::Lane;
    s.clockAsked.at = playhead(s).tick;
}

// What a copy or a lift takes from the lane: the selection's stretch, or the chord under the playhead.
ChordClipboard TapeRoom::chordsMeant(const Studio& s) const {
    const Arrangement& a = s.arr();
    if (s.tapeSel.on) return s.tapeSel.chords ? copyChords(a, s.tapeSel.range.tickStart, s.tapeSel.range.tickEnd) : ChordClipboard();
    if (!onLane_) return ChordClipboard();
    // The chord the press meant, while its button is down (as pieceMeant).
    const int i = laneIndexAt(a, holdButton_ != Btn::Count && meantChord_ >= 0 ? meantChord_ : playhead(s).tick);
    if (i < 0) return ChordClipboard();
    return copyChords(a, a.chords[size_t(i)].start, a.chords[size_t(i)].start + a.chords[size_t(i)].length);
}

void TapeRoom::liftChord(Studio& s) {
    const Arrangement& a = s.arr();
    const int i = laneIndexAt(a, meantChord_ >= 0 ? meantChord_ : playhead(s).tick);
    if (i < 0 || !copy(s, false)) {
        s.say("no chord here to lift");
        return;
    }
    const ChordEvent e = a.chords[size_t(i)];
    const std::string label = "lift " + laneName(s, e.chord);
    if (s.commit(label.c_str(), eraseChordRange(a, e.start, e.start + e.length))) s.say(label);
}

// ---- the picture ----

// The row between the ruler and the first track: each chord over its stretch, with its name as long
// as there is room for it. On the lane the one under the playhead wears green, which changes it, and
// a white end, which white moves; on empty lane an outline shows what A would place, and where.
void TapeRoom::drawChordLane(Canvas& c, const Studio& s, double pos, double pxPerFrame, float cx, float x0, float x1,
                             float top, float h) {
    const Theme& t = theme();
    const Arrangement& a = s.arr();
    auto X = [&](int64_t tick) { return float(double(cx) + (double(ticksToFrames(tick, a.bpm)) - pos) * pxPerFrame); };
    const int here = onLane_ ? laneIndex(s) : -1;
    char name[40];
    auto chord = [&](int64_t start, int64_t length, const Chord& which, Color fill, Color ink, bool outline) {
        const float a0 = X(start), a1 = X(start + length);
        if (a1 < x0 || a0 > x1) return;
        const float w = a1 - a0;
        const float gap = w >= 6.f ? 0.75f : 0.f;
        if (outline) c.strokeRoundedRect(a0 + 1.f, top + 3.f, std::max(w - 2.f, 1.f), h - 6.f, 4.f, ink, stroke::kHair);
        else c.fillRoundedRect(a0 + gap, top + 2.f, std::max(w - 2.f * gap, 1.f), h - 4.f, w >= 6.f ? 4.f : 0.f, fill);
        // The name starts where the chord does, or at the lane's edge once that has scrolled away.
        const float nx = std::max(a0, x0) + 6.f, room = std::min(a1, x1) - nx - 3.f;
        if (room < 10.f) return;
        fullChordName(which, a.root, a.scale, name, int(sizeof name));
        if (c.textWidth(name, Font::Medium, 14.f) > room) capChordName(which, a.root, a.scale, name, int(sizeof name));
        const float wide = c.textWidth(name, Font::Medium, 14.f);
        if (wide * 0.7f > room) return;
        c.text(nx, top + h * 0.5f + 1.f, name, Font::Medium, wide > room ? 10.f : 14.f, ink, AlignLeft | AlignMiddle);
    };
    const Color fill = mix(t.body, t.neutral, 0.1f);
    for (size_t i = 0; i < a.chords.size(); ++i) {
        const ChordEvent& e = a.chords[i];
        const bool on = int(i) == here;
        chord(e.start, e.length, e.chord, on ? mix(t.body, hueColor(Hue::Green), 0.18f) : fill, on ? hueColor(Hue::Green) : t.neutral, false);
        if (on) {
            const float end = X(e.start + e.length) - 2.5f;
            if (end > x0 && end < x1) c.line(end, top + 4.f, end, top + h - 4.f, hueColor(Hue::White), 3.f, Cap::Butt);
        }
    }
    if (s.rec.on && s.rec.chordLane) {
        for (const ChordEvent& e : s.rec.chords) chord(e.start, e.length, e.chord, mix(t.background, t.record, 0.45f), t.neutral, false);
    } else if (onLane_ && here < 0 && !s.tapeSel.on) {
        int64_t from = 0, to = 0;
        laneGround(a, edge(s).tick, s.ticksPerBar(), &from, &to);
        if (to > from) chord(from, to - from, lanePick(s), fill, hueColor(Hue::Green), true);
    }
}

}  // namespace nr
