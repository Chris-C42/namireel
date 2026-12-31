// SPDX-License-Identifier: GPL-3.0-or-later
// Settings, the chord lane, queries, and validate().
#include <cmath>
#include <limits>
#include <memory>
#include <string>
#include <vector>

#include "doctest.h"

#include "helpers.h"
#include "model/compare.h"
#include "model/edit.h"
#include "model/music.h"

using namespace nr;
using namespace nrtest;

namespace {

const int64_t kTape120 = 1382400;

std::string chordsText(const Arrangement& a) {
    std::string s;
    for (const ChordEvent& e : a.chords) {
        if (!s.empty()) s += " ";
        s += std::to_string(int(e.chord.degree)) + ":" + std::to_string(e.start) + "-" + std::to_string(e.start + e.length);
    }
    return s;
}

ChordEvent chordEvent(int degree, int64_t start, int64_t length) {
    ChordEvent e;
    e.chord.degree = int8_t(degree);
    e.start = start;
    e.length = length;
    return e;
}

// Checks that validate() rejects an arrangement and that its reason mentions `expect`.
void checkInvalid(const Arrangement& a, const char* expect) {
    std::string why;
    CHECK_FALSE(validate(a, &why));
    CAPTURE(why);
    CHECK(why.find(expect) != std::string::npos);
    CHECK_FALSE(validate(a));   // the reason is optional
}

// A copy of an arrangement's lane that a test may spoil.
TrackLane& editableLane(Arrangement& a, int track) {
    auto copy = std::make_shared<TrackLane>(*a.tracks[size_t(track)]);
    a.tracks[size_t(track)] = copy;
    return *copy;
}

}  // namespace

TEST_CASE("settings: loop") {
    const ArrangementPtr a = emptyArrangement();
    ArrangementPtr b = setLoop(*a, true, 960, 3840);
    NR_CHECK_VALID(b);
    CHECK(b->loop);
    CHECK(b->loopIn == 960);
    CHECK(b->loopOut == 3840);
    for (int t = 0; t < kTracks; ++t) CHECK(a->tracks[size_t(t)] == b->tracks[size_t(t)]);

    b = setLoop(*a, true, 3840, 960);   // either order
    CHECK(b->loopIn == 960);
    CHECK(b->loopOut == 3840);

    b = setLoop(*a, true, -100, INT64_MAX);
    NR_CHECK_VALID(b);
    CHECK(b->loopIn == 0);
    CHECK(b->loopOut == kTape120);
    CHECK(b->loop);

    b = setLoop(*a, true, 500, 500);   // an empty loop cannot be on
    NR_CHECK_VALID(b);
    CHECK_FALSE(b->loop);
    CHECK(b->loopIn == 500);

    b = setLoop(*a, false, 100, 200);   // the points are kept while it is off
    NR_CHECK_VALID(b);
    CHECK_FALSE(b->loop);
    CHECK(b->loopOut == 200);

    CHECK(identical(*a, *setLoop(*a, false, 0, 0)));
    CHECK(identical(*b, *setLoop(*b, false, 100, 200)));
}

