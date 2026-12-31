// SPDX-License-Identifier: GPL-3.0-or-later
// A track that plays the chord lane (model/lane_part.h): the notes written out for it, and what the
// file says about it.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <vector>

#include "doctest.h"

#include "model/chord_play.h"
#include "model/compare.h"
#include "model/edit.h"
#include "model/lane_part.h"
#include "model/music.h"
#include "model/project_io.h"

using namespace nr;

namespace {

constexpr int64_t kBar = 4 * kPPQ;

ChordEvent event(int degree, int64_t start, int64_t length, int voicing = 0) {
    ChordEvent e;
    e.start = start;
    e.length = length;
    e.chord.degree = int8_t(degree);
    e.chord.voicing = int8_t(voicing);
    return e;
}

// I, V, vi, IV in C major at 120, a bar each.
Arrangement fourChords() {
    ArrangementPtr a = emptyArrangement();
    const int degrees[4] = {0, 4, 5, 3};
    for (int i = 0; i < 4; ++i) a = insertChordEvent(*a, event(degrees[i], i * kBar, kBar));
    return *a;
}

PerformSettings playing() {
    PerformSettings p;
    p.playLane = true;
    return p;
}

std::vector<Note> between(const Clip& c, int64_t from, int64_t to) {
    std::vector<Note> out;
    for (const Note& n : c.notes)
        if (n.start >= from && n.start < to) out.push_back(n);
    return out;
}

bool sameNotes(const Clip& a, const Clip& b) {
    if (a.notes.size() != b.notes.size()) return false;
    for (size_t i = 0; i < a.notes.size(); ++i) {
        const Note &x = a.notes[i], &y = b.notes[i];
        if (x.start != y.start || x.length != y.length || x.pitch != y.pitch || x.velocity != y.velocity) return false;
    }
    return true;
}

}  // namespace

TEST_CASE("lane part: none without the setting or without chords; each chord from its start to its end") {
    const Arrangement a = fourChords();
    CHECK_FALSE(bool(lanePart(a, PerformSettings(), 0, 0)));
    CHECK_FALSE(bool(lanePart(*emptyArrangement(), playing(), 0, 0)));
    PerformSettings p = playing();
    p.lead = false;
    const auto part = lanePart(a, p, 0, 0);
    REQUIRE(bool(part));
    CHECK(part->length == 4 * kBar);
    REQUIRE(part->notes.size() == 12);
    const int want[4][3] = {{60, 64, 67}, {67, 71, 74}, {69, 72, 76}, {65, 69, 72}};
    for (int b = 0; b < 4; ++b) {
        const std::vector<Note> notes = between(*part, b * kBar, (b + 1) * kBar);
        REQUIRE(notes.size() == 3);
        for (int i = 0; i < 3; ++i) {
            CHECK(notes[size_t(i)].start == b * kBar);
            CHECK(notes[size_t(i)].length == kBar);
            CHECK(notes[size_t(i)].pitch == want[b][i]);
        }
    }
    // The track's octave moves it.
    const auto low = lanePart(a, p, -1, 0);
    REQUIRE(bool(low));
    CHECK(low->notes[0].pitch == 48);
}

TEST_CASE("lane part: chords lead into one another, and a voicing of its own is kept") {
    ArrangementPtr a = std::make_shared<Arrangement>(fourChords());
    const auto part = lanePart(*a, playing(), 0, 0);
    REQUIRE(bool(part));
    // C E G to B D G: nothing moves further than a tone or so, as the chord surface leads.
    const std::vector<Note> g = between(*part, kBar, 2 * kBar);
    REQUIRE(g.size() == 3);
    CHECK(g[0].pitch == 59);
    CHECK(g[1].pitch == 62);
    CHECK(g[2].pitch == 67);
    a = insertChordEvent(*a, event(4, kBar, kBar, 1));
    const auto own = lanePart(*a, playing(), 0, 0);
    REQUIRE(bool(own));
    const std::vector<Note> first = between(*own, kBar, 2 * kBar);
    REQUIRE(first.size() == 3);
    CHECK(first[0].pitch == 71);   // the first inversion it was given
    CHECK(first[2].pitch == 79);
}

TEST_CASE("lane part: strummed up, down, and each way in turn; a note too late for its chord is left out") {
    const Arrangement a = fourChords();
    PerformSettings p = playing();
    p.lead = false;
    p.strum = StrumMode::Alternate;
    p.strumMs = 50;   // 96 ticks at 120
    const auto part = lanePart(a, p, 0, 0);
    REQUIRE(bool(part));
    const std::vector<Note> up = between(*part, 0, kBar), down = between(*part, kBar, 2 * kBar);
    REQUIRE(up.size() == 3);
    REQUIRE(down.size() == 3);
    for (int i = 0; i < 3; ++i) {
        CHECK(up[size_t(i)].start == 96 * i);
        CHECK(up[size_t(i)].start + up[size_t(i)].length == kBar);
        CHECK(down[size_t(i)].start == kBar + 96 * i);
    }
    CHECK(up[0].pitch < up[2].pitch);
    CHECK(down[0].pitch > down[2].pitch);
    ArrangementPtr brief = insertChordEvent(*emptyArrangement(), event(0, 0, 100));
    const auto cut = lanePart(*brief, p, 0, 0);
    REQUIRE(bool(cut));
    CHECK(cut->notes.size() == 2);
}

