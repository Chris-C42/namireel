// SPDX-License-Identifier: GPL-3.0-or-later
// Tape craft at the model's level: the piece under a point, cuts, joins, several tracks at
// once, and markers. Looping clips and reversed regions get their own cases, since a cut or a
// join has to turn the one and mirror the other.
#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

#include "doctest.h"

#include "helpers.h"
#include "model/compare.h"
#include "model/document.h"
#include "model/edit.h"
#include "model/names.h"
#include "model/project_io.h"
#include "model/tape_edit.h"
#include "model/wav_file.h"

using namespace nr;
using namespace nrtest;

namespace {

const int64_t kBar = 4 * kPPQ;
const int64_t kBarFrames = kBar * 25;   // at 120 BPM, the tempo of an empty arrangement

std::string clipsText(const Arrangement& a, int track) {
    std::string s;
    for (const auto& c : a.tracks[size_t(track)]->clips) {
        if (!s.empty()) s += " ";
        s += std::to_string(c->id) + ":" + std::to_string(c->start) + "-" + std::to_string(c->start + c->length);
    }
    return s;
}

std::string regionsText(const Arrangement& a, int track) {
    std::string s;
    for (const Region& r : a.tracks[size_t(track)]->regions) {
        if (!s.empty()) s += " ";
        s += std::to_string(r.id) + ":" + std::to_string(r.start) + "-" + std::to_string(r.start + r.length) + "@" +
             std::to_string(r.offset) + (r.reversed ? "r" : "");
    }
    return s;
}

// What a clip sounds, as "tapeTick:pitch:length" in order: a looping clip's notes once per
// pass, none of them past the clip's end. Written apart from the code under test.
std::vector<std::string> sounds(const Clip& c) {
    std::vector<std::string> out;
    const bool looping = c.loopLength > 0 && c.loopLength < c.length;
    const int64_t content = looping ? c.loopLength : c.length;
    for (int64_t base = 0; base < c.length; base += content) {
        const int64_t pass = std::min(content, c.length - base);
        for (const Note& n : c.notes) {
            if (n.start >= pass) continue;
            const int64_t at = base + n.start;
            const int64_t len = std::min<int64_t>(n.length, c.length - at);
            char buf[64];
            std::snprintf(buf, sizeof buf, "%09lld:%03d:%lld", (long long)(c.start + at), int(n.pitch), (long long)len);
            out.push_back(buf);
        }
    }
    std::sort(out.begin(), out.end());
    return out;
}

std::vector<std::string> sounds(const Arrangement& a, int track) {
    std::vector<std::string> out;
    for (const auto& c : a.tracks[size_t(track)]->clips) {
        const std::vector<std::string> more = sounds(*c);
        out.insert(out.end(), more.begin(), more.end());
    }
    std::sort(out.begin(), out.end());
    return out;
}

// A lane's value at a clip tick, as the renderer reads it: the tick inside the loop, straight
// lines between points, flat outside them, the later of two points on one tick.
float laneAt(const Clip& c, const AutoLane& lane, int64_t tick) {
    if (c.loopLength > 0 && c.loopLength < c.length) tick %= c.loopLength;
    const std::vector<AutoPoint>& p = lane.points;
    if (tick < p.front().tick) return p.front().value;
    if (tick >= p.back().tick) return p.back().value;
    size_t hi = 1;
    while (hi < p.size() && p[hi].tick <= tick) ++hi;
    if (p[hi].tick == p[hi - 1].tick) return p[hi - 1].value;
    const double f = double(tick - p[hi - 1].tick) / double(p[hi].tick - p[hi - 1].tick);
    return float(p[hi - 1].value + (p[hi].value - p[hi - 1].value) * f);
}

// One bar, four quarter notes climbing from C4, the last one ringing to the bar's end.
Clip barClip(uint32_t id, int64_t start, int base = 60) {
    Clip c = makeClip(id, start, kBar);
    for (int i = 0; i < 4; ++i) c.notes.push_back(makeNote(i * kPPQ, kPPQ - 60, base + i));
    return c;
}

// A four-bar clip looping its first bar: three notes, one of them ringing over the loop's seam.
Clip loopClip(uint32_t id, int64_t start) {
    Clip c = makeClip(id, start, 4 * kBar);
    c.loopLength = int32_t(kBar);
    c.notes.push_back(makeNote(0, 400, 60));
    c.notes.push_back(makeNote(1500, 700, 64));
    c.notes.push_back(makeNote(3600, 600, 67));   // 360 ticks past the loop's end
    return c;
}

Region take7(uint32_t id, int64_t start, int64_t length, int64_t offset, bool reversed = false) {
    Region r = makeRegion(id, 7, start, length, offset);
    r.reversed = reversed;
    return r;
}

}  // namespace

// ---- the piece under a point ----

TEST_CASE("tape craft: the piece under a point is the clip, or the region where there is no clip") {
    SeqIds ids;
    ArrangementPtr a = insertClip(*emptyArrangement(), 2, makeClip(1, kBar, 2 * kBar), ids);
    a = insertRegion(*a, 2, take7(5, 0, 4 * kBarFrames, 0), ids);
    NR_REQUIRE_VALID(a);

    // Under both: the clip.
    PieceHit hit = pieceAt(*a, 2, kBar + 10, (kBar + 10) * 25);
    CHECK(hit.kind == PieceKind::Clip);
    CHECK(hit.id == 1);
    CHECK(hit.track == 2);
    CHECK(hit.range.tickStart == kBar);
    CHECK(hit.range.tickEnd == 3 * kBar);
    CHECK(hit.range.frameStart == kBarFrames);

    // Before the clip: the region.
    hit = pieceAt(*a, 2, 10, 250);
    CHECK(hit.kind == PieceKind::Region);
    CHECK(hit.id == 5);
    CHECK(hit.range.frameStart == 0);
    CHECK(hit.range.frameEnd == 4 * kBarFrames);

    // A piece covers its start and not its end.
    CHECK(pieceAt(*a, 2, kBar, kBarFrames).kind == PieceKind::Clip);
    CHECK(pieceAt(*a, 2, 3 * kBar, 3 * kBarFrames).kind == PieceKind::Region);
    CHECK_FALSE(pieceAt(*a, 2, 4 * kBar, 4 * kBarFrames));
    CHECK_FALSE(pieceAt(*a, 3, kBar, kBarFrames));
    CHECK_FALSE(pieceAt(*a, -1, kBar, kBarFrames));
    CHECK_FALSE(pieceAt(*a, 99, kBar, kBarFrames));
}

