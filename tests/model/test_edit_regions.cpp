// SPDX-License-Identifier: GPL-3.0-or-later
// Regions and ranges: exact results, with the offset into the take checked frame by frame.
#include <cmath>
#include <limits>
#include <string>
#include <vector>

#include "doctest.h"

#include "helpers.h"
#include "model/compare.h"
#include "model/edit.h"

using namespace nr;
using namespace nrtest;

namespace {

// "id:start-end@offset" per region, with an "r" on reversed ones.
std::string regionsText(const Arrangement& a, int track) {
    std::string s;
    for (const Region& r : a.tracks[size_t(track)]->regions) {
        if (!s.empty()) s += " ";
        s += std::to_string(r.id) + ":" + std::to_string(r.start) + "-" + std::to_string(r.start + r.length) +
             "@" + std::to_string(r.offset) + (r.reversed ? "r" : "");
    }
    return s;
}

std::string clipsText(const Arrangement& a, int track) {
    std::string s;
    for (const auto& c : a.tracks[size_t(track)]->clips) {
        if (!s.empty()) s += " ";
        s += std::to_string(c->id) + ":" + std::to_string(c->start) + "-" + std::to_string(c->start + c->length);
    }
    return s;
}

const int kTrack = 1;

// Region 1: take 7, tape 1000..2000, playing take frames 500..1500.
Region regionA(bool reversed = false) {
    Region r = makeRegion(1, 7, 1000, 1000, 500);
    r.gain = 0.5f;
    r.reversed = reversed;
    return r;
}

ArrangementPtr withA(SeqIds& ids, bool reversed = false) {
    return insertRegion(*emptyArrangement(), kTrack, regionA(reversed), ids);
}

// Every tape frame still covered by a piece of `original` must play the same take frame as
// before, and nothing else may claim to come from it.
void checkSameAudio(const Arrangement& after, int track, const Region& original) {
    for (const Region& piece : after.tracks[size_t(track)]->regions) {
        if (piece.take != original.take) continue;
        REQUIRE(piece.start >= original.start);
        REQUIRE(piece.start + piece.length <= original.start + original.length);
        REQUIRE(piece.reversed == original.reversed);
        REQUIRE(piece.gain == original.gain);
        for (int64_t f = piece.start; f < piece.start + piece.length; ++f) {
            REQUIRE(takeFrameAt(piece, f) == takeFrameAt(original, f));
        }
    }
}

}  // namespace

TEST_CASE("edit: a new region over the middle of another splits it and fixes the offsets") {
    for (bool reversed : {false, true}) {
        CAPTURE(reversed);
        SeqIds ids;
        const ArrangementPtr a = withA(ids, reversed);
        const ArrangementPtr b = insertRegion(*a, kTrack, makeRegion(2, 8, 1400, 200), ids);
        NR_CHECK_VALID(b);
        if (!reversed) CHECK(regionsText(*b, kTrack) == "1:1000-1400@500 2:1400-1600@0 1000:1600-2000@1100");
        else CHECK(regionsText(*b, kTrack) == "1:1000-1400@1100r 2:1400-1600@0 1000:1600-2000@500r");
        checkSameAudio(*b, kTrack, regionA(reversed));
        CHECK(ids.next == 1001);
        CHECK(regionsText(*a, kTrack) == (reversed ? "1:1000-2000@500r" : "1:1000-2000@500"));
        for (int t = 0; t < kTracks; ++t) {
            if (t != kTrack) CHECK(a->tracks[size_t(t)] == b->tracks[size_t(t)]);
        }
    }
}

TEST_CASE("edit: a new region over the start of another trims its front") {
    for (bool reversed : {false, true}) {
        CAPTURE(reversed);
        SeqIds ids;
        const ArrangementPtr a = withA(ids, reversed);
        const ArrangementPtr b = insertRegion(*a, kTrack, makeRegion(2, 8, 800, 400), ids);
        NR_CHECK_VALID(b);
        // Forwards, the audio that is left starts 200 frames further into the take. Reversed,
        // the front of the tape is the end of the take span, so the offset stays.
        if (!reversed) CHECK(regionsText(*b, kTrack) == "2:800-1200@0 1:1200-2000@700");
        else CHECK(regionsText(*b, kTrack) == "2:800-1200@0 1:1200-2000@500r");
        checkSameAudio(*b, kTrack, regionA(reversed));
        CHECK(ids.next == 1000);
    }
}

