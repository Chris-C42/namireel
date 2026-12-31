// SPDX-License-Identifier: GPL-3.0-or-later
// Clips: exact results of inserting, trimming, splitting, moving, and resizing.
#include <algorithm>
#include <cmath>
#include <random>
#include <string>
#include <utility>
#include <vector>

#include "doctest.h"

#include "helpers.h"
#include "model/compare.h"
#include "model/edit.h"

using namespace nr;
using namespace nrtest;

namespace {

// "id:start-end id:start-end" for the clips of a track.
std::string spans(const Arrangement& a, int track) {
    std::string s;
    for (const auto& c : a.tracks[size_t(track)]->clips) {
        if (!s.empty()) s += " ";
        s += std::to_string(c->id) + ":" + std::to_string(c->start) + "-" + std::to_string(c->start + c->length);
    }
    return s;
}

// "start+length@pitch ..." for the notes of a clip.
std::string notes(const Clip& c) {
    std::string s;
    for (const Note& n : c.notes) {
        if (!s.empty()) s += " ";
        s += std::to_string(n.start) + "+" + std::to_string(n.length) + "@" + std::to_string(int(n.pitch));
    }
    return s;
}

std::string notesOfClip(const Arrangement& a, uint32_t id) {
    const ClipHit hit = clipById(a, id);
    return hit ? notes(*hit.clip) : "<no such clip>";
}

// Clip 1 at 1000..2000 with five notes, one of them long.
Clip clipA() {
    Clip c = makeClip(1, 1000, 1000);
    c.notes = {makeNote(0, 100, 60), makeNote(250, 100, 62), makeNote(300, 400, 64), makeNote(500, 100, 65),
               makeNote(750, 100, 67)};
    return c;
}

const int kTrack = 2;

ArrangementPtr withA(SeqIds& ids) { return insertClip(*emptyArrangement(), kTrack, clipA(), ids); }

// Every lane except the listed ones must be the very same object before and after.
void checkOtherLanesShared(const Arrangement& before, const Arrangement& after, int t1, int t2 = -1) {
    for (int t = 0; t < kTracks; ++t) {
        if (t == t1 || t == t2) continue;
        CHECK(before.tracks[size_t(t)] == after.tracks[size_t(t)]);
    }
}

const int64_t kTape120 = 1382400;   // 12 minutes at 120 bpm, in ticks

}  // namespace

TEST_CASE("edit: an empty arrangement is valid") {
    const ArrangementPtr a = emptyArrangement();
    REQUIRE(a);
    NR_CHECK_VALID(a);
    for (const auto& lane : a->tracks) {
        REQUIRE(lane);
        CHECK(lane->clips.empty());
        CHECK(lane->regions.empty());
    }
    CHECK(a->bpm == 120.0);
    CHECK(tapeLengthTicks(*a) == kTape120);
    CHECK(tapeLengthTicks(120.0) == framesToTicks(kTapeFrames, 120.0));
    CHECK(tapeLengthTicks(60.0) == kTape120 / 2);
    CHECK(contentEndFrames(*a) == 0);
    CHECK(usedTakes(*a).empty());
}

TEST_CASE("edit: insert a clip on an empty track") {
    SeqIds ids;
    const ArrangementPtr empty = emptyArrangement();
    const ArrangementPtr a = insertClip(*empty, kTrack, clipA(), ids);
    NR_CHECK_VALID(a);
    CHECK(spans(*a, kTrack) == "1:1000-2000");
    CHECK(notesOfClip(*a, 1) == "0+100@60 250+100@62 300+400@64 500+100@65 750+100@67");
    checkOtherLanesShared(*empty, *a, kTrack);
    CHECK(empty->tracks[kTrack]->clips.empty());   // the input is never changed
    CHECK(ids.next == 1000);                        // no id was needed
}

TEST_CASE("edit: a new clip over the middle of another splits it") {
    SeqIds ids;
    const ArrangementPtr a = withA(ids);
    const ArrangementPtr b = insertClip(*a, kTrack, makeClip(2, 1400, 200), ids);
    NR_CHECK_VALID(b);
    CHECK(spans(*b, kTrack) == "1:1000-1400 2:1400-1600 1000:1600-2000");
    // Left piece: notes before the cut stay; the long note is shortened to end at the cut.
    CHECK(notesOfClip(*b, 1) == "0+100@60 250+100@62 300+100@64");
    // Right piece: the note at 750 is now 150 into a clip that starts 600 later.
    CHECK(notesOfClip(*b, 1000) == "150+100@67");
    CHECK(ids.next == 1001);
    CHECK(spans(*a, kTrack) == "1:1000-2000");   // the input is untouched
    checkOtherLanesShared(*a, *b, kTrack);
}