TEST_CASE("tape craft: right at a cut, the piece after the cut is the one meant") {
    SeqIds ids;
    ArrangementPtr a = insertClip(*emptyArrangement(), 0, makeClip(1, 0, 4 * kBar), ids);
    a = insertRegion(*a, 1, take7(2, 0, 4 * kBarFrames, 0), ids);
    a = splitPiece(*a, pieceAt(*a, 0, kBar, kBarFrames), kBar, kBarFrames, ids);
    a = splitPiece(*a, pieceAt(*a, 1, kBar, kBarFrames), kBar, kBarFrames, ids);
    NR_REQUIRE_VALID(a);
    REQUIRE(clipsText(*a, 0) == "1:0-3840 1000:3840-15360");
    REQUIRE(regionsText(*a, 1) == "2:0-96000@0 1001:96000-384000@96000");
    CHECK(pieceAt(*a, 0, kBar, kBarFrames).id == 1000);
    CHECK(pieceAt(*a, 0, kBar - 1, kBarFrames - 1).id == 1);
    CHECK(pieceAt(*a, 1, kBar, kBarFrames).id == 1001);
    CHECK(pieceAt(*a, 1, kBar, kBarFrames - 1).id == 2);
}

TEST_CASE("tape craft: copying and removing one piece takes its own length and its own kind") {
    SeqIds ids;
    ArrangementPtr a = insertClip(*emptyArrangement(), 0, barClip(1, 2 * kBar), ids);
    a = insertRegion(*a, 0, take7(2, 0, 8 * kBarFrames, 100), ids);

    const PieceHit clip = pieceAt(*a, 0, 2 * kBar + 5, 0);
    Clipboard cb = copyPiece(*a, clip);
    CHECK(cb.kinds == unsigned(kRangeClips));
    CHECK(cb.ticks == kBar);
    REQUIRE(cb.clips.size() == 1);
    CHECK(cb.clips[0].start == 0);
    CHECK(cb.clips[0].notes.size() == 4);
    CHECK(cb.regions.empty());

    const PieceHit region = pieceAt(*a, 0, 0, 10);
    cb = copyPiece(*a, region);
    CHECK(cb.kinds == unsigned(kRangeRegions));
    CHECK(cb.frames == 8 * kBarFrames);
    REQUIRE(cb.regions.size() == 1);
    CHECK(cb.regions[0].offset == 100);
    CHECK(cb.clips.empty());

    ArrangementPtr b = removePiece(*a, clip);
    CHECK(b->tracks[0]->clips.empty());
    CHECK(b->tracks[0]->regions.size() == 1);
    b = removePiece(*b, region);
    CHECK(b->tracks[0]->regions.empty());
    CHECK(identical(*a, *removePiece(*a, PieceHit())));
    CHECK(copyPiece(*a, PieceHit()).empty());
}

// ---- cuts ----

TEST_CASE("tape craft: a note that sounds across a cut stays on the left and ends at the cut") {
    SeqIds ids;
    Clip c = makeClip(1, 0, 2 * kBar);
    c.notes.push_back(makeNote(0, 480, 60));        // wholly before the cut
    c.notes.push_back(makeNote(3000, 2000, 62));    // across it
    c.notes.push_back(makeNote(3840, 480, 64));     // starts on it
    c.notes.push_back(makeNote(5000, 480, 65));     // wholly after
    const ArrangementPtr a = insertClip(*emptyArrangement(), 0, c, ids);
    const ArrangementPtr b = splitPiece(*a, pieceAt(*a, 0, kBar, 0), kBar, 0, ids);
    NR_REQUIRE_VALID(b);
    REQUIRE(b->tracks[0]->clips.size() == 2);
    const Clip& left = *b->tracks[0]->clips[0];
    const Clip& right = *b->tracks[0]->clips[1];
    REQUIRE(left.notes.size() == 2);
    CHECK(left.notes[1].start == 3000);
    CHECK(left.notes[1].length == 840);             // cut to end with the piece
    REQUIRE(right.notes.size() == 2);               // the note across the cut does not start again
    CHECK(right.notes[0].start == 0);
    CHECK(right.notes[0].pitch == 64);
    CHECK(right.notes[1].start == 5000 - kBar);

    // Not strictly inside: nothing to cut.
    CHECK(identical(*a, *splitPiece(*a, pieceAt(*a, 0, 0, 0), 0, 0, ids)));
    CHECK(identical(*a, *splitPiece(*a, PieceHit(), kBar, 0, ids)));
}

TEST_CASE("tape craft: cutting at the edges of a range leaves whole pieces inside it") {
    SeqIds ids;
    ArrangementPtr a = insertClip(*emptyArrangement(), 0, makeClip(1, 0, 8 * kBar), ids);
    a = insertRegion(*a, 0, take7(2, 0, 8 * kBarFrames, 0), ids);
    a = insertRegion(*a, 1, take7(3, 2 * kBarFrames, kBarFrames, 0), ids);   // starts on an edge
    const TapeRange range = rangeFromTicks(*a, 2 * kBar, 4 * kBar);

    ArrangementPtr b = splitAtEdges(*a, 0, range, kRangeBoth, ids);
    NR_REQUIRE_VALID(b);
    CHECK(clipsText(*b, 0) == "1:0-7680 1000:7680-15360 1001:15360-30720");
    CHECK(regionsText(*b, 0) == "2:0-192000@0 1002:192000-384000@192000 1003:384000-768000@384000");
    // Again: the edges are seams now, and nothing more is cut.
    CHECK(identical(*b, *splitAtEdges(*b, 0, range, kRangeBoth, ids)));
    // An edge on a piece's own edge cuts nothing.
    CHECK(identical(*a, *splitAtEdges(*a, 1, range, kRangeBoth, ids)));
    // One kind only.
    b = splitAtEdges(*a, 0, range, kRangeClips, ids);
    CHECK(b->tracks[0]->clips.size() == 3);
    CHECK(b->tracks[0]->regions.size() == 1);
    CHECK(identical(*a, *splitAtEdges(*a, 9, range, kRangeBoth, ids)));
}

// ---- joins: clips ----

TEST_CASE("tape craft: two clips that touch join into one, with the left one's id") {
    SeqIds ids;
    ArrangementPtr a = insertClip(*emptyArrangement(), 0, barClip(1, 0, 60), ids);
    a = insertClip(*a, 0, barClip(2, kBar, 72), ids);
    a = insertClip(*a, 0, barClip(3, 3 * kBar, 48), ids);   // a bar's gap before this one
    const std::vector<std::string> before = sounds(*a, 0);

    const ArrangementPtr b = joinClips(*a, 1, 2);
    NR_REQUIRE_VALID(b);
    CHECK(clipsText(*b, 0) == "1:0-7680 3:11520-15360");
    CHECK(sounds(*b, 0) == before);
    CHECK(b->tracks[0]->clips[0]->notes.size() == 8);
    CHECK(b->tracks[0]->clips[0]->loopLength == 0);
    CHECK(b->tracks[1] == a->tracks[1]);   // the other tracks are shared, as with every edit

    // Not neighbours, not touching, the wrong way round, another track, no such clip.
    CHECK(identical(*a, *joinClips(*a, 1, 3)));
    CHECK(identical(*a, *joinClips(*a, 2, 3)));
    CHECK(identical(*a, *joinClips(*a, 2, 1)));
    CHECK(identical(*a, *joinClips(*a, 1, 99)));
    const ArrangementPtr other = insertClip(*a, 1, barClip(9, kBar), ids);
    CHECK(identical(*other, *joinClips(*other, 1, 9)));
}

