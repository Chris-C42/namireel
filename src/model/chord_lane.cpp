// SPDX-License-Identifier: GPL-3.0-or-later
#include "model/chord_lane.h"

#include <algorithm>

#include "model/chord_follow.h"
#include "model/compare.h"
#include "model/music.h"

namespace nr {

namespace {

ArrangementPtr same(const Arrangement& a) { return std::make_shared<Arrangement>(a); }

}  // namespace

std::vector<Chord> laneChoices(const Arrangement& a) {
    if (!a.progression.empty()) return a.progression;
    std::vector<Chord> out;
    for (int d = 0; d < std::min(7, scaleSize(a.scale)); ++d) {
        Chord c;
        c.degree = int8_t(d);
        out.push_back(c);
    }
    return out;
}

int choiceOf(const Arrangement& a, const std::vector<Chord>& choices, const Chord& chord) {
    for (size_t i = 0; i < choices.size(); ++i)
        if (equal(choices[i], chord)) return int(i);
    for (size_t i = 0; i < choices.size(); ++i)
        if (sameHarmony(choices[i], chord, a.root, a.scale)) return int(i);
    return -1;
}

int laneIndexAt(const Arrangement& a, int64_t tick) {
    const ChordEvent* e = chordEventAt(a, tick);
    return e ? int(e - a.chords.data()) : -1;
}

void laneGround(const Arrangement& a, int64_t tick, int64_t length, int64_t* from, int64_t* to) {
    *from = *to = tick;
    if (tick < 0 || length <= 0 || laneIndexAt(a, tick) >= 0) return;
    int64_t end = std::min(tick + length, tapeLengthTicks(a));
    for (const ChordEvent& e : a.chords)
        if (e.start > tick) end = std::min(end, e.start);
    if (end > tick) *to = end;
}

ArrangementPtr setLaneChord(const Arrangement& a, int index, const Chord& chord) {
    if (index < 0 || size_t(index) >= a.chords.size()) return same(a);
    auto out = std::make_shared<Arrangement>(a);
    out->chords[size_t(index)].chord = chord;
    return out;
}

ArrangementPtr setLaneLength(const Arrangement& a, int index, int64_t length) {
    if (index < 0 || size_t(index) >= a.chords.size()) return same(a);
    ChordEvent e = a.chords[size_t(index)];
    length = clamp<int64_t>(length, 1, tapeLengthTicks(a) - e.start);
    if (length == e.length) return same(a);
    const ArrangementPtr without = eraseChordRange(a, e.start, e.start + e.length);
    e.length = length;
    return insertChordEvent(*without, e);
}

ArrangementPtr splitLane(const Arrangement& a, int64_t tick) {
    const int i = laneIndexAt(a, tick);
    if (i < 0 || a.chords[size_t(i)].start == tick) return same(a);
    ChordEvent right = a.chords[size_t(i)];
    right.length = right.start + right.length - tick;
    right.start = tick;
    return insertChordEvent(a, right);
}

ChordClipboard copyChords(const Arrangement& a, int64_t from, int64_t to) {
    ChordClipboard out;
    if (to <= from) return out;
    out.ticks = to - from;
    for (const ChordEvent& e : a.chords) {
        const int64_t s = std::max(e.start, from), end = std::min(e.start + e.length, to);
        if (end <= s) continue;
        ChordEvent part = e;
        part.start = s - from;
        part.length = end - s;
        out.events.push_back(part);
    }
    return out;
}

bool chordsLandFree(const Arrangement& a, int64_t at, const ChordClipboard& clipboard) {
    if (clipboard.empty()) return true;
    for (const ChordEvent& e : a.chords)
        if (e.start < at + clipboard.ticks && e.start + e.length > at) return false;
    return true;
}

ArrangementPtr dropChords(const Arrangement& a, int64_t at, const ChordClipboard& clipboard) {
    if (clipboard.empty()) return same(a);
    ArrangementPtr out = eraseChordRange(a, at, at + clipboard.ticks);
    for (ChordEvent e : clipboard.events) {
        e.start += at;
        out = insertChordEvent(*out, e);
    }
    return out;
}

std::vector<ChordEvent> struckChords(const std::vector<ChordStrike>& strikes, int64_t end) {
    std::vector<ChordEvent> out;
    for (const ChordStrike& s : strikes) {
        if (s.tick >= end) continue;
        while (!out.empty() && out.back().start >= s.tick) out.pop_back();
        if (!out.empty()) out.back().length = s.tick - out.back().start;
        ChordEvent e;
        e.start = s.tick;
        e.length = end - s.tick;
        e.chord = s.chord;
        out.push_back(e);
    }
    return out;
}

ArrangementPtr recordChords(const Arrangement& a, const std::vector<ChordStrike>& strikes, int64_t end, bool overdub) {
    ArrangementPtr out = same(a);
    for (ChordEvent e : struckChords(strikes, end)) {
        if (overdub) {
            // The chord it lands in gives way from here to its own end; the next one there stays.
            const int in = laneIndexAt(a, e.start);
            int64_t stop = e.start + e.length;
            for (size_t i = 0; i < a.chords.size(); ++i)
                if (a.chords[i].start > e.start) stop = std::min(stop, a.chords[i].start);
            if (in >= 0) stop = std::min(stop, a.chords[size_t(in)].start + a.chords[size_t(in)].length);
            e.length = stop - e.start;
        }
        out = insertChordEvent(*out, e);
    }
    return out;
}

}  // namespace nr