TEST_CASE("edit: a new clip over the start of another trims its front") {
    SeqIds ids;
    const ArrangementPtr a = withA(ids);
    const ArrangementPtr b = insertClip(*a, kTrack, makeClip(2, 800, 400), ids);
    NR_CHECK_VALID(b);
    CHECK(spans(*b, kTrack) == "2:800-1200 1:1200-2000");
    CHECK(notesOfClip(*b, 1) == "50+100@62 100+400@64 300+100@65 550+100@67");
    CHECK(ids.next == 1000);   // a trim keeps the id
}

TEST_CASE("edit: a new clip over the end of another trims its back") {
    SeqIds ids;
    const ArrangementPtr a = withA(ids);
    const ArrangementPtr b = insertClip(*a, kTrack, makeClip(2, 1800, 600), ids);
    NR_CHECK_VALID(b);
    CHECK(spans(*b, kTrack) == "1:1000-1800 2:1800-2400");
    CHECK(notesOfClip(*b, 1) == "0+100@60 250+100@62 300+400@64 500+100@65 750+50@67");
    CHECK(ids.next == 1000);
}

TEST_CASE("edit: a new clip covering another removes it") {
    SeqIds ids;
    const ArrangementPtr a = withA(ids);
    SUBCASE("wider on both sides") {
        const ArrangementPtr b = insertClip(*a, kTrack, makeClip(2, 900, 1200), ids);
        NR_CHECK_VALID(b);
        CHECK(spans(*b, kTrack) == "2:900-2100");
    }
    SUBCASE("exactly the same stretch") {
        const ArrangementPtr b = insertClip(*a, kTrack, makeClip(2, 1000, 1000), ids);
        NR_CHECK_VALID(b);
        CHECK(spans(*b, kTrack) == "2:1000-2000");
    }
    SUBCASE("same start, longer") {
        const ArrangementPtr b = insertClip(*a, kTrack, makeClip(2, 1000, 1001), ids);
        NR_CHECK_VALID(b);
        CHECK(spans(*b, kTrack) == "2:1000-2001");
    }
    CHECK(ids.next == 1000);
}

TEST_CASE("edit: a new clip spanning several trims the outer ones and removes the inner") {
    SeqIds ids;
    ArrangementPtr a = withA(ids);
    a = insertClip(*a, kTrack, makeClip(3, 2200, 400), ids);
    Clip d = makeClip(4, 2800, 600);
    d.notes = {makeNote(100, 50, 70), makeNote(300, 50, 72)};
    a = insertClip(*a, kTrack, d, ids);
    REQUIRE(spans(*a, kTrack) == "1:1000-2000 3:2200-2600 4:2800-3400");

    const ArrangementPtr b = insertClip(*a, kTrack, makeClip(2, 1500, 1500), ids);
    NR_CHECK_VALID(b);
    CHECK(spans(*b, kTrack) == "1:1000-1500 2:1500-3000 4:3000-3400");
    CHECK(notesOfClip(*b, 1) == "0+100@60 250+100@62 300+200@64");
    CHECK(notesOfClip(*b, 4) == "100+50@72");
    CHECK(ids.next == 1000);
}

TEST_CASE("edit: clips that touch edge to edge do not disturb each other") {
    SeqIds ids;
    const ArrangementPtr a = withA(ids);
    const std::shared_ptr<const Clip> original = clipById(*a, 1).clip;

    const ArrangementPtr after = insertClip(*a, kTrack, makeClip(2, 2000, 500), ids);
    NR_CHECK_VALID(after);
    CHECK(spans(*after, kTrack) == "1:1000-2000 2:2000-2500");
    CHECK(clipById(*after, 1).clip == original);   // the very same clip object

    const ArrangementPtr before = insertClip(*a, kTrack, makeClip(2, 500, 500), ids);
    NR_CHECK_VALID(before);
    CHECK(spans(*before, kTrack) == "2:500-1000 1:1000-2000");
    CHECK(clipById(*before, 1).clip == original);

    const ArrangementPtr both = insertClip(*after, kTrack, makeClip(5, 0, 1000), ids);
    NR_CHECK_VALID(both);
    CHECK(spans(*both, kTrack) == "5:0-1000 1:1000-2000 2:2000-2500");
    CHECK(clipById(*both, 1).clip == original);
    CHECK(clipById(*both, 2).clip == clipById(*after, 2).clip);
    CHECK(ids.next == 1000);
}