TEST_CASE("tape craft: a cut and a join give the clip back, except for a note the cut shortened") {
    SeqIds ids;
    const Clip whole = barClip(1, 0);
    const ArrangementPtr a = insertClip(*emptyArrangement(), 0, whole, ids);

    // Cut between two notes: the join restores the clip exactly.
    ArrangementPtr cut = splitClip(*a, 1, 2 * kPPQ, ids);
    REQUIRE(cut->tracks[0]->clips.size() == 2);
    ArrangementPtr back = joinClips(*cut, 1, cut->tracks[0]->clips[1]->id);
    NR_REQUIRE_VALID(back);
    REQUIRE(back->tracks[0]->clips.size() == 1);
    CHECK(equal(*back->tracks[0]->clips[0], *a->tracks[0]->clips[0]));

    // Cut through the second note: it stays short after the join.
    cut = splitClip(*a, 1, kPPQ + 300, ids);
    back = joinClips(*cut, 1, cut->tracks[0]->clips[1]->id);
    REQUIRE(back->tracks[0]->clips.size() == 1);
    const Clip& joined = *back->tracks[0]->clips[0];
    REQUIRE(joined.notes.size() == 4);
    CHECK(joined.notes[1].start == kPPQ);
    CHECK(joined.notes[1].length == 300);
    CHECK(joined.notes[2].length == kPPQ - 60);
    CHECK(joined.length == kBar);
}

TEST_CASE("tape craft: the halves of a cut looping clip join into the looping clip again, wherever the cut fell") {
    const int64_t cuts[] = {600, 1500, 1800, 3600, kBar - 1, kBar, kBar + 1, kBar + 2000, 2 * kBar, 3 * kBar + 3700, 4 * kBar - 1};
    for (int64_t at : cuts) {
        CAPTURE(at);
        SeqIds ids;
        const ArrangementPtr a = insertClip(*emptyArrangement(), 0, loopClip(1, 2 * kBar), ids);
        const std::vector<std::string> before = sounds(*a, 0);
        const ArrangementPtr cut = splitClip(*a, 1, 2 * kBar + at, ids);
        NR_REQUIRE_VALID(cut);
        REQUIRE(cut->tracks[0]->clips.size() == 2);
        const ArrangementPtr back = joinClips(*cut, 1, cut->tracks[0]->clips[1]->id);
        NR_REQUIRE_VALID(back);
        REQUIRE(back->tracks[0]->clips.size() == 1);
        const Clip& joined = *back->tracks[0]->clips[0];
        CHECK(joined.id == 1);
        CHECK(joined.start == 2 * kBar);
        CHECK(joined.length == 4 * kBar);
        // It sounds what the two halves sounded. A note that rang across the cut was shortened
        // by it, so only cuts that fall between notes give back what was there before them.
        CHECK(sounds(*back, 0) == sounds(*cut, 0));
        const bool clean = sounds(*cut, 0) == before;
        if (clean) {
            CHECK(joined.loopLength == kBar);
            CHECK(joined.notes.size() == 3);
            CHECK(sounds(*back, 0) == before);
        }
    }
}

TEST_CASE("tape craft: a cut through a note of a loop leaves notes written out, and it still sounds the same") {
    SeqIds ids;
    const ArrangementPtr a = insertClip(*emptyArrangement(), 0, loopClip(1, 0), ids);
    // 1800 is inside the second note of the first pass.
    const ArrangementPtr cut = splitClip(*a, 1, 1800, ids);
    const ArrangementPtr back = joinClips(*cut, 1, cut->tracks[0]->clips[1]->id);
    NR_REQUIRE_VALID(back);
    const Clip& joined = *back->tracks[0]->clips[0];
    CHECK(joined.loopLength == 0);
    CHECK(joined.notes.size() == 12);   // four passes of three notes
    CHECK(sounds(*back, 0) == sounds(*cut, 0));
}

TEST_CASE("tape craft: two different loops join as written-out notes") {
    SeqIds ids;
    Clip one = loopClip(1, 0);
    one.length = 2 * kBar;
    Clip two = makeClip(2, 2 * kBar, 3 * kBar);
    two.loopLength = int32_t(kBar / 2);
    two.notes.push_back(makeNote(0, 200, 48));
    two.notes.push_back(makeNote(960, 200, 50));
    ArrangementPtr a = insertClip(*emptyArrangement(), 0, one, ids);
    a = insertClip(*a, 0, two, ids);
    const std::vector<std::string> before = sounds(*a, 0);
    const ArrangementPtr b = joinClips(*a, 1, 2);
    NR_REQUIRE_VALID(b);
    REQUIRE(b->tracks[0]->clips.size() == 1);
    const Clip& joined = *b->tracks[0]->clips[0];
    CHECK(joined.loopLength == 0);
    CHECK(joined.length == 5 * kBar);
    CHECK(joined.notes.size() == 2 * 3 + 6 * 2);
    CHECK(sounds(*b, 0) == before);

    // The same loop length but other notes is not the same loop either.
    Clip three = loopClip(3, 2 * kBar);
    three.notes[1].pitch = 65;
    ArrangementPtr c = insertClip(*emptyArrangement(), 0, one, ids);
    c = insertClip(*c, 0, three, ids);
    const std::vector<std::string> wanted = sounds(*c, 0);
    const ArrangementPtr d = joinClips(*c, 1, 3);
    CHECK(d->tracks[0]->clips[0]->loopLength == 0);
    CHECK(sounds(*d, 0) == wanted);
}

