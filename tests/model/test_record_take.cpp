// SPDX-License-Identifier: GPL-3.0-or-later
// Recording like tape (model/edit.h, recordTake): a take is its own clip over the bars that hold
// its notes, cutting away only what was there; passes of one recording layer; patterns fold.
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

// A note at a tape tick (recordTake takes absolute starts).
Note at(int64_t tick, int64_t length, int pitch) { return makeNote(int32_t(tick), int32_t(length), pitch); }

// Eight two-bar clips on a track, each holding one note per bar: the tape that was recorded over when the fault was found.
ArrangementPtr eightClips(SeqIds& ids, int track = 2) {
    ArrangementPtr a = emptyArrangement();
    for (int i = 0; i < 8; ++i) {
        Clip c = makeClip(uint32_t(10 + i), 2 * i * kBar, 2 * kBar);
        c.notes.push_back(makeNote(0, 240, 60 + i));
        c.notes.push_back(makeNote(int32_t(kBar), 240, 60 + i));
        a = insertClip(*a, track, c, ids);
    }
    NR_REQUIRE_VALID(a);
    REQUIRE(a->tracks[size_t(track)]->clips.size() == 8);
    return a;
}

const std::vector<std::shared_ptr<const Clip>>& clipsOf(const ArrangementPtr& a, int track) {
    return a->tracks[size_t(track)]->clips;
}

// "start..end:n" for each clip of a track: where it is and how many notes it holds.
std::string layout(const ArrangementPtr& a, int track) {
    std::string s;
    for (const auto& c : clipsOf(a, track)) {
        if (!s.empty()) s += " ";
        s += std::to_string(c->start / kBeat) + ".." + std::to_string((c->start + c->length) / kBeat) + ":" +
             std::to_string(c->notes.size());
    }
    return s;
}

}  // namespace

TEST_CASE("record take: loop over the whole tape, eight clips, notes in bars 5 and 6: only that clip is replaced") {
    SeqIds ids;
    const ArrangementPtr before = eightClips(ids);
    const int64_t tape = tapeLengthTicks(*before);
    std::vector<Note> played = {at(4 * kBar + 480, 240, 72), at(5 * kBar + 960, 480, 74)};
    std::vector<uint32_t> take;

    const ArrangementPtr after = recordTake(*before, 2, 0, tape, played, take, ids);
    NR_REQUIRE_VALID(after);
    const auto& b = clipsOf(before, 2);
    const auto& c = clipsOf(after, 2);
    REQUIRE(c.size() == 8);
    for (size_t i = 0; i < 8; ++i) {
        CAPTURE(i);
        if (i == 2) continue;
        CHECK(c[i] == b[i]);   // the very same objects, not copies
    }
    // The take is a clip of its own over bars 5 and 6, holding only what was played.
    CHECK(c[2] != b[2]);
    CHECK(c[2]->start == 4 * kBar);
    CHECK(c[2]->length == 2 * kBar);
    REQUIRE(c[2]->notes.size() == 2);
    CHECK(c[2]->notes[0].start == 480);
    CHECK(c[2]->notes[0].pitch == 72);
    CHECK(c[2]->notes[1].start == kBar + 960);
    REQUIRE(take.size() == 1);
    CHECK(take[0] == c[2]->id);
    // The other tracks are shared too.
    for (int t = 0; t < kTracks; ++t) {
        if (t != 2) CHECK(after->tracks[size_t(t)] == before->tracks[size_t(t)]);
    }
}