TEST_CASE("settings: tempo limits, and a slower tempo trims clips to the shorter tape") {
    SeqIds ids;
    ArrangementPtr a = emptyArrangement();
    CHECK(setTempo(*a, 90.0)->bpm == 90.0);
    CHECK(setTempo(*a, 10.0)->bpm == kMinBpm);
    CHECK(setTempo(*a, 1000.0)->bpm == kMaxBpm);
    CHECK(identical(*a, *setTempo(*a, 120.0)));
    CHECK(identical(*a, *setTempo(*a, std::numeric_limits<double>::quiet_NaN())));

    // At 120 the tape is 1382400 ticks; at 60 it is half that.
    Clip late = makeClip(1, 1000000, 100);
    Clip across = makeClip(2, 691000, 1000);
    across.notes = {makeNote(100, 50, 60), makeNote(300, 200, 62), makeNote(700, 50, 64)};
    a = insertClip(*a, 0, late, ids);
    a = insertClip(*a, 0, across, ids);
    a = insertClip(*a, 3, makeClip(3, 0, 5000), ids);
    a = insertRegion(*a, 0, makeRegion(4, 9, kTapeFrames - 1000, 1000), ids);
    a = insertChordEvent(*a, chordEvent(1, 690000, 5000));
    a = insertChordEvent(*a, chordEvent(2, 900000, 100));
    a = setLoop(*a, true, 600000, 1200000);
    NR_REQUIRE_VALID(a);

    const ArrangementPtr slow = setTempo(*a, 60.0);
    NR_CHECK_VALID(slow);
    CHECK(tapeLengthTicks(*slow) == 691200);
    // The clip beyond the new end is gone; the one across it is cut there, notes and all.
    REQUIRE(slow->tracks[0]->clips.size() == 1);
    const Clip& cut = *slow->tracks[0]->clips[0];
    CHECK(cut.id == 2);
    CHECK(cut.start == 691000);
    CHECK(cut.length == 200);
    REQUIRE(cut.notes.size() == 1);
    CHECK(cut.notes[0].start == 100);
    CHECK(cut.notes[0].length == 50);
    // Regions are in frames and do not care.
    CHECK(slow->tracks[0]->regions.size() == 1);
    CHECK(slow->tracks[0]->regions[0].start == kTapeFrames - 1000);
    // A track with nothing over the end keeps its lane.
    CHECK(slow->tracks[3] == a->tracks[3]);
    CHECK(chordsText(*slow) == "1:690000-691200");
    CHECK(slow->loopIn == 600000);
    CHECK(slow->loopOut == 691200);
    CHECK(slow->loop);
    CHECK(ids.next == 1000);

    // A loop that falls entirely off the shorter tape is switched off.
    const ArrangementPtr far = setLoop(*a, true, 1000000, 1200000);
    const ArrangementPtr slowFar = setTempo(*far, 60.0);
    NR_CHECK_VALID(slowFar);
    CHECK_FALSE(slowFar->loop);

    // A faster tempo only makes room.
    const ArrangementPtr fast = setTempo(*a, 240.0);
    NR_CHECK_VALID(fast);
    CHECK(fast->tracks[0] == a->tracks[0]);
    CHECK(tapeLengthTicks(*fast) == 2764800);
}

TEST_CASE("settings: time signature, key, swing, machine") {
    const ArrangementPtr a = emptyArrangement();

    ArrangementPtr b = setTimeSignature(*a, 7, 8);
    NR_CHECK_VALID(b);
    CHECK(b->sigNum == 7);
    CHECK(b->sigDen == 8);
    b = setTimeSignature(*a, 0, 3);
    NR_CHECK_VALID(b);
    CHECK(b->sigNum == 1);
    CHECK(b->sigDen == 2);      // 3 is as near to 2 as to 4: the lower one
    b = setTimeSignature(*a, 99, 100);
    NR_CHECK_VALID(b);
    CHECK(b->sigNum == 32);
    CHECK(b->sigDen == 32);
    CHECK(setTimeSignature(*a, 4, -5)->sigDen == 1);
    CHECK(setTimeSignature(*a, 4, 12)->sigDen == 8);
    CHECK(setTimeSignature(*a, 4, 13)->sigDen == 16);
    CHECK(identical(*a, *setTimeSignature(*a, 4, 4)));

    b = setKey(*a, 9, kScaleNaturalMinor);
    NR_CHECK_VALID(b);
    CHECK(b->root == 9);
    CHECK(b->scale == kScaleNaturalMinor);
    CHECK(setKey(*a, 14, 0)->root == 2);
    CHECK(setKey(*a, -1, 0)->root == 11);
    CHECK(setKey(*a, 0, 999)->scale == kScaleChromatic);
    CHECK(setKey(*a, 0, -3)->scale == kScaleMajor);
    CHECK(identical(*a, *setKey(*a, 0, 0)));

    CHECK(setSwing(*a, 0.3f)->swing == 0.3f);
    CHECK(setSwing(*a, 4.f)->swing == 1.f);
    CHECK(setSwing(*a, -4.f)->swing == 0.f);
    CHECK(identical(*a, *setSwing(*a, std::numeric_limits<float>::quiet_NaN())));
    CHECK(identical(*a, *setSwing(*a, 0.f)));

    CHECK(setMachine(*a, "nami.cassette")->machine == "nami.cassette");
    CHECK(identical(*a, *setMachine(*a, "")));
    CHECK(identical(*a, *setMachine(*a, "nami.clean")));

    // None of these touch the lanes.
    b = setMachine(*setSwing(*setKey(*setTimeSignature(*a, 3, 4), 5, 2), 0.5f), "x");
    NR_CHECK_VALID(b);
    for (int t = 0; t < kTracks; ++t) CHECK(a->tracks[size_t(t)] == b->tracks[size_t(t)]);
}