TEST_CASE("tape craft: automation is joined with its clips and keeps its shape") {
    SeqIds ids;
    Clip left = makeClip(1, 0, kBar);
    AutoLane l;
    l.slot = 0;
    l.param = 3;
    l.points = {{960, 0.2f}, {2880, 0.8f}};
    left.lanes.push_back(l);
    AutoLane onlyLeft;
    onlyLeft.slot = 1;
    onlyLeft.param = 5;
    onlyLeft.points = {{0, 0.1f}, {3840, 0.9f}};
    left.lanes.push_back(onlyLeft);

    Clip right = makeClip(2, kBar, 2 * kBar);
    right.loopLength = int32_t(kBar);   // the right clip loops: its lane is written once per pass
    AutoLane r;
    r.slot = 0;
    r.param = 3;
    r.points = {{0, 1.f}, {1920, 0.f}};
    right.lanes.push_back(r);
    AutoLane onlyRight;
    onlyRight.slot = 2;
    onlyRight.param = 7;
    onlyRight.points = {{480, 0.5f}};
    right.lanes.push_back(onlyRight);

    const Clip joined = joinedClip(left, right);
    CHECK(joined.length == 3 * kBar);
    CHECK(joined.loopLength == 0);
    REQUIRE(joined.lanes.size() == 3);
    ArrangementPtr a = insertClip(*emptyArrangement(), 0, joined, ids);
    NR_REQUIRE_VALID(a);   // points in order and inside the clip

    const AutoLane& both = joined.lanes[0];
    CHECK(both.param == 3);
    for (int64_t t = 0; t < 3 * kBar; t += 97) {
        CAPTURE(t);
        const float want = t < kBar ? laneAt(left, l, t) : laneAt(right, r, t - kBar);
        CHECK(laneAt(joined, both, t) == doctest::Approx(want).epsilon(0.0001));
    }
    // A lane only one clip had: its curve where that clip was, held at its edge value beyond.
    const AutoLane& a1 = joined.lanes[1];
    CHECK(a1.slot == 1);
    CHECK(laneAt(joined, a1, 1920) == doctest::Approx(0.5f));
    CHECK(laneAt(joined, a1, 2 * kBar) == doctest::Approx(0.9f));
    const AutoLane& a2 = joined.lanes[2];
    CHECK(a2.slot == 2);
    CHECK(laneAt(joined, a2, 100) == doctest::Approx(0.5f));
    CHECK(laneAt(joined, a2, 2 * kBar + 500) == doctest::Approx(0.5f));
}

TEST_CASE("tape craft: joinedClip leaves clips that do not touch alone") {
    const Clip a = barClip(1, 0), b = barClip(2, 2 * kBar);
    CHECK(equal(joinedClip(a, b), a));
    Clip empty = makeClip(3, kBar, 0);
    CHECK(equal(joinedClip(a, empty), a));
}

// ---- joins: regions ----

TEST_CASE("tape craft: a region cut in two joins again, forwards and reversed") {
    for (bool reversed : {false, true}) {
        CAPTURE(reversed);
        SeqIds ids;
        const Region whole = take7(1, 1000, 5000, 300, reversed);
        const ArrangementPtr a = insertRegion(*emptyArrangement(), 0, whole, ids);
        const ArrangementPtr cut = splitRegion(*a, 1, 2500, ids);
        REQUIRE(cut->tracks[0]->regions.size() == 2);
        const Region left = cut->tracks[0]->regions[0], right = cut->tracks[0]->regions[1];
        CHECK(regionsJoin(left, right));
        CHECK_FALSE(regionsJoin(right, left));

        const ArrangementPtr back = joinRegions(*cut, left.id, right.id);
        NR_REQUIRE_VALID(back);
        REQUIRE(back->tracks[0]->regions.size() == 1);
        CHECK(equal(back->tracks[0]->regions[0], whole));
        // Every tape frame plays the take frame it played before the cut.
        const Region& joined = back->tracks[0]->regions[0];
        for (int64_t f = 1000; f < 6000; f += 37) REQUIRE(takeFrameAt(joined, f) == takeFrameAt(whole, f));

        // Three pieces, joined from either end.
        ArrangementPtr three = splitRegion(*cut, right.id, 4000, ids);
        REQUIRE(three->tracks[0]->regions.size() == 3);
        const uint32_t midId = three->tracks[0]->regions[1].id, lastId = three->tracks[0]->regions[2].id;
        ArrangementPtr b = joinRegions(*three, midId, lastId);
        b = joinRegions(*b, 1, midId);
        REQUIRE(b->tracks[0]->regions.size() == 1);
        CHECK(equal(b->tracks[0]->regions[0], whole));
    }
}

TEST_CASE("tape craft: regions with different audio do not join") {
    SeqIds ids;
    const Region left = take7(1, 0, 1000, 0);
    Region right = take7(2, 1000, 1000, 1000);
    CHECK(regionsJoin(left, right));

    Region other = right;
    other.take = 8;
    CHECK_FALSE(regionsJoin(left, other));          // another take
    other = right;
    other.offset = 1200;
    CHECK_FALSE(regionsJoin(left, other));          // a gap in the take
    other = right;
    other.gain = 0.5f;
    CHECK_FALSE(regionsJoin(left, other));
    other = right;
    other.reversed = true;
    CHECK_FALSE(regionsJoin(left, other));
    other = right;
    other.start = 1001;
    CHECK_FALSE(regionsJoin(left, other));          // a gap on the tape
    Region none = left;
    none.take = 0;
    CHECK_FALSE(regionsJoin(none, none));

    ArrangementPtr a = insertRegion(*emptyArrangement(), 0, left, ids);
    other = right;
    other.take = 8;
    a = insertRegion(*a, 0, other, ids);
    CHECK(identical(*a, *joinRegions(*a, 1, 2)));
    CHECK(identical(*a, *joinRegions(*a, 1, 77)));
}

TEST_CASE("tape craft: joinAt closes the seam the point is on, else the one ahead, else the one behind") {
    SeqIds ids;
    ArrangementPtr a = emptyArrangement();
    for (int i = 0; i < 3; ++i) a = insertClip(*a, 0, barClip(uint32_t(i + 1), i * kBar, 60 + i), ids);
    a = insertClip(*a, 0, barClip(9, 5 * kBar), ids);   // apart from the rest
    JoinCount n;

    // On the seam between 1 and 2 (the start of 2): that seam, not the one ahead.
    ArrangementPtr b = joinAt(*a, 0, kBar, 0, &n);
    CHECK(n.joined == 1);
    CHECK(clipsText(*b, 0) == "1:0-7680 3:7680-11520 9:19200-23040");
    // Inside 2: the seam ahead of it.
    b = joinAt(*a, 0, kBar + 100, 0, &n);
    CHECK(n.joined == 1);
    CHECK(clipsText(*b, 0) == "1:0-3840 2:3840-11520 9:19200-23040");
    // Inside 3, with nothing touching ahead: the seam behind it.
    b = joinAt(*a, 0, 2 * kBar + 100, 0, &n);
    CHECK(n.joined == 1);
    CHECK(clipsText(*b, 0) == "1:0-3840 2:3840-11520 9:19200-23040");
    // A clip that touches nothing, and empty tape.
    b = joinAt(*a, 0, 5 * kBar + 100, 0, &n);
    CHECK(n.joined == 0);
    CHECK(identical(*a, *b));
    CHECK(identical(*a, *joinAt(*a, 0, 4 * kBar, 0, &n)));
    CHECK(identical(*a, *joinAt(*a, 77, 0, 0, &n)));

    // Regions the same way, and a seam between different recordings is refused.
    ArrangementPtr r = insertRegion(*emptyArrangement(), 1, take7(1, 0, 3000, 0), ids);
    r = splitRegion(*r, 1, 1000, ids);
    r = splitRegion(*r, r->tracks[1]->regions[1].id, 2000, ids);
    Region other = makeRegion(50, 8, 3000, 500);
    r = insertRegion(*r, 1, other, ids);
    REQUIRE(r->tracks[1]->regions.size() == 4);
    b = joinAt(*r, 1, 0, 1000, &n);
    CHECK(n.joined == 1);
    CHECK(b->tracks[1]->regions.size() == 3);
    CHECK(b->tracks[1]->regions[0].length == 2000);
    b = joinAt(*r, 1, 0, 1500, &n);
    CHECK(n.joined == 1);
    CHECK(b->tracks[1]->regions[1].length == 2000);
    b = joinAt(*r, 1, 0, 3000, &n);   // on the seam with the other take
    CHECK(n.joined == 0);
    CHECK(n.refused == 1);
    CHECK(identical(*r, *b));
}