TEST_CASE("record take: a take beside a split cuts only the bar it was played in") {
    SeqIds ids;
    ArrangementPtr a = emptyArrangement();
    Clip left = makeClip(1, 0, 2 * kBar);
    left.notes = {makeNote(0, 240, 60), makeNote(int32_t(kBar + 240), 240, 62)};
    Clip right = makeClip(2, 2 * kBar, 2 * kBar);
    right.notes = {makeNote(0, 240, 64), makeNote(int32_t(kBar), 240, 65)};
    a = insertClip(*insertClip(*a, 0, left, ids), 0, right, ids);
    const int64_t tape = tapeLengthTicks(*a);

    SUBCASE("in the bar before the split") {
        std::vector<uint32_t> take;
        const ArrangementPtr b = recordTake(*a, 0, 0, tape, {at(kBar + 960, 240, 70)}, take, ids);
        NR_REQUIRE_VALID(b);
        CHECK(layout(b, 0) == "0..4:1 4..8:1 8..16:2");
        const auto& c = clipsOf(b, 0);
        CHECK(c[0]->id == 1);
        CHECK(c[0]->notes[0].pitch == 60);   // the left piece keeps its notes outside the cut
        CHECK(c[1]->notes[0].pitch == 70);
        CHECK(c[2] == clipsOf(a, 0)[1]);     // the piece after the split is not touched
    }
    SUBCASE("in the bar after the split") {
        std::vector<uint32_t> take;
        const ArrangementPtr b = recordTake(*a, 0, 0, tape, {at(2 * kBar + 480, 240, 70)}, take, ids);
        NR_REQUIRE_VALID(b);
        CHECK(layout(b, 0) == "0..8:2 8..12:1 12..16:1");
        const auto& c = clipsOf(b, 0);
        CHECK(c[0] == clipsOf(a, 0)[0]);
        CHECK(c[2]->notes[0].pitch == 65);
    }
}

TEST_CASE("record take: a note held across a bar line covers both bars; one that ends on it, one") {
    SeqIds ids;
    ArrangementPtr a = emptyArrangement();
    Clip old = makeClip(1, 4 * kBar, 4 * kBar);
    for (int i = 0; i < 4; ++i) old.notes.push_back(makeNote(int32_t(i * kBar), 240, 60 + i));
    a = insertClip(*a, 0, old, ids);
    const int64_t tape = tapeLengthTicks(*a);

    std::vector<uint32_t> take;
    // From beat 4 of bar 5 for two beats: into bar 6.
    const ArrangementPtr b = recordTake(*a, 0, 0, tape, {at(4 * kBar + 3 * kBeat, 2 * kBeat, 70)}, take, ids);
    NR_REQUIRE_VALID(b);
    CHECK(layout(b, 0) == "16..24:1 24..32:2");
    CHECK(clipsOf(b, 0)[0]->notes[0].length == 2 * kBeat);

    // Ending exactly on the bar line: bar 5 alone.
    take.clear();
    const ArrangementPtr c = recordTake(*a, 0, 0, tape, {at(4 * kBar + 3 * kBeat, kBeat, 70)}, take, ids);
    NR_REQUIRE_VALID(c);
    CHECK(layout(c, 0) == "16..20:1 20..32:3");
}