TEST_CASE("edit: a clip and a region may share the same stretch of tape") {
    SeqIds ids;
    ArrangementPtr a = withA(ids);
    a = insertRegion(*a, kTrack, makeRegion(7, 1, 0, 100000), ids);
    NR_CHECK_VALID(a);
    CHECK(spans(*a, kTrack) == "1:1000-2000");
    CHECK(a->tracks[kTrack]->regions.size() == 1);
}

TEST_CASE("edit: clips are cut to the tape") {
    SeqIds ids;
    const ArrangementPtr empty = emptyArrangement();

    SUBCASE("hanging over the start") {
        Clip c = makeClip(5, -100, 300);
        c.notes = {makeNote(50, 20, 69), makeNote(150, 20, 70)};
        const ArrangementPtr a = insertClip(*empty, 0, c, ids);
        NR_CHECK_VALID(a);
        CHECK(spans(*a, 0) == "5:0-200");
        CHECK(notesOfClip(*a, 5) == "50+20@70");   // the note stays where it was on the tape
    }
    SUBCASE("hanging over the end") {
        const ArrangementPtr a = insertClip(*empty, 0, makeClip(5, kTape120 - 100, 600), ids);
        NR_CHECK_VALID(a);
        CHECK(spans(*a, 0) == "5:1382300-1382400");
    }
    SUBCASE("entirely off the tape") {
        CHECK(identical(*empty, *insertClip(*empty, 0, makeClip(5, kTape120, 100), ids)));
        CHECK(identical(*empty, *insertClip(*empty, 0, makeClip(5, -500, 500), ids)));
        CHECK(identical(*empty, *insertClip(*empty, 0, makeClip(5, INT64_MAX, INT64_MAX), ids)));
        CHECK(identical(*empty, *insertClip(*empty, 0, makeClip(5, INT64_MIN, 10), ids)));
    }
    SUBCASE("absurd lengths") {
        const ArrangementPtr a = insertClip(*empty, 0, makeClip(5, 10, INT64_MAX), ids);
        NR_CHECK_VALID(a);
        CHECK(spans(*a, 0) == "5:10-1382400");
        const ArrangementPtr b = insertClip(*empty, 0, makeClip(5, INT64_MIN, INT64_MAX), ids);
        NR_CHECK_VALID(b);
    }
}

TEST_CASE("edit: insertClip refuses what makes no sense and returns the input unchanged") {
    SeqIds ids;
    const ArrangementPtr a = withA(ids);
    CHECK(identical(*a, *insertClip(*a, -1, makeClip(2, 0, 100), ids)));
    CHECK(identical(*a, *insertClip(*a, kTracks, makeClip(2, 0, 100), ids)));
    CHECK(identical(*a, *insertClip(*a, 0, makeClip(2, 0, 0), ids)));
    CHECK(identical(*a, *insertClip(*a, 0, makeClip(2, 0, -5), ids)));
}

TEST_CASE("edit: insertClip hands out ids where needed") {
    SeqIds ids;
    ArrangementPtr a = insertClip(*emptyArrangement(), 0, makeClip(0, 0, 100), ids);
    CHECK(spans(*a, 0) == "1000:0-100");
    // The same id again, on another track: the newcomer is renumbered.
    a = insertClip(*a, 3, makeClip(1000, 0, 100), ids);
    NR_CHECK_VALID(a);
    CHECK(spans(*a, 0) == "1000:0-100");
    CHECK(spans(*a, 3) == "1001:0-100");
}