TEST_CASE("tape craft: joinInRange closes the seams strictly inside a range") {
    SeqIds ids;
    ArrangementPtr a = emptyArrangement();
    for (int i = 0; i < 6; ++i) a = insertClip(*a, 0, barClip(uint32_t(i + 1), i * kBar, 60 + i), ids);
    a = insertRegion(*a, 0, take7(20, 0, 6 * kBarFrames, 0), ids);
    for (int i = 1; i < 6; ++i) a = splitRegion(*a, regionAt(*a, 0, i * kBarFrames).region->id, i * kBarFrames, ids);
    REQUIRE(a->tracks[0]->regions.size() == 6);
    const std::vector<std::string> before = sounds(*a, 0);

    // Bars 2 to 5 (ticks 3840 to 19200): the seams at bars 3, 4, and 5 close; the edges stay.
    JoinCount n;
    const TapeRange range = rangeFromTicks(*a, kBar, 5 * kBar);
    ArrangementPtr b = joinInRange(*a, 0, range, kRangeBoth, &n);
    NR_REQUIRE_VALID(b);
    CHECK(n.joined == 6);
    CHECK(n.refused == 0);
    CHECK(clipsText(*b, 0) == "1:0-3840 2:3840-19200 6:19200-23040");
    REQUIRE(b->tracks[0]->regions.size() == 3);
    CHECK(b->tracks[0]->regions[1].start == kBarFrames);
    CHECK(b->tracks[0]->regions[1].length == 4 * kBarFrames);
    CHECK(sounds(*b, 0) == before);

    // One kind at a time; a range with no seam inside; a bad track.
    b = joinInRange(*a, 0, range, kRangeClips, &n);
    CHECK(n.joined == 3);
    CHECK(b->tracks[0]->regions.size() == 6);
    b = joinInRange(*a, 0, rangeFromTicks(*a, kBar, 2 * kBar), kRangeBoth, &n);
    CHECK(n.joined == 0);
    CHECK(identical(*a, *b));
    CHECK(identical(*a, *joinInRange(*a, 8, range, kRangeBoth, &n)));

    // Regions of different recordings inside the range are counted, not joined.
    ArrangementPtr c = insertRegion(*emptyArrangement(), 2, take7(1, 0, 1000, 0), ids);
    c = insertRegion(*c, 2, makeRegion(2, 9, 1000, 1000), ids);
    b = joinInRange(*c, 2, rangeFromFrames(*c, 0, 2000), kRangeBoth, &n);
    CHECK(n.joined == 0);
    CHECK(n.refused == 1);
    CHECK(identical(*c, *b));
}

// ---- several tracks ----

TEST_CASE("tape craft: a copy of several tracks carries only the kinds each track had") {
    SeqIds ids;
    ArrangementPtr a = insertClip(*emptyArrangement(), 1, barClip(1, 0), ids);
    a = insertRegion(*a, 2, take7(2, 0, 2 * kBarFrames, 0), ids);
    a = insertClip(*a, 3, barClip(3, kBar), ids);
    a = insertRegion(*a, 3, take7(4, 0, kBarFrames, 0), ids);
    const TapeRange range = rangeFromTicks(*a, 0, 2 * kBar);

    const TapeClipboard cb = copyTracks(*a, 4, 0, range);   // either order
    REQUIRE(cb.lanes.size() == 5);
    CHECK(cb.lanes[0].kinds == 0u);                          // track 1: nothing
    CHECK(cb.lanes[0].empty());
    CHECK(cb.lanes[1].kinds == unsigned(kRangeClips));
    CHECK(cb.lanes[2].kinds == unsigned(kRangeRegions));
    CHECK(cb.lanes[3].kinds == unsigned(kRangeBoth));
    CHECK(cb.lanes[4].kinds == 0u);
    CHECK_FALSE(cb.empty());
    CHECK(cb.pieces() == 4);
    CHECK(cb.ticks() == 2 * kBar);
    CHECK(cb.frames() == 2 * kBarFrames);
    CHECK(TapeClipboard().empty());
    CHECK(copyTracks(*a, 5, 7, range).empty());

    // Lifted: the range is clear on every track, and nothing outside it moved.
    const ArrangementPtr lifted = eraseTracks(*a, 0, 4, range, ids);
    NR_REQUIRE_VALID(lifted);
    for (int t = 0; t < 5; ++t) {
        CHECK(lifted->tracks[size_t(t)]->clips.empty());
        CHECK(lifted->tracks[size_t(t)]->regions.empty());
    }
    CHECK(lifted->tracks[5] == a->tracks[5]);
}