TEST_CASE("chord lane: inserting trims what is there") {
    ArrangementPtr a = insertChordEvent(*emptyArrangement(), chordEvent(0, 0, 3840));
    a = insertChordEvent(*a, chordEvent(3, 3840, 3840));
    a = insertChordEvent(*a, chordEvent(4, 7680, 3840));
    NR_CHECK_VALID(a);
    CHECK(chordsText(*a) == "0:0-3840 3:3840-7680 4:7680-11520");

    // Over the middle of one: it is cut in two.
    ArrangementPtr b = insertChordEvent(*a, chordEvent(5, 960, 960));
    NR_CHECK_VALID(b);
    CHECK(chordsText(*b) == "0:0-960 5:960-1920 0:1920-3840 3:3840-7680 4:7680-11520");

    // Across several.
    b = insertChordEvent(*a, chordEvent(5, 1920, 7680));
    NR_CHECK_VALID(b);
    CHECK(chordsText(*b) == "0:0-1920 5:1920-9600 4:9600-11520");

    // Off the tape, or empty.
    CHECK(identical(*a, *insertChordEvent(*a, chordEvent(5, kTape120, 10))));
    CHECK(identical(*a, *insertChordEvent(*a, chordEvent(5, 100, 0))));
    b = insertChordEvent(*a, chordEvent(5, -100, 200));
    NR_CHECK_VALID(b);
    CHECK(chordsText(*b) == "5:0-100 0:100-3840 3:3840-7680 4:7680-11520");

    b = eraseChordRange(*a, 1920, 9600);
    NR_CHECK_VALID(b);
    CHECK(chordsText(*b) == "0:0-1920 4:9600-11520");
    CHECK(identical(*a, *eraseChordRange(*a, 20000, 30000)));
    CHECK(chordsText(*eraseChordRange(*a, 9600, 1920)) == "0:0-1920 4:9600-11520");

    REQUIRE(chordEventAt(*a, 0) != nullptr);
    CHECK(chordEventAt(*a, 0)->chord.degree == 0);
    CHECK(chordEventAt(*a, 3839)->chord.degree == 0);
    CHECK(chordEventAt(*a, 3840)->chord.degree == 3);
    CHECK(chordEventAt(*a, 11519)->chord.degree == 4);
    CHECK(chordEventAt(*a, 11520) == nullptr);
    CHECK(chordEventAt(*a, -1) == nullptr);
    CHECK(chordEventAt(*b, 5000) == nullptr);

    // The lane does not disturb the tracks.
    for (int t = 0; t < kTracks; ++t) CHECK(a->tracks[size_t(t)] == emptyArrangement()->tracks[size_t(t)]);
}