TEST_CASE("edit: insertClip tidies the clip's contents") {
    SeqIds ids;
    Clip c = makeClip(1, 0, 1000);
    Note silent = makeNote(100, 10, 60, 0);     // velocity 0 is not a note
    Note loud = makeNote(50, 10, 61);
    loud.velocity = 200;
    Note high = makeNote(60, 10, 62);
    high.pitch = 250;
    Note lucky = makeNote(70, 10, 63);
    lucky.chance = 180;
    lucky.ratchet = 0;
    c.notes = {makeNote(900, 500, 64),          // rings past the end
               silent, loud, high, lucky,
               makeNote(1000, 10, 65),          // starts at the end: outside
               makeNote(-5, 10, 66),            // before the start
               makeNote(20, 0, 67)};            // no length
    c.loopLength = -4;
    AutoLane lane;
    lane.slot = 9;
    lane.param = 200;
    lane.points = {{500, 2.f}, {100, -1.f}, {5000, 0.5f}};
    c.lanes.push_back(lane);

    const ArrangementPtr a = insertClip(*emptyArrangement(), 0, c, ids);
    NR_CHECK_VALID(a);
    const Clip& got = *clipById(*a, 1).clip;
    CHECK(notes(got) == "20+1@67 50+10@61 60+10@127 70+10@63 100+10@60 900+100@64");
    CHECK(got.notes[1].velocity == 127);
    CHECK(got.notes[3].chance == 100);
    CHECK(got.notes[3].ratchet == 1);
    CHECK(got.notes[4].velocity == 1);
    CHECK(got.loopLength == 0);
    REQUIRE(got.lanes.size() == 1);
    CHECK(got.lanes[0].slot == 4);
    CHECK(got.lanes[0].param == kParamsPerModule - 1);
    REQUIRE(got.lanes[0].points.size() == 3);
    CHECK(got.lanes[0].points[0].tick == 100);
    CHECK(got.lanes[0].points[0].value == 0.f);
    CHECK(got.lanes[0].points[1].tick == 500);
    CHECK(got.lanes[0].points[1].value == 1.f);
    CHECK(got.lanes[0].points[2].tick == 1000);
}

TEST_CASE("edit: removeClip") {
    SeqIds ids;
    ArrangementPtr a = withA(ids);
    a = insertClip(*a, kTrack, makeClip(3, 2200, 400), ids);
    const ArrangementPtr b = removeClip(*a, 1);
    NR_CHECK_VALID(b);
    CHECK(spans(*b, kTrack) == "3:2200-2600");
    CHECK(clipById(*b, 3).clip == clipById(*a, 3).clip);
    checkOtherLanesShared(*a, *b, kTrack);
    CHECK(identical(*a, *removeClip(*a, 99)));
    CHECK(identical(*a, *removeClip(*a, 0)));
}

TEST_CASE("edit: replaceClip") {
    SeqIds ids;
    ArrangementPtr a = withA(ids);
    a = insertClip(*a, kTrack, makeClip(3, 2200, 400), ids);
    a = insertClip(*a, 5, makeClip(4, 0, 100), ids);

    SUBCASE("a note edit keeps everything else as it was") {
        Clip edited = *clipById(*a, 1).clip;
        edited = addNote(edited, makeNote(900, 50, 72));
        edited.id = 777;   // ignored: the clip keeps its id
        const ArrangementPtr b = replaceClip(*a, 1, edited, ids);
        NR_CHECK_VALID(b);
        CHECK(spans(*b, kTrack) == "1:1000-2000 3:2200-2600");
        CHECK(notesOfClip(*b, 1) == "0+100@60 250+100@62 300+400@64 500+100@65 750+100@67 900+50@72");
        CHECK(clipById(*b, 3).clip == clipById(*a, 3).clip);
        checkOtherLanesShared(*a, *b, kTrack);
        CHECK(notesOfClip(*a, 1) == "0+100@60 250+100@62 300+400@64 500+100@65 750+100@67");
    }
    SUBCASE("a replacement that covers more ground trims its neighbours") {
        Clip longer = *clipById(*a, 1).clip;
        longer.length = 1400;
        const ArrangementPtr b = replaceClip(*a, 1, longer, ids);
        NR_CHECK_VALID(b);
        CHECK(spans(*b, kTrack) == "1:1000-2400 3:2400-2600");
    }
    SUBCASE("unknown ids and empty clips change nothing") {
        CHECK(identical(*a, *replaceClip(*a, 99, makeClip(99, 0, 100), ids)));
        CHECK(identical(*a, *replaceClip(*a, 1, makeClip(1, 0, 0), ids)));
        CHECK(identical(*a, *replaceClip(*a, 1, makeClip(1, kTape120 + 5, 100), ids)));
    }
    SUBCASE("a replacement equal to what is there changes nothing") {
        const Clip same = *clipById(*a, 1).clip;
        CHECK(identical(*a, *replaceClip(*a, 1, same, ids)));
        // So a note edit that did nothing does not become a history step.
        CHECK(identical(*a, *replaceClip(*a, 1, removeNote(same, 99), ids)));
        CHECK(identical(*a, *replaceClip(*a, 1, transposeNotes(same, 0), ids)));
        CHECK(identical(*a, *replaceClip(*a, 1, quantizeNotes(same, 240, 0.f), ids)));
        CHECK_FALSE(identical(*a, *replaceClip(*a, 1, setNoteVelocity(same, 0, 3), ids)));
    }
}