TEST_CASE("edit: a new region over the end of another trims its back") {
    for (bool reversed : {false, true}) {
        CAPTURE(reversed);
        SeqIds ids;
        const ArrangementPtr a = withA(ids, reversed);
        const ArrangementPtr b = insertRegion(*a, kTrack, makeRegion(2, 8, 1800, 600), ids);
        NR_CHECK_VALID(b);
        if (!reversed) CHECK(regionsText(*b, kTrack) == "1:1000-1800@500 2:1800-2400@0");
        else CHECK(regionsText(*b, kTrack) == "1:1000-1800@700r 2:1800-2400@0");
        checkSameAudio(*b, kTrack, regionA(reversed));
        CHECK(ids.next == 1000);
    }
}

TEST_CASE("edit: a new region covering another removes it") {
    SeqIds ids;
    const ArrangementPtr a = withA(ids);
    CHECK(regionsText(*insertRegion(*a, kTrack, makeRegion(2, 8, 900, 1200), ids), kTrack) == "2:900-2100@0");
    CHECK(regionsText(*insertRegion(*a, kTrack, makeRegion(2, 8, 1000, 1000), ids), kTrack) == "2:1000-2000@0");
    CHECK(regionsText(*insertRegion(*a, kTrack, makeRegion(2, 8, 999, 1001), ids), kTrack) == "2:999-2000@0");
    CHECK(ids.next == 1000);
}

TEST_CASE("edit: a new region spanning several trims the outer ones and removes the inner") {
    SeqIds ids;
    ArrangementPtr a = withA(ids);
    a = insertRegion(*a, kTrack, makeRegion(3, 9, 2200, 400, 10), ids);
    a = insertRegion(*a, kTrack, makeRegion(4, 9, 2800, 600, 100), ids);
    REQUIRE(regionsText(*a, kTrack) == "1:1000-2000@500 3:2200-2600@10 4:2800-3400@100");

    const ArrangementPtr b = insertRegion(*a, kTrack, makeRegion(2, 8, 1500, 1500), ids);
    NR_CHECK_VALID(b);
    CHECK(regionsText(*b, kTrack) == "1:1000-1500@500 2:1500-3000@0 4:3000-3400@300");
    CHECK(ids.next == 1000);
}

TEST_CASE("edit: regions that touch edge to edge do not disturb each other") {
    SeqIds ids;
    const ArrangementPtr a = withA(ids);
    const ArrangementPtr after = insertRegion(*a, kTrack, makeRegion(2, 8, 2000, 500), ids);
    NR_CHECK_VALID(after);
    CHECK(regionsText(*after, kTrack) == "1:1000-2000@500 2:2000-2500@0");
    const ArrangementPtr before = insertRegion(*after, kTrack, makeRegion(3, 8, 0, 1000, 40), ids);
    NR_CHECK_VALID(before);
    CHECK(regionsText(*before, kTrack) == "3:0-1000@40 1:1000-2000@500 2:2000-2500@0");
    CHECK(ids.next == 1000);
}