TEST_CASE("lane part: the arpeggio steps on the tape's grid and starts again with each chord") {
    PerformSettings p = playing();
    p.lead = false;
    p.arp = ArpMode::UpDown;
    p.arpRate = 1;   // 1/8
    p.arpGate = 50;
    // A chord that starts a sixteenth after the bar, for a bar.
    const ArrangementPtr a = insertChordEvent(*emptyArrangement(), event(0, 240, kBar));
    const auto part = lanePart(*a, p, 0, 0);
    REQUIRE(bool(part));
    // The first with the chord; the next on the first eighth at least a sixteenth later.
    const int starts[9] = {240, 480, 960, 1440, 1920, 2400, 2880, 3360, 3840};
    const int pitches[9] = {60, 64, 67, 64, 60, 64, 67, 64, 60};
    REQUIRE(part->notes.size() == 9);
    for (size_t i = 0; i < 9; ++i) {
        CAPTURE(i);
        CHECK(part->notes[i].start == starts[i]);
        CHECK(part->notes[i].pitch == pitches[i]);
        CHECK(part->notes[i].length == 240);
    }
    // Every pattern keeps to the chord's own notes and ends with it.
    for (ArpMode mode : {ArpMode::Up, ArpMode::Down, ArpMode::UpDown, ArpMode::Random, ArpMode::AsPlayed}) {
        p.arp = mode;
        p.arpOctaves = 3;
        p.arpRate = 5;
        p.arpGate = 100;
        const auto q = lanePart(fourChords(), p, 0, 0);
        REQUIRE(bool(q));
        CHECK(q->notes.size() == 4 * 32);
        int last = -1;
        for (const Note& n : q->notes) {
            const int bar = int(n.start / kBar);
            CHECK(n.start + n.length <= (bar + 1) * kBar);
            if (mode == ArpMode::Random && n.start % kBar != 0) CHECK(n.pitch != last);
            last = n.pitch;
        }
    }
}

TEST_CASE("lane part: slop and the random arpeggio are the same every time, and differ by track") {
    const Arrangement a = fourChords();
    PerformSettings p = playing();
    p.slop = 100;
    const auto one = lanePart(a, p, 0, 2), again = lanePart(a, p, 0, 2), other = lanePart(a, p, 0, 3);
    REQUIRE(bool(one));
    REQUIRE(bool(other));
    CHECK(sameNotes(*one, *again));
    CHECK_FALSE(sameNotes(*one, *other));
    bool late = false, loud = false;
    for (const Note& n : one->notes) {
        CHECK(n.start % kBar <= 48);   // 25 ms at 120
        CHECK(n.velocity >= 77);
        CHECK(n.velocity <= 127);
        late = late || n.start % kBar != 0;
        loud = loud || n.velocity != 102;
    }
    CHECK(late);
    CHECK(loud);
    p.arp = ArpMode::Random;
    CHECK(sameNotes(*lanePart(a, p, 0, 2), *lanePart(a, p, 0, 2)));
}

TEST_CASE("lane part: a whole tape of the fastest arpeggio stays bounded, and what it costs to write") {
    ArrangementPtr a = emptyArrangement();
    Arrangement b = *a;
    b.bpm = 240.0;
    const int64_t tape = tapeLengthTicks(b.bpm);
    for (int64_t at = 0; at + kBar <= tape; at += kBar) b.chords.push_back(event(int(at / kBar) % 7, at, kBar));
    PerformSettings p = playing();
    p.arp = ArpMode::Up;
    p.arpRate = 5;
    const auto t0 = std::chrono::steady_clock::now();
    const auto part = lanePart(b, p, 0, 0);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    REQUIRE(bool(part));
    std::printf("lane part: %zu chords, %zu notes written in %.2f ms\n", b.chords.size(), part->notes.size(), ms);
    CHECK((int)part->notes.size() <= kMaxLanePartNotes);
}

TEST_CASE("lane part: the file: format 5 with the setting on, the old number and nothing new without it") {
    Project p;
    p.arrangement = std::make_shared<Arrangement>(fourChords());
    CHECK(projectFormatFor(p) == 1);
    const std::string before = projectToJson(p);
    CHECK(before.find("perform") == std::string::npos);
    p.sounds[3].perform.marks = false;
    CHECK(projectFormatFor(p) == 1);   // how the keys look is no part of the sound
    p.sounds[3].perform.playLane = true;
    CHECK(projectFormatFor(p) == 5);
    Project back;
    std::string error;
    REQUIRE(projectFromJson(projectToJson(p), &back, &error));
    CHECK(back.sounds[3].perform.playLane);
    CHECK_FALSE(back.sounds[3].perform.marks);
    CHECK_FALSE(back.sounds[2].perform.playLane);
    CHECK(equal(p, back));
    CHECK(playsLaneIn(p, 3, 0, 10));
    CHECK_FALSE(playsLaneIn(p, 3, 4 * kBar, 5 * kBar));
    CHECK_FALSE(playsLaneIn(p, 2, 0, 10));
    CHECK(laneEndTicks(p) == 4 * kBar);
    p.sounds[3].perform.playLane = false;
    CHECK(laneEndTicks(p) == 0);
}

TEST_CASE("lane part: the track's octave places the chords, not the one they were played in") {
    // A chord recorded or kept from a track an octave up carries that octave; the track that plays
    // the lane adds only its own, so nothing counts twice.
    const Arrangement a = fourChords();
    Arrangement high = a;
    for (ChordEvent& e : high.chords) e.chord.octave = 1;
    const auto plain = lanePart(a, playing(), 0, 0), same = lanePart(high, playing(), 0, 0);
    REQUIRE(bool(plain));
    REQUIRE(bool(same));
    CHECK(sameNotes(*plain, *same));
    const auto up = lanePart(high, playing(), 1, 0);
    REQUIRE(bool(up));
    REQUIRE(up->notes.size() == plain->notes.size());
    for (size_t i = 0; i < up->notes.size(); ++i) CHECK(up->notes[i].pitch == plain->notes[i].pitch + 12);
}