TEST_CASE("edit: moveClip") {
    SeqIds ids;
    ArrangementPtr a = withA(ids);
    a = insertClip(*a, kTrack, makeClip(3, 2200, 400), ids);
    const std::string originalNotes = notesOfClip(*a, 1);

    SUBCASE("along its own track, over a neighbour") {
        const ArrangementPtr b = moveClip(*a, 1, kTrack, 1500, ids);
        NR_CHECK_VALID(b);
        CHECK(spans(*b, kTrack) == "1:1500-2500 3:2500-2600");
        CHECK(notesOfClip(*b, 1) == originalNotes);   // contents travel with the clip
        checkOtherLanesShared(*a, *b, kTrack);
    }
    SUBCASE("into the middle of a neighbour splits it") {
        ArrangementPtr wide = insertClip(*a, kTrack, makeClip(6, 4000, 4000), ids);
        const ArrangementPtr b = moveClip(*wide, 3, kTrack, 5000, ids);
        NR_CHECK_VALID(b);
        CHECK(spans(*b, kTrack) == "1:1000-2000 6:4000-5000 3:5000-5400 1000:5400-8000");
    }
    SUBCASE("to another track at the same time: both lanes change, the clip object does not") {
        const ArrangementPtr b = moveClip(*a, 1, 6, 1000, ids);
        NR_CHECK_VALID(b);
        CHECK(spans(*b, kTrack) == "3:2200-2600");
        CHECK(spans(*b, 6) == "1:1000-2000");
        CHECK(clipById(*b, 1).clip == clipById(*a, 1).clip);
        CHECK(clipById(*b, 1).track == 6);
        checkOtherLanesShared(*a, *b, kTrack, 6);
    }
    SUBCASE("limited to the tape") {
        CHECK(spans(*moveClip(*a, 1, kTrack, -50, ids), kTrack) == "1:0-1000 3:2200-2600");
        const ArrangementPtr b = moveClip(*a, 1, kTrack, INT64_MAX, ids);
        NR_CHECK_VALID(b);
        CHECK(spans(*b, kTrack) == "3:2200-2600 1:1381400-1382400");
    }
    SUBCASE("moves that go nowhere") {
        CHECK(identical(*a, *moveClip(*a, 1, kTrack, 1000, ids)));
        CHECK(identical(*a, *moveClip(*a, 99, kTrack, 0, ids)));
        CHECK(identical(*a, *moveClip(*a, 1, kTracks, 0, ids)));
        CHECK(identical(*a, *moveClip(*a, 1, -1, 0, ids)));
    }
}

TEST_CASE("edit: resizeClip keeps contents where they are on the tape") {
    SeqIds ids;
    ArrangementPtr a = withA(ids);
    a = insertClip(*a, kTrack, makeClip(3, 2200, 400), ids);

    SUBCASE("front edge later") {
        const ArrangementPtr b = resizeClip(*a, 1, 1300, 700, ids);
        NR_CHECK_VALID(b);
        CHECK(spans(*b, kTrack) == "1:1300-2000 3:2200-2600");
        CHECK(notesOfClip(*b, 1) == "0+400@64 200+100@65 450+100@67");
    }
    SUBCASE("front edge earlier") {
        const ArrangementPtr b = resizeClip(*a, 1, 800, 1200, ids);
        NR_CHECK_VALID(b);
        CHECK(spans(*b, kTrack) == "1:800-2000 3:2200-2600");
        CHECK(notesOfClip(*b, 1) == "200+100@60 450+100@62 500+400@64 700+100@65 950+100@67");
    }
    SUBCASE("back edge earlier") {
        const ArrangementPtr b = resizeClip(*a, 1, 1000, 600, ids);
        NR_CHECK_VALID(b);
        CHECK(spans(*b, kTrack) == "1:1000-1600 3:2200-2600");
        CHECK(notesOfClip(*b, 1) == "0+100@60 250+100@62 300+300@64 500+100@65");
    }
    SUBCASE("back edge later, over a neighbour") {
        const ArrangementPtr b = resizeClip(*a, 1, 1000, 1400, ids);
        NR_CHECK_VALID(b);
        CHECK(spans(*b, kTrack) == "1:1000-2400 3:2400-2600");
        CHECK(notesOfClip(*b, 1) == "0+100@60 250+100@62 300+400@64 500+100@65 750+100@67");
    }
    SUBCASE("limited to the tape") {
        const ArrangementPtr b = resizeClip(*a, 1, -300, 1500, ids);
        NR_CHECK_VALID(b);
        CHECK(spans(*b, kTrack) == "1:0-1200 3:2200-2600");
        CHECK(notesOfClip(*b, 1) == "1000+100@60");
    }
    SUBCASE("nothing to do") {
        CHECK(identical(*a, *resizeClip(*a, 1, 1000, 1000, ids)));
        CHECK(identical(*a, *resizeClip(*a, 1, 1000, 0, ids)));
        CHECK(identical(*a, *resizeClip(*a, 1, 1000, -10, ids)));
        CHECK(identical(*a, *resizeClip(*a, 99, 0, 10, ids)));
    }
}

