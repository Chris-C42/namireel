// SPDX-License-Identifier: GPL-3.0-or-later
// Recording in overdub (model/edit.h, recordTake with overdub, wave 7): the same cases as
// test_record_take.cpp, where replace cuts. Notes go into the clip they start on, a clip grows
// for a held note as far as its neighbour, nothing is cut, and empty tape still makes a take.
#include <string>
#include <vector>

#include "helpers.h"
#include "model/compare.h"
#include "model/document.h"
#include "model/pattern.h"

using namespace nr;
using namespace nrtest;

namespace {

const int64_t kBar = 4 * kPPQ;
const int64_t kBeat = kPPQ;

Note at(int64_t tick, int64_t length, int pitch) { return makeNote(int32_t(tick), int32_t(length), pitch); }

ArrangementPtr eightClips(SeqIds& ids, int track = 2) {
    ArrangementPtr a = emptyArrangement();
    for (int i = 0; i < 8; ++i) {
        Clip c = makeClip(uint32_t(10 + i), 2 * i * kBar, 2 * kBar);
        c.notes.push_back(makeNote(0, 240, 60 + i));
        c.notes.push_back(makeNote(int32_t(kBar), 240, 60 + i));
        a = insertClip(*a, track, c, ids);
    }
    NR_REQUIRE_VALID(a);
    return a;
}

const std::vector<std::shared_ptr<const Clip>>& clipsOf(const ArrangementPtr& a, int track) {
    return a->tracks[size_t(track)]->clips;
}

std::string layout(const ArrangementPtr& a, int track) {
    std::string s;
    for (const auto& c : clipsOf(a, track)) {
        if (!s.empty()) s += " ";
        s += std::to_string(c->start / kBeat) + ".." + std::to_string((c->start + c->length) / kBeat) + ":" +
             std::to_string(c->notes.size());
    }
    return s;
}

ArrangementPtr overdub(const ArrangementPtr& a, int track, int64_t from, int64_t to, const std::vector<Note>& notes,
                       std::vector<uint32_t>& take, IdSource& ids) {
    return recordTake(*a, track, from, to, notes, take, ids, true);
}

}  // namespace

TEST_CASE("overdub: eight clips, notes in bars 5 and 6: added into the clip there, nothing cut") {
    SeqIds ids;
    const ArrangementPtr before = eightClips(ids);
    const int64_t tape = tapeLengthTicks(*before);
    std::vector<uint32_t> take;
    const ArrangementPtr after =
        overdub(before, 2, 0, tape, {at(4 * kBar + 480, 240, 72), at(5 * kBar + 960, 480, 74)}, take, ids);
    NR_REQUIRE_VALID(after);
    const auto& b = clipsOf(before, 2);
    const auto& c = clipsOf(after, 2);
    REQUIRE(c.size() == 8);
    for (size_t i = 0; i < 8; ++i) {
        CAPTURE(i);
        if (i != 2) CHECK(c[i] == b[i]);
    }
    // The third clip keeps its id, its place, and its own notes, with the two played added.
    CHECK(c[2]->id == b[2]->id);
    CHECK(c[2]->start == b[2]->start);
    CHECK(c[2]->length == b[2]->length);
    CHECK(c[2]->notes.size() == 4u);
    CHECK(take.empty());   // nothing new on empty tape: no take clip
}

TEST_CASE("overdub: a note beside a split goes into the piece it starts on") {
    SeqIds ids;
    ArrangementPtr a = emptyArrangement();
    Clip left = makeClip(1, 0, 2 * kBar);
    left.notes = {makeNote(0, 240, 60), makeNote(int32_t(kBar + 240), 240, 62)};
    Clip right = makeClip(2, 2 * kBar, 2 * kBar);
    right.notes = {makeNote(0, 240, 64), makeNote(int32_t(kBar), 240, 65)};
    a = insertClip(*insertClip(*a, 0, left, ids), 0, right, ids);
    const int64_t tape = tapeLengthTicks(*a);

    std::vector<uint32_t> take;
    ArrangementPtr b = overdub(a, 0, 0, tape, {at(kBar + 960, 240, 70)}, take, ids);
    NR_REQUIRE_VALID(b);
    CHECK(layout(b, 0) == "0..8:3 8..16:2");
    CHECK(clipsOf(b, 0)[1] == clipsOf(a, 0)[1]);
    b = overdub(a, 0, 0, tape, {at(2 * kBar + 480, 240, 70)}, take, ids);
    CHECK(layout(b, 0) == "0..8:2 8..16:3");
    CHECK(clipsOf(b, 0)[0] == clipsOf(a, 0)[0]);
    // A note of the same pitch at the same place replaces the one there, as in the roll.
    b = overdub(a, 0, 0, tape, {at(2 * kBar, 480, 64)}, take, ids);
    CHECK(layout(b, 0) == "0..8:2 8..16:2");
    CHECK(clipsOf(b, 0)[1]->notes[0].length == 480);
}