TEST_CASE("chord lane: the progression list") {
    Chord one;
    Chord two;
    two.degree = 4;
    two.extensions = kExt7;
    const ArrangementPtr a = setProgression(*emptyArrangement(), {one, two});
    NR_CHECK_VALID(a);
    REQUIRE(a->progression.size() == 2);
    CHECK(equal(a->progression[1], two));
    CHECK(identical(*a, *setProgression(*a, {one, two})));
    CHECK_FALSE(identical(*a, *setProgression(*a, {two, one})));
    CHECK(setProgression(*a, {})->progression.empty());
}

TEST_CASE("queries: clipAt, regionAt, and lookups by id") {
    SeqIds ids;
    ArrangementPtr a = insertClip(*emptyArrangement(), 2, makeClip(1, 1000, 500), ids);
    a = insertClip(*a, 2, makeClip(2, 1500, 500), ids);
    a = insertClip(*a, 5, makeClip(3, 0, 100), ids);
    a = insertRegion(*a, 2, makeRegion(10, 7, 48000, 48000), ids);
    a = insertRegion(*a, 6, makeRegion(11, 8, 0, 10), ids);

    // A clip covers its start but not its end.
    CHECK_FALSE(clipAt(*a, 2, 999));
    REQUIRE(clipAt(*a, 2, 1000));
    CHECK(clipAt(*a, 2, 1000).clip->id == 1);
    CHECK(clipAt(*a, 2, 1000).track == 2);
    CHECK(clipAt(*a, 2, 1000).index == 0);
    CHECK(clipAt(*a, 2, 1499).clip->id == 1);
    CHECK(clipAt(*a, 2, 1500).clip->id == 2);
    CHECK(clipAt(*a, 2, 1500).index == 1);
    CHECK(clipAt(*a, 2, 1999).clip->id == 2);
    CHECK_FALSE(clipAt(*a, 2, 2000));
    CHECK_FALSE(clipAt(*a, 3, 1000));
    CHECK_FALSE(clipAt(*a, -1, 1000));
    CHECK_FALSE(clipAt(*a, kTracks, 1000));

    CHECK_FALSE(regionAt(*a, 2, 47999));
    REQUIRE(regionAt(*a, 2, 48000));
    CHECK(regionAt(*a, 2, 48000).region->id == 10);
    CHECK(regionAt(*a, 2, 95999).region->take == 7);
    CHECK_FALSE(regionAt(*a, 2, 96000));
    CHECK_FALSE(regionAt(*a, 0, 48000));
    CHECK_FALSE(regionAt(*a, 99, 48000));

    const ClipHit c = clipById(*a, 3);
    REQUIRE(c);
    CHECK(c.track == 5);
    CHECK(c.index == 0);
    CHECK(c.clip->length == 100);
    CHECK_FALSE(clipById(*a, 10));   // 10 is a region
    CHECK_FALSE(clipById(*a, 0));

    const RegionHit r = regionById(*a, 11);
    REQUIRE(r);
    CHECK(r.track == 6);
    CHECK(r.region->take == 8);
    CHECK_FALSE(regionById(*a, 1));
    CHECK_FALSE(regionById(*a, 0));

    // A hit keeps its clip alive after the arrangement has gone.
    ClipHit kept;
    {
        const ArrangementPtr brief = insertClip(*emptyArrangement(), 0, makeClip(77, 0, 10), ids);
        kept = clipById(*brief, 77);
    }
    REQUIRE(kept);
    CHECK(kept.clip->id == 77);
}