TEST_CASE("edit: splitClip") {
    SeqIds ids;
    const ArrangementPtr a = withA(ids);
    uint32_t right = 123;
    const ArrangementPtr b = splitClip(*a, 1, 1400, ids, &right);
    NR_CHECK_VALID(b);
    CHECK(right == 1000);
    CHECK(spans(*b, kTrack) == "1:1000-1400 1000:1400-2000");
    CHECK(notesOfClip(*b, 1) == "0+100@60 250+100@62 300+100@64");
    CHECK(notesOfClip(*b, 1000) == "100+100@65 350+100@67");
    checkOtherLanesShared(*a, *b, kTrack);

    // A cut at an edge, or outside the clip, is no cut.
    for (int64_t at : {int64_t(1000), int64_t(2000), int64_t(999), int64_t(5000), int64_t(-1)}) {
        right = 123;
        CHECK(identical(*a, *splitClip(*a, 1, at, ids, &right)));
        CHECK(right == 0);
    }
    CHECK(identical(*a, *splitClip(*a, 42, 1400, ids)));
    CHECK(ids.next == 1001);   // only the one real split took an id

    // Flags travel to both halves.
    Clip flagged = makeClip(9, 0, 100);
    flagged.drum = true;
    flagged.follow = FollowMode::Close;
    flagged.written.chord.degree = 3;
    const ArrangementPtr c = splitClip(*insertClip(*emptyArrangement(), 0, flagged, ids), 9, 50, ids, &right);
    CHECK(clipById(*c, 9).clip->drum);
    CHECK(clipById(*c, right).clip->drum);
    CHECK(clipById(*c, right).clip->follow == FollowMode::Close);
    CHECK(clipById(*c, right).clip->written.chord.degree == 3);
}

TEST_CASE("edit: duplicateClip") {
    SeqIds ids;
    const ArrangementPtr a = withA(ids);
    uint32_t copy = 0;

    const ArrangementPtr b = duplicateClip(*a, 1, kTrack, 2000, ids, &copy);
    NR_CHECK_VALID(b);
    CHECK(copy == 1000);
    CHECK(spans(*b, kTrack) == "1:1000-2000 1000:2000-3000");
    CHECK(notesOfClip(*b, 1000) == notesOfClip(*a, 1));
    CHECK(clipById(*b, 1).clip == clipById(*a, 1).clip);

    // Onto another track.
    const ArrangementPtr c = duplicateClip(*a, 1, 0, 0, ids, &copy);
    NR_CHECK_VALID(c);
    CHECK(spans(*c, 0) == std::to_string(copy) + ":0-1000");
    CHECK(a->tracks[kTrack] == c->tracks[kTrack]);

    // Partly over its own source: the source is trimmed like any other clip.
    const ArrangementPtr d = duplicateClip(*a, 1, kTrack, 1500, ids, &copy);
    NR_CHECK_VALID(d);
    CHECK(spans(*d, kTrack) == "1:1000-1500 " + std::to_string(copy) + ":1500-2500");
    CHECK(notesOfClip(*d, copy) == notesOfClip(*a, 1));

    copy = 5;
    CHECK(identical(*a, *duplicateClip(*a, 77, 0, 0, ids, &copy)));
    CHECK(copy == 0);
    CHECK(identical(*a, *duplicateClip(*a, 1, 99, 0, ids, &copy)));
}