TEST_CASE("tape craft: a drop lays each lane on its track and replaces only the kinds it carries") {
    SeqIds ids;
    ArrangementPtr src = insertClip(*emptyArrangement(), 0, barClip(1, 0), ids);
    src = insertRegion(*src, 1, take7(2, 0, kBarFrames, 500), ids);
    const TapeClipboard cb = copyTracks(*src, 0, 1, rangeFromTicks(*src, 0, kBar));

    // The target: audio under where the notes will land, notes under where the audio will.
    ArrangementPtr dst = insertRegion(*emptyArrangement(), 4, take7(10, 0, 8 * kBarFrames, 0), ids);
    dst = insertClip(*dst, 5, makeClip(11, 0, 8 * kBar), ids);
    const TapeRange at = rangeFromTicks(*dst, 2 * kBar, 2 * kBar);
    CHECK(dropLandsFree(*dst, 4, at, cb));   // nothing of the same kind is in the way

    const ArrangementPtr dropped = dropTracks(*dst, 4, at, cb, ids);
    NR_REQUIRE_VALID(dropped);
    REQUIRE(dropped->tracks[4]->clips.size() == 1);
    CHECK(dropped->tracks[4]->clips[0]->start == 2 * kBar);
    CHECK(dropped->tracks[4]->clips[0]->notes.size() == 4);
    CHECK(dropped->tracks[4]->regions.size() == 1);          // the audio under the notes is whole
    CHECK(dropped->tracks[4]->regions[0].length == 8 * kBarFrames);
    REQUIRE(dropped->tracks[5]->regions.size() == 1);
    CHECK(dropped->tracks[5]->regions[0].start == 2 * kBarFrames);
    CHECK(dropped->tracks[5]->regions[0].offset == 500);
    CHECK(dropped->tracks[5]->clips.size() == 1);            // the notes under the audio are whole

    // The same drop where the same kinds lie: not free, and what was there is cut away over
    // the dropped length.
    CHECK_FALSE(dropLandsFree(*dst, 5, at, cb));   // lane 1 (notes) lands on the long clip of track 6
    const ArrangementPtr over = dropTracks(*dst, 5, at, cb, ids);
    NR_REQUIRE_VALID(over);
    REQUIRE(over->tracks[5]->clips.size() == 3);
    CHECK(over->tracks[5]->clips[1]->start == 2 * kBar);
    CHECK(over->tracks[5]->clips[1]->length == kBar);
    CHECK(over->tracks[5]->clips[1]->notes.size() == 4);
    CHECK(over->tracks[5]->clips[2]->start == 3 * kBar);
    // Just before and just after the same-kind piece is free ground.
    ArrangementPtr tight = insertClip(*emptyArrangement(), 0, makeClip(1, kBar, kBar), ids);
    CHECK(dropLandsFree(*tight, 0, rangeFromTicks(*tight, 0, 0), cb));
    CHECK(dropLandsFree(*tight, 0, rangeFromTicks(*tight, 2 * kBar, 2 * kBar), cb));
    CHECK_FALSE(dropLandsFree(*tight, 0, rangeFromTicks(*tight, kBar - 1, kBar - 1), cb));

    // Lanes that would fall below track 8 are left out.
    const ArrangementPtr low = dropTracks(*emptyArrangement(), 7, at, cb, ids);
    NR_REQUIRE_VALID(low);
    CHECK(low->tracks[7]->clips.size() == 1);
    CHECK(dropLandsFree(*low, 7, rangeFromTicks(*low, 4 * kBar, 4 * kBar), cb));
    CHECK(identical(*dst, *dropTracks(*dst, 4, at, TapeClipboard(), ids)));
}

TEST_CASE("tape craft: lift and drop of a looping clip and a reversed region keep what they played") {
    SeqIds ids;
    ArrangementPtr a = insertClip(*emptyArrangement(), 0, loopClip(1, 0), ids);
    const Region whole = take7(2, 0, 4 * kBarFrames, 1000, true);
    a = insertRegion(*a, 0, whole, ids);
    // Lift the middle two bars, one and a half bars into the loop.
    const TapeRange range = rangeFromTicks(*a, kBar + kBar / 2, 3 * kBar + kBar / 2);
    const TapeClipboard cb = copyTracks(*a, 0, 0, range);
    REQUIRE(cb.lanes.size() == 1);
    REQUIRE(cb.lanes[0].clips.size() == 1);
    REQUIRE(cb.lanes[0].regions.size() == 1);

    // Dropped on another track at the same place, the piece sounds what it sounded there.
    const ArrangementPtr b = dropTracks(*a, 3, range, cb, ids);
    NR_REQUIRE_VALID(b);
    const std::vector<std::string> all = sounds(*a, 0), got = sounds(*b, 3);
    std::vector<std::string> want;
    for (const std::string& s : all) {
        // "tick:pitch:len": keep the notes that start inside the range.
        const int64_t tick = std::stoll(s.substr(0, 9));
        if (tick >= range.tickStart && tick < range.tickEnd) want.push_back(s);
    }
    REQUIRE(got.size() == want.size());
    for (size_t i = 0; i < got.size(); ++i) {
        // Same start and pitch; a note may have been cut by the range's end.
        CHECK(got[i].substr(0, 13) == want[i].substr(0, 13));
    }
    REQUIRE(b->tracks[3]->regions.size() == 1);
    const Region& piece = b->tracks[3]->regions[0];
    CHECK(piece.reversed);
    for (int64_t f = range.frameStart; f < range.frameEnd; f += 501) REQUIRE(takeFrameAt(piece, f) == takeFrameAt(whole, f));
}

// ---- markers ----

TEST_CASE("markers: kept in order, one to a tick, on the tape") {
    ArrangementPtr a = emptyArrangement();
    a = addMarker(*a, 2 * kBar);
    a = addMarker(*a, 0);
    a = addMarker(*a, 5 * kBar);
    a = addMarker(*a, kBar);
    NR_REQUIRE_VALID(a);
    CHECK(a->markers == std::vector<int64_t>{0, kBar, 2 * kBar, 5 * kBar});
    CHECK(identical(*a, *addMarker(*a, kBar)));              // already there
    CHECK(identical(*a, *addMarker(*a, -1)));
    CHECK(identical(*a, *addMarker(*a, tapeLengthTicks(*a) + 1)));
    CHECK_FALSE(identical(*a, *addMarker(*a, kBar + 1)));    // a step that Document::commit keeps

    CHECK(markerNear(*a, kBar) == 1);
    CHECK(markerNear(*a, kBar + 10) == -1);
    CHECK(markerNear(*a, kBar + 10, 10) == 1);
    CHECK(markerNear(*a, 2 * kBar - 100, 4000) == 2);        // the nearest of several
    CHECK(markerBefore(*a, kBar) == 0);
    CHECK(markerBefore(*a, kBar + 1) == kBar);
    CHECK(markerBefore(*a, 0) == -1);
    CHECK(markerAfter(*a, kBar) == 2 * kBar);
    CHECK(markerAfter(*a, 5 * kBar) == -1);
    CHECK(markerAfter(*a, -5) == 0);

    ArrangementPtr b = removeMarker(*a, 2 * kBar);
    CHECK(b->markers == std::vector<int64_t>{0, kBar, 5 * kBar});
    CHECK(identical(*a, *removeMarker(*a, 7)));
    // Markers are part of what an arrangement is.
    CHECK_FALSE(equal(*a, *b));
    CHECK(equal(*a, *addMarker(*b, 2 * kBar)));
    // Other edits carry them along.
    SeqIds ids;
    CHECK(insertClip(*a, 0, makeClip(1, 0, kBar), ids)->markers == a->markers);
}

