// SPDX-License-Identifier: GPL-3.0-or-later
// Note editing inside a clip.
#include <string>
#include <vector>

#include "doctest.h"

#include "helpers.h"
#include "model/compare.h"
#include "model/edit.h"

using namespace nr;
using namespace nrtest;

namespace {

std::string notes(const Clip& c) {
    std::string s;
    for (const Note& n : c.notes) {
        if (!s.empty()) s += " ";
        s += std::to_string(n.start) + "+" + std::to_string(n.length) + "@" + std::to_string(int(n.pitch));
    }
    return s;
}

bool sortedAndInside(const Clip& c) {
    int32_t previous = 0;
    for (const Note& n : c.notes) {
        if (n.start < previous || n.start < 0 || n.start >= c.length) return false;
        if (n.length < 1 || n.start + n.length > c.length) return false;
        if (n.velocity < 1 || n.velocity > 127 || n.pitch > 127) return false;
        previous = n.start;
    }
    return true;
}

// A clip of 1000 ticks with three notes.
Clip base() {
    Clip c = makeClip(1, 4000, 1000);
    c.notes = {makeNote(0, 100, 60), makeNote(240, 100, 64), makeNote(480, 100, 67)};
    return c;
}

}  // namespace

TEST_CASE("notes: addNote keeps the list sorted and reports the index") {
    const Clip c = base();
    int index = -5;

    Clip d = addNote(c, makeNote(120, 50, 72), &index);
    CHECK(notes(d) == "0+100@60 120+50@72 240+100@64 480+100@67");
    CHECK(index == 1);
    CHECK(notes(c) == "0+100@60 240+100@64 480+100@67");   // the input is not changed

    d = addNote(c, makeNote(900, 50, 72), &index);
    CHECK(index == 3);
    d = addNote(c, makeNote(0, 50, 72), &index);
    CHECK(notes(d) == "0+100@60 0+50@72 240+100@64 480+100@67");   // same start: after what was there
    CHECK(index == 1);

    // Everything but the notes is carried over.
    CHECK(d.id == 1);
    CHECK(d.start == 4000);
    CHECK(d.length == 1000);
}

TEST_CASE("notes: addNote limits a note to the clip and refuses one outside it") {
    const Clip c = base();
    int index = 0;

    Clip d = addNote(c, makeNote(950, 400, 72), &index);
    CHECK(notes(d) == "0+100@60 240+100@64 480+100@67 950+50@72");
    CHECK(index == 3);

    d = addNote(c, makeNote(1000, 10, 72), &index);   // the clip's end is outside
    CHECK(equal(d, c));
    CHECK(index == -1);
    d = addNote(c, makeNote(-1, 10, 72), &index);
    CHECK(equal(d, c));
    CHECK(index == -1);

    Note odd = makeNote(10, -7, 72, 0);
    odd.pitch = 200;
    odd.chance = 250;
    odd.ratchet = 0;
    d = addNote(c, odd, &index);
    REQUIRE(index == 1);
    CHECK(d.notes[1].length == 1);
    CHECK(d.notes[1].velocity == 1);
    CHECK(d.notes[1].pitch == 127);
    CHECK(d.notes[1].chance == 100);
    CHECK(d.notes[1].ratchet == 1);
}

TEST_CASE("notes: adding the same start and pitch replaces the old note") {
    const Clip c = base();
    int index = 0;
    const Clip d = addNote(c, makeNote(240, 30, 64, 50), &index);
    CHECK(notes(d) == "0+100@60 240+30@64 480+100@67");
    CHECK(index == 1);
    CHECK(d.notes[1].velocity == 50);
    // Same start, other pitch: both stay.
    CHECK(notes(addNote(c, makeNote(240, 30, 65))) == "0+100@60 240+100@64 240+30@65 480+100@67");
}