TEST_CASE("edit: automation is cut with its clip and keeps its shape") {
    SeqIds ids;
    Clip c = makeClip(1, 0, 1000);
    AutoLane ramp;
    ramp.slot = 1;
    ramp.param = 3;
    ramp.points = {{0, 0.f}, {1000, 1.f}};
    AutoLane bump;
    bump.slot = 0;
    bump.param = 7;
    bump.points = {{100, 0.2f}, {200, 0.8f}};
    c.lanes = {ramp, bump};

    uint32_t right = 0;
    const ArrangementPtr a = splitClip(*insertClip(*emptyArrangement(), 0, c, ids), 1, 250, ids, &right);
    NR_CHECK_VALID(a);
    const Clip& l = *clipById(*a, 1).clip;
    const Clip& r = *clipById(*a, right).clip;

    REQUIRE(l.lanes.size() == 2);
    REQUIRE(r.lanes.size() == 2);
    CHECK(l.lanes[0].slot == 1);
    CHECK(l.lanes[0].param == 3);
    // The ramp gets a point at the cut on both sides.
    REQUIRE(l.lanes[0].points.size() == 2);
    CHECK(l.lanes[0].points[0].tick == 0);
    CHECK(l.lanes[0].points[0].value == doctest::Approx(0.f));
    CHECK(l.lanes[0].points[1].tick == 250);
    CHECK(l.lanes[0].points[1].value == doctest::Approx(0.25f));
    REQUIRE(r.lanes[0].points.size() == 2);
    CHECK(r.lanes[0].points[0].tick == 0);
    CHECK(r.lanes[0].points[0].value == doctest::Approx(0.25f));
    CHECK(r.lanes[0].points[1].tick == 750);
    CHECK(r.lanes[0].points[1].value == doctest::Approx(1.f));
    // The bump lies wholly in the left piece; the right piece holds its last value.
    REQUIRE(l.lanes[1].points.size() == 2);
    CHECK(l.lanes[1].points[0].tick == 100);
    CHECK(l.lanes[1].points[1].tick == 200);
    REQUIRE(r.lanes[1].points.size() == 1);
    CHECK(r.lanes[1].points[0].tick == 0);
    CHECK(r.lanes[1].points[0].value == doctest::Approx(0.8f));
}

// ---- looping clips ----

namespace {

// What a clip plays: (tape tick, pitch) for every note start, honouring the loop.
std::vector<std::pair<int64_t, int>> played(const Clip& c) {
    std::vector<std::pair<int64_t, int>> out;
    const bool looping = c.loopLength > 0 && c.loopLength < c.length;
    if (!looping) {
        for (const Note& n : c.notes) out.push_back({c.start + n.start, n.pitch});
    } else {
        for (int64_t base = 0; base < c.length; base += c.loopLength) {
            for (const Note& n : c.notes) {
                if (n.start >= c.loopLength) continue;
                if (base + n.start < c.length) out.push_back({c.start + base + n.start, n.pitch});
            }
        }
    }
    std::sort(out.begin(), out.end());
    return out;
}

std::vector<std::pair<int64_t, int>> between(std::vector<std::pair<int64_t, int>> all, int64_t from, int64_t to) {
    std::vector<std::pair<int64_t, int>> out;
    for (const auto& p : all) {
        if (p.first >= from && p.first < to) out.push_back(p);
    }
    return out;
}

// A lane's value at a clip tick, written out again here so the test does not lean on the code
// under test: straight lines between points, flat outside, the later point at a step.
float valueAt(const AutoLane& lane, int64_t tick) {
    const auto& p = lane.points;
    if (tick < p.front().tick) return p.front().value;
    float v = p.front().value;
    for (size_t i = 0; i < p.size(); ++i) {
        if (p[i].tick <= tick) {
            v = p[i].value;
            if (i + 1 < p.size() && p[i + 1].tick > tick) {
                const double f = double(tick - p[i].tick) / double(p[i + 1].tick - p[i].tick);
                return float(p[i].value + (p[i + 1].value - p[i].value) * f);
            }
        }
    }
    return v;
}

float playedValue(const Clip& c, int64_t tapeTick) {
    const bool looping = c.loopLength > 0 && c.loopLength < c.length;
    const int64_t t = tapeTick - c.start;
    return valueAt(c.lanes[0], looping ? t % c.loopLength : t);
}

}  // namespace