TEST_CASE("markers: a slower tempo keeps them on their bars and drops the ones off the shorter tape") {
    ArrangementPtr a = setTempo(*emptyArrangement(), 240.0);
    const int64_t tape = tapeLengthTicks(*a);
    a = addMarker(*a, kBar);
    a = addMarker(*a, tape / 2);
    a = addMarker(*a, tape);
    REQUIRE(a->markers.size() == 3);
    const ArrangementPtr slow = setTempo(*a, 60.0);   // a quarter of the ticks
    NR_REQUIRE_VALID(slow);
    CHECK(slow->markers == std::vector<int64_t>{kBar});
}

TEST_CASE("markers: validate() says what is wrong with them") {
    Arrangement bad = *emptyArrangement();
    std::string why;
    bad.markers = {kBar, kBar};
    CHECK_FALSE(validate(bad, &why));
    CHECK(why.find("marker") != std::string::npos);
    bad.markers = {2 * kBar, kBar};
    CHECK_FALSE(validate(bad));
    bad.markers = {-1};
    CHECK_FALSE(validate(bad));
    bad.markers = {tapeLengthTicks(bad) + 1};
    CHECK_FALSE(validate(bad));
    bad.markers = {0, tapeLengthTicks(bad)};
    CHECK(validate(bad));
}

TEST_CASE("markers: saved with the tape, and a tape from before markers still loads") {
    Project p;
    ArrangementPtr a = setTempo(*emptyArrangement(), 100.0);
    a = addMarker(*a, 3 * kBar);
    a = addMarker(*a, kBar);
    p.arrangement = a;
    const std::string text = projectToJson(p);
    CHECK(text.find("\"markers\"") != std::string::npos);
    Project back;
    std::string error;
    REQUIRE_MESSAGE(projectFromJson(text, &back, &error), error);
    CHECK(back.arrangement->markers == std::vector<int64_t>{kBar, 3 * kBar});
    CHECK(equal(*back.arrangement, *a));

    // No markers: the key is left out, so the file is what earlier versions wrote.
    Project plain;
    plain.arrangement = setTempo(*emptyArrangement(), 100.0);
    const std::string old = projectToJson(plain);
    CHECK(old.find("markers") == std::string::npos);
    REQUIRE(projectFromJson(old, &back, &error));
    CHECK(back.arrangement->markers.empty());

    // Whatever a file says, the markers that load are in order, single, and on the tape.
    std::string odd = text;
    const size_t at = odd.find("\"markers\"");
    REQUIRE(at != std::string::npos);
    const size_t open = odd.find('[', at), close = odd.find(']', at);
    odd.replace(open, close - open + 1, "[7680, \"x\", 3840, 3840, -5, 1e15, 960.4]");
    REQUIRE_MESSAGE(projectFromJson(odd, &back, &error), error);
    CHECK(back.arrangement->markers == std::vector<int64_t>{960, 3840, 7680});
    std::string why;
    CHECK_MESSAGE(validate(*back.arrangement, &why), why);
}

// ---- the document: a step that mutes ----

TEST_CASE("document: an arrangement step can carry mutes, and undo and redo take them along") {
    Document doc;
    Strip loud = doc.project().strips[2];
    loud.level = 0.3f;
    doc.setStrip(2, loud);
    Strip muted = doc.project().strips[5];
    muted.mute = true;
    doc.setStrip(5, muted);
    const uint64_t rev = doc.soundRevision();

    // Tracks 1, 3, and 6 are named; 1 and 3 get muted, 6 (already muted) stays so.
    const uint32_t tracks = (1u << 0) | (1u << 2) | (1u << 5);
    REQUIRE(doc.commitWithMutes("bounce", insertClip(doc.arrangement(), 7, makeClip(0, 0, kBar), doc), tracks, tracks));
    CHECK(doc.project().strips[0].mute);
    CHECK(doc.project().strips[2].mute);
    CHECK(doc.project().strips[5].mute);
    CHECK_FALSE(doc.project().strips[1].mute);
    CHECK(doc.project().strips[2].level == 0.3f);
    CHECK(doc.soundRevision() != rev);   // the engine hears about it
    CHECK(std::string(doc.undoLabel()) == "bounce");
    CHECK(doc.undoDepth() == 1);

    // A level turned after the bounce is not undone with it.
    loud = doc.project().strips[2];
    loud.level = 0.9f;
    doc.setStrip(2, loud);

    REQUIRE(doc.undo());
    CHECK(doc.arrangement().tracks[7]->clips.empty());
    CHECK_FALSE(doc.project().strips[0].mute);
    CHECK_FALSE(doc.project().strips[2].mute);
    CHECK(doc.project().strips[5].mute);          // as it was before the step
    CHECK(doc.project().strips[2].level == 0.9f);

    REQUIRE(doc.redo());
    CHECK(doc.arrangement().tracks[7]->clips.size() == 1);
    CHECK(doc.project().strips[0].mute);
    CHECK(doc.project().strips[2].mute);
    CHECK(doc.project().strips[5].mute);

    // No change to the arrangement: no step, and no mutes either.
    REQUIRE(doc.undo());
    CHECK_FALSE(doc.commitWithMutes("nothing", doc.project().arrangement, 0xFFu, 0xFFu));
    CHECK_FALSE(doc.project().strips[0].mute);
    // An ordinary step is untouched by all this.
    REQUIRE(doc.commit("clip", insertClip(doc.arrangement(), 6, makeClip(0, 0, kBar), doc)));
    Strip s = doc.project().strips[1];
    s.mute = true;
    doc.setStrip(1, s);
    REQUIRE(doc.undo());
    CHECK(doc.project().strips[1].mute);
}

// ---- names ----

TEST_CASE("names: two seaside words, the same for the same shelf, and tidy folder names") {
    CHECK(twoWordName(0) == "salt wave");
    CHECK(twoWordName(7) == "reef wave");
    CHECK(twoWordName(16 + 7) == "reef shell");
    CHECK(twoWordName(255) == "pebble shoal");
    CHECK(twoWordName(256) == "salt wave");

    const std::vector<std::string> none, one = {"reef wave"}, two = {"reef wave", "salt net"};
    CHECK(nameSeed(none) == nameSeed(none));
    CHECK(nameSeed(one) != nameSeed(none));
    CHECK(nameSeed(two) != nameSeed(one));
    CHECK(nameSeed({"ab", "c"}) != nameSeed({"a", "bc"}));
    // Shelves that grow one tape at a time do not walk through the names in step.
    std::vector<std::string> shelf;
    std::vector<std::string> seen;
    for (int i = 0; i < 12; ++i) {
        const std::string name = twoWordName(nameSeed(shelf));
        seen.push_back(name);
        shelf.push_back(name);
    }
    std::sort(seen.begin(), seen.end());
    CHECK(std::unique(seen.begin(), seen.end()) - seen.begin() >= 10);

    CHECK(tidyName("Reef  Wave") == "reef wave");
    CHECK(tidyName("  my song-2  ") == "my song-2");
    CHECK(tidyName("a/b\\c:d*e") == "a b c d e");
    CHECK(tidyName("...") == "");
    CHECK(tidyName("") == "");
    CHECK(tidyName("abcdefghij klmnopqrst uvwxyz", 12) == "abcdefghij k");
    CHECK(tidyName("abcdefghijk lmnop", 12) == "abcdefghijk");   // no space left at the end
    CHECK(tidyName("tape-001") == "tape-001");
}