TEST_CASE("notes: removeNote and removeNotes") {
    const Clip c = base();
    CHECK(notes(removeNote(c, 1)) == "0+100@60 480+100@67");
    CHECK(notes(removeNote(c, 0)) == "240+100@64 480+100@67");
    CHECK(equal(removeNote(c, 3), c));
    CHECK(equal(removeNote(c, -1), c));

    CHECK(notes(removeNotes(c, {2, 0})) == "240+100@64");
    CHECK(notes(removeNotes(c, {0, 0, 7, -3})) == "240+100@64 480+100@67");
    CHECK(notes(removeNotes(c, {0, 1, 2})) == "");
    CHECK(equal(removeNotes(c, {}), c));
}

TEST_CASE("notes: moveNote re-sorts and follows the note") {
    const Clip c = base();
    int index = -9;

    Clip d = moveNote(c, 0, 600, 61, &index);
    CHECK(notes(d) == "240+100@64 480+100@67 600+100@61");
    CHECK(index == 2);

    d = moveNote(c, 2, 100, 67, &index);
    CHECK(notes(d) == "0+100@60 100+100@67 240+100@64");
    CHECK(index == 1);

    // Pitch only: the order does not change.
    d = moveNote(c, 1, 240, 30, &index);
    CHECK(notes(d) == "0+100@60 240+100@30 480+100@67");
    CHECK(index == 1);

    // Limited to the clip and to MIDI's range; the length shrinks to fit near the end.
    d = moveNote(c, 0, 5000, 300, &index);
    CHECK(notes(d) == "240+100@64 480+100@67 999+1@127");
    CHECK(index == 2);
    d = moveNote(c, 2, -50, -4, &index);
    CHECK(notes(d) == "0+100@60 0+100@0 240+100@64");
    CHECK(index == 1);

    d = moveNote(c, 9, 0, 60, &index);
    CHECK(equal(d, c));
    CHECK(index == -1);
}

TEST_CASE("notes: length and velocity") {
    const Clip c = base();
    CHECK(notes(setNoteLength(c, 1, 300)) == "0+100@60 240+300@64 480+100@67");
    CHECK(notes(setNoteLength(c, 1, 5000)) == "0+100@60 240+760@64 480+100@67");   // to the clip's end
    CHECK(notes(setNoteLength(c, 1, 0)) == "0+100@60 240+1@64 480+100@67");
    CHECK(notes(setNoteLength(c, 1, -40)) == "0+100@60 240+1@64 480+100@67");
    CHECK(equal(setNoteLength(c, 5, 10), c));

    CHECK(setNoteVelocity(c, 2, 64).notes[2].velocity == 64);
    CHECK(setNoteVelocity(c, 2, 0).notes[2].velocity == 1);
    CHECK(setNoteVelocity(c, 2, 999).notes[2].velocity == 127);
    CHECK(setNoteVelocity(c, 2, 64).notes[0].velocity == 100);
    CHECK(equal(setNoteVelocity(c, -1, 10), c));
}

TEST_CASE("notes: replaceNote sets every field") {
    const Clip c = base();
    Note n = makeNote(300, 20, 70, 90);
    n.chance = 50;
    n.ratchet = 3;
    n.micro = -12;
    n.glide = true;
    int index = 0;
    const Clip d = replaceNote(c, 0, n, &index);
    CHECK(notes(d) == "240+100@64 300+20@70 480+100@67");
    REQUIRE(index == 1);
    CHECK(equal(d.notes[1], n));

    // A replacement that would start outside the clip is refused and the note stays.
    Note outside = makeNote(2000, 20, 70);
    CHECK(equal(replaceNote(c, 0, outside, &index), c));
    CHECK(index == 0);
    CHECK(equal(replaceNote(c, 8, n, &index), c));
    CHECK(index == -1);
}