TEST_CASE("edit: a looping clip sounds the same after it is cut, wherever the cut falls") {
    SeqIds ids;
    // A 4-step loop of 100 ticks, repeated over 1000 ticks.
    Clip c = makeClip(1, 2000, 1000);
    c.loopLength = 100;
    c.notes = {makeNote(0, 10, 60), makeNote(25, 10, 62), makeNote(50, 10, 64), makeNote(75, 10, 65)};
    const ArrangementPtr a = insertClip(*emptyArrangement(), 0, c, ids);
    const auto before = played(*clipById(*a, 1).clip);
    REQUIRE(before.size() == 40);

    SUBCASE("a split inside a pass turns the right piece's loop") {
        uint32_t right = 0;
        const ArrangementPtr b = splitClip(*a, 1, 2330, ids, &right);
        NR_CHECK_VALID(b);
        const Clip& l = *clipById(*b, 1).clip;
        const Clip& r = *clipById(*b, right).clip;
        CHECK(notes(r) == "20+10@64 45+10@65 70+10@60 95+10@62");
        CHECK(r.loopLength == 100);
        CHECK(played(l) == between(before, 2000, 2330));
        CHECK(played(r) == between(before, 2330, 3000));
    }
    SUBCASE("a split on a loop boundary leaves the loop as it is") {
        uint32_t right = 0;
        const ArrangementPtr b = splitClip(*a, 1, 2300, ids, &right);
        CHECK(notes(*clipById(*b, right).clip) == notes(c));
        CHECK(played(*clipById(*b, right).clip) == between(before, 2300, 3000));
    }
    SUBCASE("a piece shorter than the loop plays the right part of it once") {
        const ArrangementPtr b = insertClip(*a, 0, makeClip(2, 2000, 960), ids);   // leaves 2960..3000
        NR_CHECK_VALID(b);
        const Clip& tail = *clipById(*b, 1).clip;
        CHECK(tail.length == 40);
        CHECK(played(tail) == between(before, 2960, 3000));
    }
    SUBCASE("growing the front edge keeps what was already playing in place") {
        const ArrangementPtr b = resizeClip(*a, 1, 1930, 1070, ids);
        NR_CHECK_VALID(b);
        CHECK(between(played(*clipById(*b, 1).clip), 2000, 3000) == before);
    }
}

TEST_CASE("edit: random cuts of looping and plain clips keep notes and automation in place") {
    std::mt19937 rng(20261130);
    auto pick = [&rng](int lo, int hi) { return std::uniform_int_distribution<int>(lo, hi)(rng); };

    for (int round = 0; round < 400; ++round) {
        CAPTURE(round);
        SeqIds ids;
        const int64_t start = pick(0, 3000);
        const int64_t length = pick(2, 900);
        Clip c = makeClip(1, start, length);
        c.loopLength = pick(0, 3) == 0 ? 0 : pick(1, 400);
        const int count = pick(0, 12);
        for (int i = 0; i < count; ++i) {
            c.notes.push_back(makeNote(pick(0, int(length) - 1), pick(1, 200), pick(30, 90)));
        }
        AutoLane lane;
        const int points = pick(1, 6);
        for (int i = 0; i < points; ++i) lane.points.push_back({pick(0, int(length)), float(pick(0, 1000)) / 1000.f});
        c.lanes.push_back(lane);

        const ArrangementPtr a = insertClip(*emptyArrangement(), 0, c, ids);
        NR_REQUIRE_VALID(a);
        const Clip& whole = *clipById(*a, 1).clip;
        const auto before = played(whole);

        // Cut it somewhere inside.
        const int64_t at = start + pick(1, int(length) - 1);
        uint32_t right = 0;
        const ArrangementPtr b = splitClip(*a, 1, at, ids, &right);
        NR_REQUIRE_VALID(b);
        const Clip& l = *clipById(*b, 1).clip;
        const Clip& r = *clipById(*b, right).clip;
        REQUIRE(played(l) == between(before, start, at));
        REQUIRE(played(r) == between(before, at, start + length));

        // The automation reads the same at every tick of both pieces.
        for (int64_t t = start; t < start + length; ++t) {
            const Clip& piece = t < at ? l : r;
            REQUIRE(playedValue(piece, t) == doctest::Approx(playedValue(whole, t)).epsilon(0.0005));
        }

        // Move both edges inwards by a random amount: the middle is undisturbed.
        const int64_t from = start + pick(0, int(length) / 2);
        const int64_t to = from + pick(1, int(start + length - from));
        const ArrangementPtr d = resizeClip(*a, 1, from, to - from, ids);
        NR_REQUIRE_VALID(d);
        REQUIRE(played(*clipById(*d, 1).clip) == between(before, from, to));
    }
}