// ---- files ----

TEST_CASE("fs: rename a folder, copy a file, and read when a file was written") {
    TempDir dir("tapecraft");
    const std::string from = dir.file("old name"), to = dir.file("new name");
    REQUIRE(fs::makeDirs(fs::join(from, "takes")));
    REQUIRE(fs::writeFile(fs::join(from, "project.json"), "{}"));
    REQUIRE(fs::writeFile(fs::join(from, "takes/000001.wav"), std::string(100000, 'x')));

    CHECK(fs::modifiedTime(fs::join(from, "project.json")) > 1600000000);
    CHECK(fs::modifiedTime(dir.file("nothing")) == 0);

    REQUIRE(fs::renameDir(from, to));
    CHECK_FALSE(fs::exists(from));
    CHECK(fs::isFile(fs::join(to, "project.json")));
    CHECK(fs::isFile(fs::join(to, "takes/000001.wav")));
    // Never onto something that is there, and never from nothing.
    REQUIRE(fs::makeDirs(from));
    CHECK_FALSE(fs::renameDir(from, to));
    CHECK_FALSE(fs::renameDir(dir.file("nothing"), dir.file("x")));
    CHECK_FALSE(fs::renameDir(fs::join(to, "project.json"), dir.file("y")));   // a file is not a folder

    const std::string copy = dir.file("copy.wav");
    REQUIRE(fs::copyFile(fs::join(to, "takes/000001.wav"), copy));
    std::string a, b;
    REQUIRE(fs::readFile(fs::join(to, "takes/000001.wav"), &a));
    REQUIRE(fs::readFile(copy, &b));
    CHECK(a == b);
    CHECK_FALSE(fs::exists(copy + ".tmp"));
    REQUIRE(fs::writeFile(copy, "short"));
    REQUIRE(fs::copyFile(fs::join(to, "project.json"), copy));   // replaces
    REQUIRE(fs::readFile(copy, &b));
    CHECK(b == "{}");
    CHECK_FALSE(fs::copyFile(dir.file("nothing"), dir.file("z")));
    CHECK_FALSE(fs::exists(dir.file("z")));
}

TEST_CASE("takes: a renamed project folder is not written all over again") {
    TempDir dir("tapecraft");
    const std::string from = dir.file("one"), to = dir.file("two");
    TakeStore store;
    const TakeId id = store.add(std::vector<int16_t>(2000, 123));
    REQUIRE(store.save(from));
    const std::string file = "takes/000001.wav";
    REQUIRE(fs::isFile(fs::join(from, file)));
    REQUIRE(fs::renameDir(from, to));
    store.folderMoved(from, to);

    // The store believes the file is there: a save does not write it again. A marker in its
    // place shows whether it did.
    REQUIRE(fs::writeFile(fs::join(to, file), "marker"));
    std::vector<TakeId> keep = {id};
    REQUIRE(store.save(to, &keep));
    std::string text;
    REQUIRE(fs::readFile(fs::join(to, file), &text));
    CHECK(text == "marker");
    // A folder it was never told about is written in full.
    REQUIRE(store.save(dir.file("three"), &keep));
    CHECK(fs::isFile(fs::join(dir.file("three"), file)));
}

TEST_CASE("wav: a file written a piece at a time has the right header and samples") {
    TempDir dir("tapecraft");
    const std::string path = dir.file("song.wav");
    {
        WavWriter w;
        REQUIRE(w.open(path));
        CHECK(w.isOpen());
        CHECK_FALSE(fs::exists(path));   // not until it is whole
        std::vector<int16_t> a(2000), b(600);
        for (size_t i = 0; i < a.size(); ++i) a[i] = int16_t(i);
        for (size_t i = 0; i < b.size(); ++i) b[i] = int16_t(-int(i));
        REQUIRE(w.write(a.data(), 1000));
        REQUIRE(w.write(b.data(), 300));
        REQUIRE(w.write(b.data(), 0));
        CHECK(w.frames() == 1300);
        REQUIRE(w.finish());
        CHECK_FALSE(w.isOpen());
    }
    std::string bytes;
    REQUIRE(fs::readFile(path, &bytes));
    REQUIRE(bytes.size() == 44 + 1300 * 4);
    CHECK(bytes.substr(0, 4) == "RIFF");
    CHECK(bytes.substr(8, 8) == "WAVEfmt ");
    CHECK(bytes.substr(36, 4) == "data");
    auto u32 = [&bytes](size_t at) {
        return uint32_t((unsigned char)bytes[at]) | uint32_t((unsigned char)bytes[at + 1]) << 8 |
               uint32_t((unsigned char)bytes[at + 2]) << 16 | uint32_t((unsigned char)bytes[at + 3]) << 24;
    };
    CHECK(u32(4) == bytes.size() - 8);
    CHECK(u32(24) == uint32_t(kSampleRate));
    CHECK(u32(40) == 1300u * 4u);
    CHECK((unsigned char)bytes[22] == 2);    // channels
    CHECK((unsigned char)bytes[34] == 16);   // bits
    CHECK((unsigned char)bytes[44 + 2 * 5] == 5);            // sample 5 of the first piece
    CHECK((unsigned char)bytes[44 + 2 * 2000 + 2] == 0xFF);  // sample 1 of the second: -1
    CHECK_FALSE(fs::exists(path + ".tmp"));

    // A writer that is dropped leaves nothing behind.
    const std::string gone = dir.file("gone.wav");
    {
        WavWriter w;
        REQUIRE(w.open(gone));
        std::vector<int16_t> a(200, 1);
        REQUIRE(w.write(a.data(), 100));
    }
    CHECK_FALSE(fs::exists(gone));
    CHECK_FALSE(fs::exists(gone + ".tmp"));
    WavWriter none;
    CHECK_FALSE(none.open(fs::join(dir.file("no such folder"), "x.wav")));
    CHECK_FALSE(none.finish());
}
