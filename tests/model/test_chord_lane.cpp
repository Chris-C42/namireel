// SPDX-License-Identifier: GPL-3.0-or-later
// The chord lane's edits and what a recording lays on it (model/chord_lane.h).
#include <string>
#include <vector>

#include "doctest.h"
#include "helpers.h"

#include "model/chord_lane.h"
#include "model/compare.h"

using namespace nr;
using namespace nrtest;

namespace {

Chord on(int degree) {
    Chord c;
    c.degree = int8_t(degree);
    return c;
}

ChordEvent event(int degree, int64_t start, int64_t length) {
    ChordEvent e;
    e.start = start;
    e.length = length;
    e.chord = on(degree);
    return e;
}

std::string text(const Arrangement& a) {
    std::string s;
    for (const ChordEvent& e : a.chords) {
        if (!s.empty()) s += " ";
        s += std::to_string(e.chord.degree) + ":" + std::to_string(e.start) + "-" + std::to_string(e.start + e.length);
    }
    return s;
}

ArrangementPtr lane() {
    ArrangementPtr a = insertChordEvent(*emptyArrangement(), event(0, 0, 1000));
    a = insertChordEvent(*a, event(3, 1000, 1000));
    return insertChordEvent(*a, event(4, 3000, 1000));
}

ChordStrike strike(int64_t tick, int degree) {
    ChordStrike s;
    s.tick = tick;
    s.chord = on(degree);
    return s;
}

}  // namespace

TEST_CASE("chord lane: what there is to place") {
    ArrangementPtr a = emptyArrangement();
    CHECK(laneChoices(*a).size() == 7);
    CHECK(choiceOf(*a, laneChoices(*a), on(5)) == 5);
    a = setProgression(*a, {on(5), on(3)});
    REQUIRE(laneChoices(*a).size() == 2);
    CHECK(choiceOf(*a, laneChoices(*a), on(3)) == 1);
    Chord high = on(3);
    high.octave = 1;
    CHECK(choiceOf(*a, laneChoices(*a), high) == 1);
    CHECK(choiceOf(*a, laneChoices(*a), on(1)) == -1);
    CHECK(laneChoices(*setKey(*emptyArrangement(), 0, 9)).size() == 5);   // a pentatonic key has five
}

TEST_CASE("chord lane: ground, length, split") {
    const ArrangementPtr a = lane();
    int64_t from = 0, to = 0;
    laneGround(*a, 2000, 4000, &from, &to);
    CHECK(from == 2000);
    CHECK(to == 3000);
    laneGround(*a, 2000, 500, &from, &to);
    CHECK(to == 2500);
    laneGround(*a, 500, 500, &from, &to);
    CHECK(from == to);

    CHECK(text(*setLaneLength(*a, 1, 1500)) == "0:0-1000 3:1000-2500 4:3000-4000");
    CHECK(text(*setLaneLength(*a, 0, 1500)) == "0:0-1500 3:1500-2000 4:3000-4000");
    CHECK(text(*setLaneLength(*a, 0, 3500)) == "0:0-3500 4:3500-4000");
    CHECK(text(*setLaneLength(*a, 0, 0)) == "0:0-1 3:1000-2000 4:3000-4000");
    CHECK(identical(*a, *setLaneLength(*a, 1, 1000)));
    CHECK(identical(*a, *setLaneLength(*a, 9, 10)));

    CHECK(text(*splitLane(*a, 400)) == "0:0-400 0:400-1000 3:1000-2000 4:3000-4000");
    CHECK(identical(*a, *splitLane(*a, 1000)));
    CHECK(identical(*a, *splitLane(*a, 2500)));
    CHECK(text(*setLaneChord(*a, 2, on(5))) == "0:0-1000 3:1000-2000 5:3000-4000");
    NR_CHECK_VALID(setLaneLength(*a, 2, int64_t(1) << 40));
}

TEST_CASE("chord lane: copy and drop") {
    const ArrangementPtr a = lane();
    const ChordClipboard cb = copyChords(*a, 500, 2500);
    CHECK(cb.ticks == 2000);
    REQUIRE(cb.events.size() == 2);
    CHECK(cb.events[0].start == 0);
    CHECK(cb.events[0].length == 500);
    CHECK(copyChords(*a, 2100, 2900).empty());
    CHECK_FALSE(chordsLandFree(*a, 2500, cb));
    CHECK(chordsLandFree(*a, 4000, cb));
    CHECK(text(*dropChords(*a, 4000, cb)) == "0:0-1000 3:1000-2000 4:3000-4000 0:4000-4500 3:4500-5500");
    // The gap at its end clears what was there, as a drop on a track does.
    CHECK(text(*dropChords(*a, 1500, cb)) == "0:0-1000 3:1000-1500 0:1500-2000 3:2000-3000 4:3500-4000");
    CHECK(identical(*a, *dropChords(*a, 0, ChordClipboard())));
}

TEST_CASE("chord lane: a recorded pass") {
    const ArrangementPtr a = lane();
    // On empty tape each chord lasts until the next.
    CHECK(text(*recordChords(*emptyArrangement(), {strike(0, 0), strike(960, 5), strike(1920, 3)}, 3840, false)) ==
          "0:0-960 5:960-1920 3:1920-3840");
    // Two on one beat: the later. One at or past the end is not laid.
    CHECK(text(*recordChords(*emptyArrangement(), {strike(0, 0), strike(960, 5), strike(960, 3), strike(3840, 1)}, 3840, false)) ==
          "0:0-960 3:960-3840");
    // Replace: from its first chord the pass is what the lane holds.
    CHECK(text(*recordChords(*a, {strike(500, 6)}, 3500, false)) == "0:0-500 6:500-3500 4:3500-4000");
    // Overdub: a chord gives way to the next one there, and takes no more than the one it landed in.
    CHECK(text(*recordChords(*a, {strike(500, 6)}, 3500, true)) == "0:0-500 6:500-1000 3:1000-2000 4:3000-4000");
    CHECK(text(*recordChords(*a, {strike(2000, 6)}, 3500, true)) == "0:0-1000 3:1000-2000 6:2000-3000 4:3000-4000");
    CHECK(identical(*a, *recordChords(*a, {}, 3500, false)));
}