TEST_CASE("notes: transpose") {
    const Clip c = base();
    CHECK(notes(transposeNotes(c, 12)) == "0+100@72 240+100@76 480+100@79");
    CHECK(notes(transposeNotes(c, -5)) == "0+100@55 240+100@59 480+100@62");
    CHECK(equal(transposeNotes(c, 0), c));

    // Some notes only.
    const std::vector<int> pickTwo = {0, 2};
    CHECK(notes(transposeNotes(c, 1, &pickTwo)) == "0+100@61 240+100@64 480+100@68");
    const std::vector<int> none = {};
    CHECK(equal(transposeNotes(c, 7, &none), c));
    const std::vector<int> bogus = {-1, 50};
    CHECK(equal(transposeNotes(c, 7, &bogus), c));

    // The shift is held back so the top note stops at 127 and the shape survives.
    CHECK(notes(transposeNotes(c, 100)) == "0+100@120 240+100@124 480+100@127");
    CHECK(notes(transposeNotes(c, -100)) == "0+100@0 240+100@4 480+100@7");
    // With a selection, only the selection sets the limit.
    const std::vector<int> low = {0};
    CHECK(notes(transposeNotes(c, 100, &low)) == "0+100@127 240+100@64 480+100@67");
}

TEST_CASE("notes: quantize starts") {
    Clip c = makeClip(1, 0, 960);
    c.notes = {makeNote(10, 50, 60), makeNote(110, 50, 61), makeNote(130, 50, 62), makeNote(350, 50, 63),
               makeNote(480, 50, 64), makeNote(950, 5, 65)};

    // Full strength: every start lands on the grid. 120 is exactly halfway and goes up; the
    // note near the end stays on the last line inside the clip.
    Clip q = quantizeNotes(c, 240, 1.f);
    CHECK(notes(q) == "0+50@60 0+50@61 240+50@62 240+50@63 480+50@64 720+5@65");
    CHECK(sortedAndInside(q));

    Clip half = makeClip(1, 0, 960);
    half.notes = {makeNote(120, 50, 60)};
    CHECK(notes(quantizeNotes(half, 240, 1.f)) == "240+50@60");

    // Half strength: halfway there.
    q = quantizeNotes(c, 240, 0.5f);
    CHECK(notes(q) == "5+50@60 55+50@61 185+50@62 295+50@63 480+50@64 835+5@65");

    // No strength, no grid, or nothing chosen: unchanged.
    CHECK(equal(quantizeNotes(c, 240, 0.f), c));
    CHECK(equal(quantizeNotes(c, 0, 1.f), c));
    CHECK(equal(quantizeNotes(c, -10, 1.f), c));
    CHECK(equal(quantizeNotes(c, 240, 1.f, false, false), c));
    // Strength above 1 behaves as 1.
    CHECK(equal(quantizeNotes(c, 240, 5.f), quantizeNotes(c, 240, 1.f)));

    // Only the chosen notes move, and the list is sorted again afterwards.
    const std::vector<int> chosen = {3};
    q = quantizeNotes(c, 480, 1.f, true, false, &chosen);
    CHECK(notes(q) == "10+50@60 110+50@61 130+50@62 480+50@63 480+50@64 950+5@65");

    // Micro timing shrinks with the strength.
    Clip m = makeClip(1, 0, 960);
    Note pushed = makeNote(250, 50, 60);
    pushed.micro = 40;
    m.notes = {pushed};
    CHECK(quantizeNotes(m, 240, 1.f).notes[0].micro == 0);
    CHECK(quantizeNotes(m, 240, 0.5f).notes[0].micro == 20);
    CHECK(quantizeNotes(m, 240, 1.f, false, true).notes[0].micro == 40);   // lengths only
}

TEST_CASE("notes: quantize lengths") {
    Clip c = makeClip(1, 0, 960);
    c.notes = {makeNote(0, 50, 60), makeNote(100, 200, 61), makeNote(200, 370, 62), makeNote(800, 300, 63)};
    // To the nearest multiple of the grid, but never shorter than one step; and never past
    // the end of the clip.
    Clip q = quantizeNotes(c, 240, 1.f, false, true);
    CHECK(notes(q) == "0+240@60 100+240@61 200+480@62 800+160@63");
    CHECK(sortedAndInside(q));

    q = quantizeNotes(c, 240, 0.5f, false, true);
    CHECK(notes(q) == "0+145@60 100+220@61 200+425@62 800+160@63");

    // Both at once.
    q = quantizeNotes(c, 240, 1.f, true, true);
    CHECK(notes(q) == "0+240@60 0+240@61 240+480@62 720+240@63");
    CHECK(sortedAndInside(q));
}