TEST_CASE("record take: passes of one recording layer, extend, and join; bars not played stay") {
    SeqIds ids;
    const ArrangementPtr start = eightClips(ids, 0);
    const int64_t tape = tapeLengthTicks(*start);
    std::vector<uint32_t> take;

    // Pass 1: bar 5 only. Bar 6, the second half of the same old clip, keeps its note.
    ArrangementPtr p1 = recordTake(*start, 0, 0, tape, {at(4 * kBar + 240, 240, 80)}, take, ids);
    NR_REQUIRE_VALID(p1);
    CHECK(layout(p1, 0) == "0..8:2 8..16:2 16..20:1 20..24:1 24..32:2 32..40:2 40..48:2 48..56:2 56..64:2");
    REQUIRE(take.size() == 1);
    const uint32_t first = take[0];

    // Pass 2: bar 5 again (adds to the take) and bar 6 (newly played: cut there only now).
    ArrangementPtr p2 =
        recordTake(*p1, 0, 0, tape, {at(4 * kBar + 960, 240, 81), at(5 * kBar + 480, 240, 82)}, take, ids);
    NR_REQUIRE_VALID(p2);
    CHECK(layout(p2, 0) == "0..8:2 8..16:2 16..24:3 24..32:2 32..40:2 40..48:2 48..56:2 56..64:2");
    REQUIRE(take.size() == 1);
    CHECK(take[0] == first);
    CHECK(clipsOf(p2, 0)[3] == clipsOf(start, 0)[3]);

    // Pass 3: bar 8, apart from the take: a second take clip.
    ArrangementPtr p3 = recordTake(*p2, 0, 0, tape, {at(7 * kBar, 240, 83)}, take, ids);
    NR_REQUIRE_VALID(p3);
    CHECK(layout(p3, 0) == "0..8:2 8..16:2 16..24:3 24..28:1 28..32:1 32..40:2 40..48:2 48..56:2 56..64:2");
    CHECK(take.size() == 2);

    // Pass 4: bar 7 fills the gap: the take's clips become one, with the first one's id.
    ArrangementPtr p4 = recordTake(*p3, 0, 0, tape, {at(6 * kBar + 480, 240, 84)}, take, ids);
    NR_REQUIRE_VALID(p4);
    CHECK(layout(p4, 0) == "0..8:2 8..16:2 16..32:5 32..40:2 40..48:2 48..56:2 56..64:2");
    REQUIRE(take.size() == 1);
    CHECK(take[0] == first);
    CHECK(clipsOf(p4, 0)[2]->id == first);

    // A pass with nothing played changes nothing.
    ArrangementPtr p5 = recordTake(*p4, 0, 0, tape, {}, take, ids);
    CHECK(identical(*p5, *p4));
    // Nor does one whose notes fall outside its stretch.
    ArrangementPtr p6 = recordTake(*p4, 0, 0, 2 * kBar, {at(9 * kBar, 240, 85)}, take, ids);
    CHECK(identical(*p6, *p4));

    // A new recording (an empty take) over the old take's bars cuts it like anything else.
    std::vector<uint32_t> again;
    ArrangementPtr q = recordTake(*p4, 0, 0, tape, {at(5 * kBar + 240, 240, 90)}, again, ids);
    NR_REQUIRE_VALID(q);
    CHECK(layout(q, 0) == "0..8:2 8..16:2 16..20:2 20..24:1 24..32:2 32..40:2 40..48:2 48..56:2 56..64:2");
}

TEST_CASE("record take: notes over a pattern fold onto its steps; the rest is a take around it") {
    SeqIds ids;
    ArrangementPtr a = emptyArrangement();
    uint32_t pat = 0;
    a = addPattern(*a, 0, 4 * kBar, 8, ids, &pat);   // half a bar: bar 5, beats 1 and 2
    REQUIRE(pat != 0);
    Clip old = makeClip(1, 5 * kBar, kBar);
    old.notes.push_back(makeNote(0, 240, 60));
    a = insertClip(*a, 0, old, ids);
    Clip before = makeClip(2, 3 * kBar, kBar);
    before.notes.push_back(makeNote(int32_t(3 * kBeat), 240, 59));
    a = insertClip(*a, 0, before, ids);
    NR_REQUIRE_VALID(a);
    const std::shared_ptr<const Clip> patternBefore = clipById(*a, pat).clip;
    const int64_t tape = tapeLengthTicks(*a);

    std::vector<uint32_t> take;
    const std::vector<Note> played = {
        at(4 * kBar + 250, 2 * kBar, 70),        // on the pattern, held long: folds, claims nothing
        at(4 * kBar + 3 * kBeat, 240, 71),       // bar 5, after the pattern: a take around it
        at(5 * kBar + 480, 240, 72),             // bar 6: replaces the old clip there
    };
    const ArrangementPtr b = recordTake(*a, 0, 0, tape, played, take, ids);
    NR_REQUIRE_VALID(b);
    // Bar 4 untouched; the pattern keeps its place; the take runs from the pattern's end on.
    CHECK(layout(b, 0) == "12..16:1 16..18:1 18..24:2");
    const auto& c = clipsOf(b, 0);
    CHECK(c[0] == clipsOf(a, 0)[0]);
    CHECK(c[1]->id == pat);
    CHECK(c[1]->start == patternBefore->start);
    CHECK(c[1]->length == patternBefore->length);
    REQUIRE(c[1]->notes.size() == 1);
    CHECK(c[1]->notes[0].start == kPatternStepTicks);   // 250 is nearest the second step
    CHECK(c[1]->notes[0].pitch == 70);
    CHECK(c[2]->notes[0].pitch == 71);
    CHECK(c[2]->notes[1].pitch == 72);
    REQUIRE(take.size() == 1);
    CHECK(take[0] == c[2]->id);
}