TEST_CASE("queries: usedTakes and the end of the content") {
    SeqIds ids;
    ArrangementPtr a = emptyArrangement();
    CHECK(usedTakes(*a).empty());
    CHECK(contentEndFrames(*a) == 0);
    CHECK(contentEndTicks(*a) == 0);

    a = insertRegion(*a, 0, makeRegion(1, 9, 0, 100), ids);
    a = insertRegion(*a, 0, makeRegion(2, 3, 200, 100), ids);
    a = insertRegion(*a, 4, makeRegion(3, 9, 0, 100), ids);
    a = insertRegion(*a, 7, makeRegion(4, 5, 96000, 4000), ids);
    CHECK(usedTakes(*a) == std::vector<TakeId>{3, 5, 9});
    CHECK(contentEndFrames(*a) == 100000);
    CHECK(contentEndTicks(*a) == 4000);   // 100000 frames at 25 frames per tick

    a = insertClip(*a, 1, makeClip(5, 0, 4800), ids);
    CHECK(contentEndFrames(*a) == 120000);
    CHECK(contentEndTicks(*a) == 4800);

    // Take 3 is no longer used once its only region is gone.
    CHECK(usedTakes(*removeRegion(*a, 2)) == std::vector<TakeId>{5, 9});
    // A split region still uses its take, once.
    CHECK(usedTakes(*splitRegion(*a, 2, 250, ids)) == std::vector<TakeId>{3, 5, 9});

    // The end follows the tempo for clips but not for regions.
    const ArrangementPtr slow = setTempo(*a, 60.0);
    CHECK(contentEndFrames(*slow) == 240000);
    CHECK(contentEndTicks(*slow) == 4800);
}

TEST_CASE("edit functions mend an arrangement that has null tracks") {
    SeqIds ids;
    const Arrangement raw;   // default-constructed: every track pointer is null
    CHECK_FALSE(validate(raw));
    const ArrangementPtr a = insertClip(raw, 3, makeClip(1, 0, 100), ids);
    NR_CHECK_VALID(a);
    CHECK(a->tracks[3]->clips.size() == 1);
    NR_CHECK_VALID(setSwing(raw, 0.2f));
    NR_CHECK_VALID(removeClip(raw, 5));
    NR_CHECK_VALID(insertRegion(raw, 0, makeRegion(1, 1, 0, 10), ids));
    CHECK(usedTakes(raw).empty());
    CHECK(contentEndFrames(raw) == 0);
    CHECK_FALSE(clipAt(raw, 0, 0));
    CHECK_FALSE(regionById(raw, 1));
    CHECK(copyRange(raw, 0, rangeFromTicks(raw, 0, 100), kRangeBoth).empty());

    // A tempo that is not a number cannot give a tape length; it is replaced.
    Arrangement broken = *emptyArrangement();
    broken.bpm = std::numeric_limits<double>::quiet_NaN();
    NR_CHECK_VALID(insertClip(broken, 0, makeClip(1, 0, 100), ids));
    broken.bpm = 0.0;
    NR_CHECK_VALID(insertClip(broken, 0, makeClip(1, 0, 100), ids));
}