TEST_CASE("edit: regions are cut to the tape, with the offset following") {
    SeqIds ids;
    const ArrangementPtr empty = emptyArrangement();

    CHECK(regionsText(*insertRegion(*empty, 0, makeRegion(5, 7, -100, 400, 50), ids), 0) == "5:0-300@150");
    Region backwards = makeRegion(5, 7, -100, 400, 50);
    backwards.reversed = true;
    CHECK(regionsText(*insertRegion(*empty, 0, backwards, ids), 0) == "5:0-300@50r");

    const ArrangementPtr end = insertRegion(*empty, 0, makeRegion(5, 7, kTapeFrames - 100, 600, 50), ids);
    NR_CHECK_VALID(end);
    CHECK(end->tracks[0]->regions[0].length == 100);
    CHECK(end->tracks[0]->regions[0].offset == 50);
    backwards.start = kTapeFrames - 100;
    backwards.length = 600;
    const ArrangementPtr endReversed = insertRegion(*empty, 0, backwards, ids);
    NR_CHECK_VALID(endReversed);
    CHECK(endReversed->tracks[0]->regions[0].length == 100);
    CHECK(endReversed->tracks[0]->regions[0].offset == 550);

    CHECK(identical(*empty, *insertRegion(*empty, 0, makeRegion(5, 7, kTapeFrames, 10), ids)));
    CHECK(identical(*empty, *insertRegion(*empty, 0, makeRegion(5, 7, -10, 10), ids)));
    CHECK(identical(*empty, *insertRegion(*empty, 0, makeRegion(5, 7, INT64_MAX, INT64_MAX), ids)));
    const ArrangementPtr whole = insertRegion(*empty, 0, makeRegion(5, 7, INT64_MIN, INT64_MAX), ids);
    NR_CHECK_VALID(whole);
}

TEST_CASE("edit: insertRegion refuses or mends bad regions") {
    SeqIds ids;
    const ArrangementPtr empty = emptyArrangement();
    CHECK(identical(*empty, *insertRegion(*empty, 0, makeRegion(5, 0, 0, 100), ids)));    // no take
    CHECK(identical(*empty, *insertRegion(*empty, 0, makeRegion(5, 7, 0, 0), ids)));
    CHECK(identical(*empty, *insertRegion(*empty, 0, makeRegion(5, 7, 0, -3), ids)));
    CHECK(identical(*empty, *insertRegion(*empty, -1, makeRegion(5, 7, 0, 100), ids)));
    CHECK(identical(*empty, *insertRegion(*empty, kTracks, makeRegion(5, 7, 0, 100), ids)));

    // A negative offset asks for audio before the take begins: that part is cut away.
    CHECK(regionsText(*insertRegion(*empty, 0, makeRegion(5, 7, 1000, 500, -200), ids), 0) == "5:1200-1500@0");
    Region backwards = makeRegion(5, 7, 1000, 500, -200);
    backwards.reversed = true;
    CHECK(regionsText(*insertRegion(*empty, 0, backwards, ids), 0) == "5:1000-1300@0r");
    CHECK(identical(*empty, *insertRegion(*empty, 0, makeRegion(5, 7, 1000, 500, -500), ids)));

    // Gain is kept sensible.
    Region loud = makeRegion(5, 7, 0, 10);
    loud.gain = 9.f;
    CHECK(insertRegion(*empty, 0, loud, ids)->tracks[0]->regions[0].gain == kMaxRegionGain);
    loud.gain = -1.f;
    CHECK(insertRegion(*empty, 0, loud, ids)->tracks[0]->regions[0].gain == 0.f);
    loud.gain = std::numeric_limits<float>::quiet_NaN();
    CHECK(insertRegion(*empty, 0, loud, ids)->tracks[0]->regions[0].gain == 1.f);

    // Ids: 0 gets one; one already in use is replaced.
    ArrangementPtr a = insertRegion(*empty, 0, makeRegion(0, 7, 0, 10), ids);
    CHECK(a->tracks[0]->regions[0].id == 1000);
    a = insertRegion(*a, 4, makeRegion(1000, 7, 0, 10), ids);
    NR_CHECK_VALID(a);
    CHECK(a->tracks[4]->regions[0].id == 1001);
    // Clips and regions are numbered separately as far as the rules go: a clip may hold the
    // same number as a region.
    a = insertClip(*a, 0, makeClip(1000, 0, 10), ids);
    NR_CHECK_VALID(a);
}