TEST_CASE("notes: mergeNotes adds a batch, as overdub recording does") {
    const Clip c = base();
    const std::vector<Note> batch = {makeNote(700, 50, 72), makeNote(100, 50, 70), makeNote(240, 10, 64, 33),
                                     makeNote(1500, 10, 80), makeNote(990, 100, 81), makeNote(100, 60, 71)};
    const Clip d = mergeNotes(c, batch);
    // Sorted; the note at 240 with pitch 64 replaced the old one; the one at 1500 is outside;
    // the one at 990 is shortened; two new notes with the same start keep their order.
    CHECK(notes(d) == "0+100@60 100+50@70 100+60@71 240+10@64 480+100@67 700+50@72 990+10@81");
    CHECK(d.notes[3].velocity == 33);
    CHECK(sortedAndInside(d));
    CHECK(equal(mergeNotes(c, {}), c));

    // The same note twice in one batch: the later one wins.
    const std::vector<Note> twice = {makeNote(50, 10, 60, 10), makeNote(50, 20, 60, 20)};
    const Clip e = mergeNotes(c, twice);
    CHECK(notes(e) == "0+100@60 50+20@60 240+100@64 480+100@67");
    CHECK(e.notes[1].velocity == 20);
}

TEST_CASE("notes: setAutoLane adds, replaces, and removes one parameter's automation") {
    const Clip c = base();
    AutoLane lane;
    lane.slot = 1;
    lane.param = 4;
    lane.points = {{800, 0.9f}, {0, 0.1f}, {5000, 2.f}};

    Clip d = setAutoLane(c, lane);
    REQUIRE(d.lanes.size() == 1);
    REQUIRE(d.lanes[0].points.size() == 3);
    CHECK(d.lanes[0].points[0].tick == 0);
    CHECK(d.lanes[0].points[1].tick == 800);
    CHECK(d.lanes[0].points[2].tick == 1000);   // limited to the clip
    CHECK(d.lanes[0].points[2].value == 1.f);    // and to 0..1
    CHECK(notes(d) == notes(c));

    AutoLane other = lane;
    other.param = 5;
    d = setAutoLane(d, other);
    CHECK(d.lanes.size() == 2);

    AutoLane again = lane;
    again.points = {{10, 0.5f}};
    d = setAutoLane(d, again);
    REQUIRE(d.lanes.size() == 2);
    CHECK(d.lanes[0].points.size() == 1);
    CHECK(d.lanes[1].param == 5);

    AutoLane clear = lane;
    clear.points.clear();
    d = setAutoLane(d, clear);
    REQUIRE(d.lanes.size() == 1);
    CHECK(d.lanes[0].param == 5);
    CHECK(equal(setAutoLane(c, clear), c));   // removing what is not there
}

TEST_CASE("notes: edited clips go back into the arrangement through replaceClip") {
    SeqIds ids;
    ArrangementPtr a = insertClip(*emptyArrangement(), 0, base(), ids);
    Clip c = *clipById(*a, 1).clip;
    c = addNote(c, makeNote(700, 100, 72));
    c = transposeNotes(c, 2);
    c = quantizeNotes(c, 240, 1.f);
    c = mergeNotes(c, {makeNote(10, 10, 40), makeNote(999, 10, 41)});
    c = setNoteVelocity(c, 0, 5);
    a = replaceClip(*a, 1, c, ids);
    NR_CHECK_VALID(a);
    CHECK(notes(*clipById(*a, 1).clip) == "0+100@62 10+10@40 240+100@66 480+100@69 720+100@74 999+1@41");
}