TEST_CASE("validate: rejects each kind of broken arrangement and says why") {
    SeqIds ids;
    ArrangementPtr good = insertClip(*emptyArrangement(), 0, makeClip(1, 1000, 1000), ids);
    good = insertClip(*good, 0, makeClip(2, 3000, 1000), ids);
    good = insertRegion(*good, 0, makeRegion(3, 7, 0, 1000), ids);
    good = insertRegion(*good, 0, makeRegion(4, 7, 2000, 1000), ids);
    good = insertClip(*good, 1, makeClip(5, 0, 100), ids);
    std::string why = "untouched";
    REQUIRE(validate(*good, &why));
    CHECK(why == "untouched");

    SUBCASE("settings") {
        Arrangement a = *good;
        a.bpm = 20.0;
        checkInvalid(a, "tempo");
        a = *good;
        a.bpm = std::numeric_limits<double>::infinity();
        checkInvalid(a, "tempo");
        a = *good;
        a.sigNum = 0;
        checkInvalid(a, "numerator");
        a = *good;
        a.sigDen = 3;
        checkInvalid(a, "denominator");
        a = *good;
        a.sigDen = 64;
        checkInvalid(a, "denominator");
        a = *good;
        a.root = 12;
        checkInvalid(a, "root");
        a = *good;
        a.scale = uint8_t(scaleCount());
        checkInvalid(a, "scale");
        a = *good;
        a.swing = 1.5f;
        checkInvalid(a, "swing");
        a = *good;
        a.swing = std::numeric_limits<float>::quiet_NaN();
        checkInvalid(a, "swing");
    }
    SUBCASE("loop") {
        Arrangement a = *good;
        a.loopIn = 500;
        a.loopOut = 100;
        checkInvalid(a, "loop");
        a = *good;
        a.loopIn = -1;
        checkInvalid(a, "loop");
        a = *good;
        a.loopOut = kTape120 + 1;
        checkInvalid(a, "loop");
        a = *good;
        a.loop = true;   // on, but in == out
        checkInvalid(a, "loop");
    }
    SUBCASE("null pointers") {
        Arrangement a = *good;
        a.tracks[6] = nullptr;
        checkInvalid(a, "track 6");
        a = *good;
        editableLane(a, 0).clips[0] = nullptr;
        checkInvalid(a, "null");
    }
    SUBCASE("clip order, overlap, length, tape, ids") {
        Arrangement a = *good;
        TrackLane* lane = &editableLane(a, 0);
        std::swap(lane->clips[0], lane->clips[1]);
        checkInvalid(a, "out of order");

        a = *good;
        lane = &editableLane(a, 0);
        lane->clips[0] = std::make_shared<Clip>(makeClip(1, 1000, 2001));   // one tick into the next
        checkInvalid(a, "overlaps");

        a = *good;
        lane = &editableLane(a, 0);
        lane->clips[0] = std::make_shared<Clip>(makeClip(1, 1000, 2000));   // touching is fine
        CHECK(validate(a));

        a = *good;
        lane = &editableLane(a, 0);
        lane->clips[0] = std::make_shared<Clip>(makeClip(1, 1000, 0));
        checkInvalid(a, "length");

        a = *good;
        lane = &editableLane(a, 0);
        lane->clips[0] = std::make_shared<Clip>(makeClip(1, -1, 10));
        checkInvalid(a, "off the tape");

        a = *good;
        lane = &editableLane(a, 0);
        lane->clips[1] = std::make_shared<Clip>(makeClip(2, kTape120 - 10, 11));
        checkInvalid(a, "off the tape");

        a = *good;
        lane = &editableLane(a, 0);
        lane->clips[1] = std::make_shared<Clip>(makeClip(2, kTape120 - 10, 10));   // right up to the end
        CHECK(validate(a));

        a = *good;
        lane = &editableLane(a, 0);
        lane->clips[0] = std::make_shared<Clip>(makeClip(0, 1000, 1000));
        checkInvalid(a, "id is 0");

        a = *good;
        lane = &editableLane(a, 0);
        lane->clips[0] = std::make_shared<Clip>(makeClip(5, 1000, 1000));   // 5 is on track 1 too
        checkInvalid(a, "share an id");

        a = *good;
        lane = &editableLane(a, 0);
        Clip looped = makeClip(1, 1000, 1000);
        looped.loopLength = -1;
        lane->clips[0] = std::make_shared<Clip>(looped);
        checkInvalid(a, "loop length");
    }
    SUBCASE("notes") {
        auto withNotes = [&](std::vector<Note> list) {
            Arrangement a = *good;
            Clip c = makeClip(1, 1000, 1000);
            c.notes = std::move(list);
            editableLane(a, 0).clips[0] = std::make_shared<Clip>(c);
            return a;
        };
        CHECK(validate(withNotes({makeNote(0, 10, 60), makeNote(0, 10, 61), makeNote(990, 10, 62)})));
        checkInvalid(withNotes({makeNote(500, 10, 60), makeNote(100, 10, 61)}), "out of order");
        checkInvalid(withNotes({makeNote(1000, 10, 60)}), "outside the clip");
        checkInvalid(withNotes({makeNote(-1, 10, 60)}), "outside the clip");
        checkInvalid(withNotes({makeNote(995, 10, 60)}), "length");
        checkInvalid(withNotes({makeNote(5, 0, 60)}), "length");
        checkInvalid(withNotes({makeNote(5, 10, 200)}), "pitch");
        checkInvalid(withNotes({makeNote(5, 10, 60, 0)}), "velocity");
        checkInvalid(withNotes({makeNote(5, 10, 60, 128)}), "velocity");
        Note chancy = makeNote(5, 10, 60);
        chancy.chance = 101;
        checkInvalid(withNotes({chancy}), "chance");
        Note still = makeNote(5, 10, 60);
        still.ratchet = 0;
        checkInvalid(withNotes({still}), "ratchet");
    }
    SUBCASE("automation") {
        auto withLane = [&](AutoLane lane) {
            Arrangement a = *good;
            Clip c = makeClip(1, 1000, 1000);
            c.lanes.push_back(std::move(lane));
            editableLane(a, 0).clips[0] = std::make_shared<Clip>(c);
            return a;
        };
        AutoLane ok;
        ok.points = {{0, 0.f}, {500, 1.f}, {500, 0.5f}, {1000, 0.25f}};   // a step is allowed
        CHECK(validate(withLane(ok)));
        AutoLane l = ok;
        l.slot = 5;   // 4 is the second modulation source (wave 11)
        checkInvalid(withLane(l), "slot");
        l = ok;
        l.param = kParamsPerModule;
        checkInvalid(withLane(l), "parameter");
        l = ok;
        l.points = {{500, 0.f}, {100, 0.f}};
        checkInvalid(withLane(l), "out of order");
        l = ok;
        l.points = {{1001, 0.f}};
        checkInvalid(withLane(l), "outside the clip");
        l = ok;
        l.points = {{10, 1.5f}};
        checkInvalid(withLane(l), "value");
        l = ok;
        l.points = {{10, std::numeric_limits<float>::quiet_NaN()}};
        checkInvalid(withLane(l), "value");
    }
    SUBCASE("regions") {
        Arrangement a = *good;
        TrackLane* lane = &editableLane(a, 0);
        std::swap(lane->regions[0], lane->regions[1]);
        checkInvalid(a, "out of order");

        a = *good;
        editableLane(a, 0).regions[0].length = 2001;
        checkInvalid(a, "overlaps");
        a = *good;
        editableLane(a, 0).regions[0].length = 2000;   // touching is fine
        CHECK(validate(a));
        a = *good;
        editableLane(a, 0).regions[0].length = 0;
        checkInvalid(a, "length");
        a = *good;
        editableLane(a, 0).regions[0].start = -5;
        checkInvalid(a, "off the tape");
        a = *good;
        editableLane(a, 0).regions[1].length = kTapeFrames;
        checkInvalid(a, "off the tape");
        a = *good;
        editableLane(a, 0).regions[0].take = 0;
        checkInvalid(a, "take");
        a = *good;
        editableLane(a, 0).regions[0].id = 0;
        checkInvalid(a, "id is 0");
        a = *good;
        editableLane(a, 0).regions[0].id = 4;
        checkInvalid(a, "share an id");
        a = *good;
        editableLane(a, 0).regions[0].offset = -1;
        checkInvalid(a, "offset");
        a = *good;
        editableLane(a, 0).regions[0].gain = -0.5f;
        checkInvalid(a, "gain");
        a = *good;
        editableLane(a, 0).regions[0].gain = std::numeric_limits<float>::infinity();
        checkInvalid(a, "gain");
    }
    SUBCASE("chord lane") {
        Arrangement a = *good;
        a.chords = {chordEvent(0, 100, 100), chordEvent(1, 150, 100)};
        checkInvalid(a, "chord 1");
        a.chords = {chordEvent(0, 100, 0)};
        checkInvalid(a, "chord 0");
        a.chords = {chordEvent(0, kTape120, 1)};
        checkInvalid(a, "off the tape");
        a.chords = {chordEvent(0, 100, 100), chordEvent(1, 200, 100)};
        CHECK(validate(a));
    }
}