TEST_CASE("edit: removeRegion and moveRegion") {
    SeqIds ids;
    ArrangementPtr a = withA(ids);
    a = insertRegion(*a, kTrack, makeRegion(3, 9, 2200, 400, 10), ids);

    const ArrangementPtr removed = removeRegion(*a, 1);
    NR_CHECK_VALID(removed);
    CHECK(regionsText(*removed, kTrack) == "3:2200-2600@10");
    CHECK(identical(*a, *removeRegion(*a, 99)));

    // Along the track, over a neighbour: the moved region keeps its offset.
    const ArrangementPtr along = moveRegion(*a, 1, kTrack, 1500, ids);
    NR_CHECK_VALID(along);
    CHECK(regionsText(*along, kTrack) == "1:1500-2500@500 3:2500-2600@310");

    // To another track.
    const ArrangementPtr across = moveRegion(*a, 1, 5, 1000, ids);
    NR_CHECK_VALID(across);
    CHECK(regionsText(*across, kTrack) == "3:2200-2600@10");
    CHECK(regionsText(*across, 5) == "1:1000-2000@500");
    for (int t = 0; t < kTracks; ++t) {
        if (t != kTrack && t != 5) CHECK(a->tracks[size_t(t)] == across->tracks[size_t(t)]);
    }

    // Limited to the tape.
    CHECK(regionsText(*moveRegion(*a, 1, kTrack, -5, ids), kTrack) == "1:0-1000@500 3:2200-2600@10");
    const ArrangementPtr late = moveRegion(*a, 1, kTrack, INT64_MAX, ids);
    NR_CHECK_VALID(late);
    CHECK(late->tracks[kTrack]->regions.back().start == kTapeFrames - 1000);

    CHECK(identical(*a, *moveRegion(*a, 1, kTrack, 1000, ids)));
    CHECK(identical(*a, *moveRegion(*a, 99, kTrack, 0, ids)));
    CHECK(identical(*a, *moveRegion(*a, 1, 8, 0, ids)));
}

TEST_CASE("edit: splitRegion") {
    for (bool reversed : {false, true}) {
        CAPTURE(reversed);
        SeqIds ids;
        const ArrangementPtr a = withA(ids, reversed);
        uint32_t right = 0;
        const ArrangementPtr b = splitRegion(*a, 1, 1300, ids, &right);
        NR_CHECK_VALID(b);
        CHECK(right == 1000);
        if (!reversed) CHECK(regionsText(*b, kTrack) == "1:1000-1300@500 1000:1300-2000@800");
        else CHECK(regionsText(*b, kTrack) == "1:1000-1300@1200r 1000:1300-2000@500r");
        checkSameAudio(*b, kTrack, regionA(reversed));

        for (int64_t at : {int64_t(1000), int64_t(2000), int64_t(0), int64_t(99999)}) {
            right = 5;
            CHECK(identical(*a, *splitRegion(*a, 1, at, ids, &right)));
            CHECK(right == 0);
        }
        CHECK(identical(*a, *splitRegion(*a, 31, 1300, ids)));
        CHECK(ids.next == 1001);
    }
}