TEST_CASE("overdub: a held note makes its clip grow to the end of its bar, but never over a neighbour") {
    SeqIds ids;
    ArrangementPtr a = emptyArrangement();
    a = insertClip(*a, 0, makeClip(1, 4 * kBar, kBar), ids);        // bar 5
    a = insertClip(*a, 0, makeClip(2, 6 * kBar + kBeat, kBar), ids);   // from beat 2 of bar 7
    const int64_t tape = tapeLengthTicks(*a);
    std::vector<uint32_t> take;

    // From beat 4 of bar 5 for two beats: bar 5's clip grows through bar 6.
    ArrangementPtr b = overdub(a, 0, 0, tape, {at(4 * kBar + 3 * kBeat, 2 * kBeat, 70)}, take, ids);
    NR_REQUIRE_VALID(b);
    CHECK(layout(b, 0) == "16..24:1 25..29:0");
    CHECK(clipsOf(b, 0)[0]->notes[0].length == 2 * kBeat);
    // Held for a whole bar more: it would end in bar 7, where the next clip starts on beat 2:
    // the clip stops at it, and so does the note.
    b = overdub(a, 0, 0, tape, {at(4 * kBar + 3 * kBeat, kBar + 3 * kBeat, 70)}, take, ids);
    NR_REQUIRE_VALID(b);
    CHECK(layout(b, 0) == "16..25:1 25..29:0");
    CHECK(clipsOf(b, 0)[0]->notes[0].length == 6 * kBeat);
    CHECK(clipsOf(b, 0)[1] == clipsOf(a, 0)[1]);
    // A later note that starts in the grown part goes into the clip too, and may grow it on.
    b = overdub(a, 0, 0, tape, {at(4 * kBar + 3 * kBeat, 2 * kBeat, 70), at(5 * kBar + 2 * kBeat, 3 * kBeat, 71)}, take,
                ids);
    NR_REQUIRE_VALID(b);
    CHECK(layout(b, 0) == "16..25:2 25..29:0");
    CHECK(take.empty());
}

TEST_CASE("overdub: notes on empty tape make a take over their bars, round what is there; passes layer") {
    SeqIds ids;
    ArrangementPtr a = emptyArrangement();
    Clip old = makeClip(1, 4 * kBar + 2 * kBeat, kBar);   // from the middle of bar 5 to the middle of bar 6
    old.notes.push_back(makeNote(0, 240, 60));
    a = insertClip(*a, 0, old, ids);
    const int64_t tape = tapeLengthTicks(*a);
    std::vector<uint32_t> take;

    // Bar 5, before the clip: a take over the free part of bar 5 only.
    ArrangementPtr p1 = overdub(a, 0, 0, tape, {at(4 * kBar + 240, 240, 70)}, take, ids);
    NR_REQUIRE_VALID(p1);
    CHECK(layout(p1, 0) == "16..18:1 18..22:1");
    REQUIRE(take.size() == 1);
    const uint32_t first = take[0];
    CHECK(clipsOf(p1, 0)[1] == clipsOf(a, 0)[0]);   // the old clip is not touched

    // A held note on empty tape stops at the next clip.
    std::vector<uint32_t> other;
    ArrangementPtr q = overdub(a, 0, 0, tape, {at(4 * kBar + kBeat, 3 * kBeat, 72)}, other, ids);
    CHECK(layout(q, 0) == "16..18:1 18..22:1");
    CHECK(clipsOf(q, 0)[0]->notes[0].length == kBeat);

    // Pass 2: bar 5 again (into the take), the old clip (into it), and bar 8 (a second take clip).
    ArrangementPtr p2 = overdub(p1, 0, 0, tape,
                                {at(4 * kBar + 480, 240, 73), at(5 * kBar, 240, 74), at(7 * kBar + 240, 240, 75)}, take, ids);
    NR_REQUIRE_VALID(p2);
    CHECK(layout(p2, 0) == "16..18:2 18..22:2 28..32:1");
    CHECK(take.size() == 2);
    CHECK(take[0] == first);
    // A pass with nothing played changes nothing.
    CHECK(identical(*overdub(p2, 0, 0, tape, {}, take, ids), *p2));
}