TEST_CASE("record take: a punch limits the take to its stretch") {
    SeqIds ids;
    ArrangementPtr a = emptyArrangement();
    Clip old = makeClip(1, 4 * kBar, 2 * kBar);
    old.notes = {makeNote(0, 240, 60), makeNote(int32_t(2 * kBeat), 240, 61), makeNote(int32_t(kBar), 240, 62)};
    a = insertClip(*a, 0, old, ids);

    // The selection: from beat 2 of bar 5 to beat 3 of bar 6.
    const int64_t in = 4 * kBar + kBeat, out = 5 * kBar + 2 * kBeat;
    std::vector<uint32_t> take;
    const ArrangementPtr b =
        recordTake(*a, 0, in, out, {at(4 * kBar + 2 * kBeat + 10, 240, 70), at(7 * kBar, 240, 71)}, take, ids);
    NR_REQUIRE_VALID(b);
    // Bar 5 from the punch-in only; bar 6 not played, so its old note stays.
    CHECK(layout(b, 0) == "16..17:1 17..20:1 20..24:1");
    const auto& c = clipsOf(b, 0);
    CHECK(c[0]->id == 1);
    CHECK(c[0]->notes[0].pitch == 60);
    CHECK(c[1]->notes[0].pitch == 70);
    CHECK(c[2]->notes[0].pitch == 62);
}

TEST_CASE("record take: regions under the take are left alone") {
    SeqIds ids;
    ArrangementPtr a = emptyArrangement();
    a = insertRegion(*a, 0, makeRegion(5, 1, 0, 10 * kSampleRate), ids);
    a = insertClip(*a, 0, makeClip(1, 0, 4 * kBar), ids);
    std::vector<uint32_t> take;
    const ArrangementPtr b = recordTake(*a, 0, 0, tapeLengthTicks(*a), {at(kBar, 240, 70)}, take, ids);
    NR_REQUIRE_VALID(b);
    REQUIRE(b->tracks[0]->regions.size() == 1);
    CHECK(equal(b->tracks[0]->regions[0], a->tracks[0]->regions[0]));
    CHECK(layout(b, 0) == "0..4:0 4..8:1 8..16:0");
}

TEST_CASE("record take: undo brings back everything, the very same clips") {
    Document doc;
    SeqIds setup;
    REQUIRE(doc.commit("clips", eightClips(setup)));
    const ArrangementPtr original = doc.project().arrangement;
    const int64_t tape = tapeLengthTicks(doc.arrangement());
    std::vector<uint32_t> take;

    REQUIRE(doc.commit("record", recordTake(doc.arrangement(), 2, 0, tape, {at(4 * kBar, 240, 70)}, take, doc)));
    REQUIRE(doc.commit("record",
                       recordTake(doc.arrangement(), 2, 0, tape, {at(5 * kBar, 240, 71), at(9 * kBar, 240, 72)}, take, doc)));
    CHECK(layout(doc.project().arrangement, 2) ==
          "0..8:2 8..16:2 16..24:2 24..32:2 32..36:1 36..40:1 40..48:2 48..56:2 56..64:2");
    REQUIRE(doc.undo());
    REQUIRE(doc.undo());
    CHECK(doc.project().arrangement == original);
    CHECK(identical(doc.arrangement(), *original));
    const auto& c = clipsOf(doc.project().arrangement, 2);
    for (size_t i = 0; i < 8; ++i) CHECK(c[i] == clipsOf(original, 2)[i]);
}