TEST_CASE("edit: resizeRegion moves an edge without moving the audio") {
    const int64_t takeFrames = 2000;   // region A plays 500..1500 of it
    for (bool reversed : {false, true}) {
        CAPTURE(reversed);
        SeqIds ids;
        ArrangementPtr a = withA(ids, reversed);
        a = insertRegion(*a, kTrack, makeRegion(3, 9, 2200, 400, 10), ids);
        const Region original = regionA(reversed);

        // Front edge later.
        ArrangementPtr b = resizeRegion(*a, 1, 1250, 750, takeFrames, ids);
        NR_CHECK_VALID(b);
        CHECK(b->tracks[kTrack]->regions[0].start == 1250);
        CHECK(b->tracks[kTrack]->regions[0].length == 750);
        checkSameAudio(*b, kTrack, original);

        // Back edge earlier.
        b = resizeRegion(*a, 1, 1000, 600, takeFrames, ids);
        NR_CHECK_VALID(b);
        CHECK(b->tracks[kTrack]->regions[0].length == 600);
        checkSameAudio(*b, kTrack, original);

        // Growing is limited by where the take begins and ends. Forwards, the take's first
        // frame would sit at tape 500 and its last at 2500; reversed, the same by symmetry.
        b = resizeRegion(*a, 1, 100, 5000, takeFrames, ids);
        NR_CHECK_VALID(b);
        const Region grown = b->tracks[kTrack]->regions[0];
        CHECK(grown.start == 500);
        CHECK(grown.length == 2000);
        CHECK(grown.offset == 0);
        // The frames it always covered still play what they played.
        for (int64_t f = 1000; f < 2000; ++f) REQUIRE(takeFrameAt(grown, f) == takeFrameAt(original, f));
        // Every frame it plays exists in the take.
        for (int64_t f = grown.start; f < grown.start + grown.length; ++f) {
            REQUIRE(takeFrameAt(grown, f) >= 0);
            REQUIRE(takeFrameAt(grown, f) < takeFrames);
        }
        // The neighbour it grew over was trimmed, with its own offset following.
        CHECK(regionsText(*b, kTrack).find("3:2500-2600@310") != std::string::npos);

        // Without a take length a region can only shrink.
        b = resizeRegion(*a, 1, 100, 5000, 0, ids);
        CHECK(identical(*a, *b));
        b = resizeRegion(*a, 1, 1100, 5000, 0, ids);
        CHECK(b->tracks[kTrack]->regions[0].start == 1100);
        CHECK(b->tracks[kTrack]->regions[0].length == 900);

        CHECK(identical(*a, *resizeRegion(*a, 1, 1000, 1000, takeFrames, ids)));
        CHECK(identical(*a, *resizeRegion(*a, 1, 1000, 0, takeFrames, ids)));
        CHECK(identical(*a, *resizeRegion(*a, 44, 0, 10, takeFrames, ids)));
    }
}

TEST_CASE("edit: region gain and direction") {
    SeqIds ids;
    const ArrangementPtr a = withA(ids);

    ArrangementPtr b = setRegionGain(*a, 1, 0.25f);
    NR_CHECK_VALID(b);
    CHECK(regionById(*b, 1).region->gain == 0.25f);
    CHECK(regionById(*a, 1).region->gain == 0.5f);
    CHECK(regionById(*setRegionGain(*a, 1, 100.f), 1).region->gain == kMaxRegionGain);
    CHECK(regionById(*setRegionGain(*a, 1, -2.f), 1).region->gain == 0.f);
    CHECK(identical(*a, *setRegionGain(*a, 1, 0.5f)));
    CHECK(identical(*a, *setRegionGain(*a, 1, std::numeric_limits<float>::quiet_NaN())));
    CHECK(identical(*a, *setRegionGain(*a, 9, 0.1f)));

    b = setRegionReversed(*a, 1, true);
    NR_CHECK_VALID(b);
    const Region flipped = *regionById(*b, 1).region;
    CHECK(flipped.reversed);
    // The same stretch of the take, played the other way round.
    CHECK(flipped.offset == 500);
    CHECK(flipped.length == 1000);
    CHECK(takeFrameAt(flipped, 1000) == 1499);
    CHECK(takeFrameAt(flipped, 1999) == 500);
    CHECK(identical(*a, *setRegionReversed(*a, 1, false)));
    CHECK(identical(*b, *setRegionReversed(*b, 1, true)));
    CHECK(identical(*a, *setRegionReversed(*a, 9, true)));
}

// ---- ranges ----

namespace {

// Track 1 at 120 bpm (25 frames per tick): clip 1 over ticks 1000..2000 and region 5 over the
// same stretch of tape, frames 25000..50000.
ArrangementPtr rangeFixture(SeqIds& ids) {
    Clip c = makeClip(1, 1000, 1000);
    c.notes = {makeNote(0, 100, 60), makeNote(250, 100, 62), makeNote(500, 100, 65), makeNote(750, 100, 67)};
    ArrangementPtr a = insertClip(*emptyArrangement(), kTrack, c, ids);
    return insertRegion(*a, kTrack, makeRegion(5, 7, 25000, 25000, 100), ids);
}

}  // namespace