TEST_CASE("overdub: patterns fold, a punch limits it, and a loop takes what was heard in it") {
    SeqIds ids;
    ArrangementPtr a = emptyArrangement();
    uint32_t pat = 0;
    a = addPattern(*a, 0, 4 * kBar, 8, ids, &pat);   // half a bar
    Clip looped = makeClip(5, 6 * kBar, 4 * kBar);
    looped.loopLength = int32_t(kBar);                 // a plain loop of one bar, four times
    looped.notes.push_back(makeNote(0, 240, 50));
    a = insertClip(*a, 0, looped, ids);
    Clip later = makeClip(6, 12 * kBar, kBar);
    later.notes.push_back(makeNote(0, 240, 52));
    a = insertClip(*a, 0, later, ids);
    NR_REQUIRE_VALID(a);
    const int64_t tape = tapeLengthTicks(*a);

    std::vector<uint32_t> take;
    const ArrangementPtr b = overdub(a, 0, 0, tape,
                                     {at(4 * kBar + 250, 240, 70),          // on the pattern: folded onto step 2
                                      at(8 * kBar + kBeat, 240, 71)},       // the loop's third pass: its beat 2
                                     take, ids);
    NR_REQUIRE_VALID(b);
    const auto& c = clipsOf(b, 0);
    REQUIRE(c.size() == 3);
    CHECK(c[0]->id == pat);
    CHECK(c[0]->notes[0].start == kPatternStepTicks);
    CHECK(c[1]->length == 4 * kBar);   // a loop does not grow, and keeps its loop
    REQUIRE(c[1]->notes.size() == 2u);
    CHECK(c[1]->notes[1].start == kBeat);

    // A punch over bar 13: the note in it goes into the clip there; one outside does nothing.
    const ArrangementPtr d = overdub(a, 0, 12 * kBar, 13 * kBar,
                                     {at(12 * kBar + 480, 4 * kBar, 72), at(14 * kBar, 240, 73)}, take, ids);
    NR_REQUIRE_VALID(d);
    const auto& e = clipsOf(d, 0);
    REQUIRE(e.size() == 3);
    CHECK(e[2]->notes.size() == 2u);
    CHECK(e[2]->length == kBar);   // the punch's end holds it: no growing past the selection
}

TEST_CASE("overdub: undo brings back everything, the very same clips") {
    Document doc;
    SeqIds setup;
    REQUIRE(doc.commit("clips", eightClips(setup)));
    const ArrangementPtr original = doc.project().arrangement;
    const int64_t tape = tapeLengthTicks(doc.arrangement());
    std::vector<uint32_t> take;
    REQUIRE(doc.commit("record", recordTake(doc.arrangement(), 2, 0, tape, {at(4 * kBar, 240, 70)}, take, doc, true)));
    REQUIRE(doc.commit("record", recordTake(doc.arrangement(), 2, 0, tape, {at(5 * kBar, 240, 71), at(9 * kBar, 240, 72)},
                                            take, doc, true)));
    CHECK(layout(doc.project().arrangement, 2) == "0..8:2 8..16:2 16..24:4 24..32:2 32..40:3 40..48:2 48..56:2 56..64:2");
    REQUIRE(doc.undo());
    REQUIRE(doc.undo());
    CHECK(doc.project().arrangement == original);
    const auto& c = clipsOf(doc.project().arrangement, 2);
    for (size_t i = 0; i < 8; ++i) CHECK(c[i] == clipsOf(original, 2)[i]);
}