TEST_CASE("edit: ranges convert between ticks and frames") {
    const ArrangementPtr a = emptyArrangement();
    TapeRange r = rangeFromTicks(*a, 1200, 1600);
    CHECK(r.tickStart == 1200);
    CHECK(r.tickEnd == 1600);
    CHECK(r.frameStart == 30000);
    CHECK(r.frameEnd == 40000);

    r = rangeFromFrames(*a, 30000, 40000);
    CHECK(r.tickStart == 1200);
    CHECK(r.tickEnd == 1600);
    CHECK(r.frameStart == 30000);
    CHECK(r.frameEnd == 40000);

    // Either order, and never off the tape.
    r = rangeFromTicks(*a, 1600, 1200);
    CHECK(r.tickStart == 1200);
    CHECK(r.tickEnd == 1600);
    r = rangeFromTicks(*a, -50, INT64_MAX);
    CHECK(r.tickStart == 0);
    CHECK(r.tickEnd == tapeLengthTicks(*a));
    CHECK(r.frameStart == 0);
    CHECK(r.frameEnd == kTapeFrames);
    r = rangeFromFrames(*a, INT64_MIN, INT64_MAX);
    CHECK(r.frameStart == 0);
    CHECK(r.frameEnd == kTapeFrames);
    CHECK(r.tickEnd == tapeLengthTicks(*a));

    // The tempo sets the exchange rate.
    const ArrangementPtr slow = setTempo(*a, 60.0);
    r = rangeFromTicks(*slow, 1200, 1600);
    CHECK(r.frameStart == 60000);
    CHECK(r.frameEnd == 80000);
}

TEST_CASE("edit: eraseRange") {
    SeqIds ids;
    const ArrangementPtr a = rangeFixture(ids);
    const TapeRange range = rangeFromTicks(*a, 1200, 1600);

    SUBCASE("clips and regions") {
        const ArrangementPtr b = eraseRange(*a, kTrack, range, kRangeBoth, ids);
        NR_CHECK_VALID(b);
        CHECK(clipsText(*b, kTrack) == "1:1000-1200 1000:1600-2000");
        CHECK(regionsText(*b, kTrack) == "5:25000-30000@100 1001:40000-50000@15100");
        for (int t = 0; t < kTracks; ++t) {
            if (t != kTrack) CHECK(a->tracks[size_t(t)] == b->tracks[size_t(t)]);
        }
    }
    SUBCASE("clips only") {
        const ArrangementPtr b = eraseRange(*a, kTrack, range, kRangeClips, ids);
        NR_CHECK_VALID(b);
        CHECK(clipsText(*b, kTrack) == "1:1000-1200 1000:1600-2000");
        CHECK(regionsText(*b, kTrack) == "5:25000-50000@100");
    }
    SUBCASE("regions only") {
        const ArrangementPtr b = eraseRange(*a, kTrack, range, kRangeRegions, ids);
        NR_CHECK_VALID(b);
        CHECK(clipsText(*b, kTrack) == "1:1000-2000");
        CHECK(regionsText(*b, kTrack) == "5:25000-30000@100 1000:40000-50000@15100");
        CHECK(clipById(*b, 1).clip == clipById(*a, 1).clip);
    }
    SUBCASE("nothing there, nothing asked, or nowhere") {
        CHECK(identical(*a, *eraseRange(*a, kTrack, rangeFromTicks(*a, 5000, 6000), kRangeBoth, ids)));
        CHECK(identical(*a, *eraseRange(*a, kTrack, rangeFromTicks(*a, 1500, 1500), kRangeBoth, ids)));
        CHECK(identical(*a, *eraseRange(*a, kTrack, range, 0, ids)));
        CHECK(identical(*a, *eraseRange(*a, 0, range, kRangeBoth, ids)));
        CHECK(identical(*a, *eraseRange(*a, 12, range, kRangeBoth, ids)));
        CHECK(ids.next == 1000);
    }
    SUBCASE("the whole tape") {
        const ArrangementPtr b = eraseRange(*a, kTrack, rangeFromTicks(*a, 0, INT64_MAX), kRangeBoth, ids);
        NR_CHECK_VALID(b);
        CHECK(b->tracks[kTrack]->clips.empty());
        CHECK(b->tracks[kTrack]->regions.empty());
    }
}

TEST_CASE("edit: copy, lift, and drop a range") {
    SeqIds ids;
    const ArrangementPtr a = rangeFixture(ids);
    const TapeRange range = rangeFromTicks(*a, 1200, 1600);

    const Clipboard copied = copyRange(*a, kTrack, range, kRangeBoth);
    CHECK(copied.kinds == kRangeBoth);
    CHECK(copied.ticks == 400);
    CHECK(copied.frames == 10000);
    REQUIRE(copied.clips.size() == 1);
    CHECK(copied.clips[0].id == 0);
    CHECK(copied.clips[0].start == 0);
    CHECK(copied.clips[0].length == 400);
    REQUIRE(copied.clips[0].notes.size() == 2);
    CHECK(copied.clips[0].notes[0].start == 50);
    CHECK(copied.clips[0].notes[0].pitch == 62);
    CHECK(copied.clips[0].notes[1].start == 300);
    CHECK(copied.clips[0].notes[1].pitch == 65);
    REQUIRE(copied.regions.size() == 1);
    CHECK(copied.regions[0].id == 0);
    CHECK(copied.regions[0].take == 7);
    CHECK(copied.regions[0].start == 0);
    CHECK(copied.regions[0].length == 10000);
    CHECK(copied.regions[0].offset == 5100);
    CHECK_FALSE(copied.empty());

    // Lift is copy plus erase.
    Clipboard lifted;
    const ArrangementPtr b = liftRange(*a, kTrack, range, kRangeBoth, &lifted, ids);
    NR_CHECK_VALID(b);
    CHECK(clipsText(*b, kTrack) == "1:1000-1200 1000:1600-2000");
    CHECK(regionsText(*b, kTrack) == "5:25000-30000@100 1001:40000-50000@15100");
    CHECK(lifted.clips.size() == 1);
    CHECK(lifted.regions.size() == 1);
    CHECK(equal(lifted.clips[0], copied.clips[0]));
    CHECK(equal(lifted.regions[0], copied.regions[0]));

    // Drop on another track.
    const ArrangementPtr c = dropClipboard(*b, 4, rangeFromTicks(*b, 3000, 3000), lifted, ids);
    NR_CHECK_VALID(c);
    CHECK(clipsText(*c, 4) == "1002:3000-3400");
    CHECK(regionsText(*c, 4) == "1003:75000-85000@5100");
    CHECK(clipById(*c, 1002).clip->notes.size() == 2);
    CHECK(b->tracks[kTrack] == c->tracks[kTrack]);

    // Drop back where it came from: the tape plays what it played before the lift.
    const ArrangementPtr d = dropClipboard(*b, kTrack, range, lifted, ids);
    NR_CHECK_VALID(d);
    CHECK(clipsText(*d, kTrack) == "1:1000-1200 1004:1200-1600 1000:1600-2000");
    for (const Region& piece : d->tracks[kTrack]->regions) {
        for (int64_t f = piece.start; f < piece.start + piece.length; f += 97) {
            REQUIRE(takeFrameAt(piece, f) == 100 + (f - 25000));
        }
    }
    CHECK(contentEndFrames(*d) == 50000);
}

TEST_CASE("edit: a drop replaces the whole lifted length, silence included") {
    SeqIds ids;
    const ArrangementPtr a = rangeFixture(ids);
    // Lift a stretch that begins 500 ticks before the clip: half silence, half clip.
    Clipboard cb;
    liftRange(*a, kTrack, rangeFromTicks(*a, 500, 1500), kRangeClips, &cb, ids);
    REQUIRE(cb.kinds == kRangeClips);
    REQUIRE(cb.ticks == 1000);
    REQUIRE(cb.clips.size() == 1);
    CHECK(cb.clips[0].start == 500);
    CHECK(cb.clips[0].length == 500);
    CHECK(cb.regions.empty());

    // Track 6 has one long clip and a region. Dropping at 5000 clears 5000..6000 of clips.
    ArrangementPtr b = insertClip(*a, 6, makeClip(20, 4000, 4000), ids);
    b = insertRegion(*b, 6, makeRegion(21, 9, 0, 400000), ids);
    const uint32_t firstNew = ids.next;
    const ArrangementPtr c = dropClipboard(*b, 6, rangeFromTicks(*b, 5000, 5000), cb, ids);
    NR_CHECK_VALID(c);
    CHECK(clipsText(*c, 6) == "20:4000-5000 " + std::to_string(firstNew + 1) + ":5500-6000 " +
                                  std::to_string(firstNew) + ":6000-8000");
    CHECK(regionsText(*c, 6) == "21:0-400000@0");   // the clipboard held no regions
    for (int t = 0; t < kTracks; ++t) {
        if (t != 6) CHECK(b->tracks[size_t(t)] == c->tracks[size_t(t)]);
    }
}

TEST_CASE("edit: drops at the edges of the tape, and empty clipboards") {
    SeqIds ids;
    const ArrangementPtr a = rangeFixture(ids);
    Clipboard cb = copyRange(*a, kTrack, rangeFromTicks(*a, 1000, 2000), kRangeBoth);

    // At the very end: only what fits stays.
    const int64_t tape = tapeLengthTicks(*a);
    const ArrangementPtr end = dropClipboard(*a, 0, rangeFromTicks(*a, tape - 300, tape - 300), cb, ids);
    NR_CHECK_VALID(end);
    REQUIRE(end->tracks[0]->clips.size() == 1);
    CHECK(end->tracks[0]->clips[0]->start == tape - 300);
    CHECK(end->tracks[0]->clips[0]->length == 300);
    REQUIRE(end->tracks[0]->regions.size() == 1);
    CHECK(end->tracks[0]->regions[0].start == kTapeFrames - 7500);
    CHECK(end->tracks[0]->regions[0].length == 7500);

    // Positions before the tape start are treated as the start.
    TapeRange early;
    early.tickStart = -500;
    early.frameStart = -500;
    const ArrangementPtr start = dropClipboard(*a, 0, early, cb, ids);
    NR_CHECK_VALID(start);
    CHECK(start->tracks[0]->clips[0]->start == 0);
    CHECK(start->tracks[0]->regions[0].start == 0);

    // An empty clipboard, or a bad track, changes nothing.
    CHECK(identical(*a, *dropClipboard(*a, 0, rangeFromTicks(*a, 0, 0), Clipboard(), ids)));
    CHECK(identical(*a, *dropClipboard(*a, -2, rangeFromTicks(*a, 0, 0), cb, ids)));
    const Clipboard nothing = copyRange(*a, 3, rangeFromTicks(*a, 0, 100), kRangeBoth);
    CHECK(nothing.empty());
    CHECK(nothing.ticks == 100);
    // Dropping a stretch of silence onto an empty track changes nothing either.
    CHECK(identical(*a, *dropClipboard(*a, 3, rangeFromTicks(*a, 0, 0), nothing, ids)));
    // But onto the fixture's track it erases, as tape would.
    const ArrangementPtr wiped = dropClipboard(*a, kTrack, rangeFromTicks(*a, 1000, 1000), nothing, ids);
    NR_CHECK_VALID(wiped);
    CHECK(clipsText(*wiped, kTrack) == "1:1100-2000");

    // A clipboard put together by hand is tidied on the way in.
    Clipboard rough;
    rough.kinds = kRangeBoth;
    rough.ticks = 100;
    rough.frames = 100;
    rough.clips = {makeClip(0, 50, 200), makeClip(0, 0, 100), makeClip(0, 10, 0)};
    rough.regions = {makeRegion(0, 3, 0, 50, -10), makeRegion(0, 0, 0, 50), makeRegion(0, 4, 20, 50)};
    const ArrangementPtr tidy = dropClipboard(*a, 7, rangeFromTicks(*a, 100, 100), rough, ids);
    NR_CHECK_VALID(tidy);
}
