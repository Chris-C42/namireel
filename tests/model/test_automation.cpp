// SPDX-License-Identifier: GPL-3.0-or-later
// Moves (model/automation.h): reading a curve, laying a recorded stretch and a drawn one, thinning,
// what the edits of clips and patterns do with them, and the file, in both directions.
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include "helpers.h"
#include "core/slots.h"
#include "model/automation.h"
#include "model/compare.h"
#include "model/pattern.h"
#include "model/project_io.h"
#include "model/tape_edit.h"

using namespace nr;
using namespace nrtest;

namespace {

const int64_t kBar = 4 * kPPQ;
const int32_t kStep = kPatternStepTicks;

AutoLane ramp(int32_t length, float from = 0.f, float to = 1.f, int slot = 0, int param = 3) {
    AutoLane l = newCurve(slot, param, false, "nami.tide");
    l.points = {{0, from}, {length, to}};
    return l;
}

ArrangementPtr with(int64_t start, int64_t length, const std::vector<AutoLane>& lanes, SeqIds& ids, int32_t loop = 0, int steps = 0) {
    Clip c;
    c.start = start;
    c.length = length;
    c.loopLength = loop;
    c.steps = uint8_t(steps);
    c.lanes = lanes;
    ArrangementPtr a = insertClip(*emptyArrangement(), 0, c, ids);
    NR_REQUIRE_VALID(a);
    return a;
}

const Clip& clipOf(const ArrangementPtr& a, size_t i = 0) {
    REQUIRE(a->tracks[0]->clips.size() > i);
    return *a->tracks[0]->clips[i];
}

// What a parameter plays at a tape tick: its lock, its move, or kNoLock for the sound's own value.
float playedAt(const Arrangement& a, int64_t tick, int slot = 0, int param = 3) {
    const ClipHit hit = clipAt(a, 0, tick);
    if (!hit) return kNoLock;
    const Clip& c = *hit.clip;
    const int64_t local = clipLocal(c, tick);
    const float lock = isPattern(c) ? lockAt(c, stepAt(c, local), slot, param) : kNoLock;
    if (lock >= 0.f) return lock;
    const AutoLane* l = findCurve(c, slot, param, "nami.tide");
    return l ? laneValueAt(*l, local) : kNoLock;
}

// The two play the same everywhere, looked at every 13 ticks.
bool plays(const Arrangement& a, const Arrangement& b, int64_t from, int64_t to, float within = 0.003f) {
    for (int64_t t = from; t < to; t += 13) {
        const float x = playedAt(a, t), y = playedAt(b, t);
        if ((x < 0.f) != (y < 0.f) || std::fabs(x - y) > within) {
            MESSAGE("at " << t << ": " << x << " and " << y);
            return false;
        }
    }
    return true;
}

RecordedMove moved(int64_t from, int64_t to, std::vector<AutoPoint> points, int slot = 0, int param = 3) {
    RecordedMove m;
    m.slot = uint8_t(slot);
    m.param = uint8_t(param);
    m.module = "nami.tide";
    m.from = from;
    m.to = to;
    m.points = std::move(points);
    return m;
}

}  // namespace

TEST_CASE("automation: a curve is linear between points, a selector's stays until the next, and a jump jumps") {
    AutoLane l;
    l.points = {{100, 0.2f}, {200, 0.6f}, {200, 1.f}, {300, 0.f}};
    CHECK(laneValueAt(l, 0) == 0.2f);
    CHECK(laneValueAt(l, 150) == doctest::Approx(0.4f));
    CHECK(laneValueAt(l, 200) == 1.f);
    CHECK(laneValueBefore(l, 200) == 0.6f);
    CHECK(laneValueAtTime(l, 250.0) == doctest::Approx(0.5f));
    CHECK(laneValueAt(l, 9999) == 0.f);
    l.hold = true;
    CHECK(laneValueAt(l, 150) == 0.2f);
    CHECK(laneValueAtTime(l, 299.9) == 1.f);
    CHECK(laneValueBefore(l, 300) == 1.f);
    CHECK(laneValueAt(AutoLane(), 5) == kNoLock);
    // Nothing lies between a value and none.
    AutoLane gap;
    gap.points = {{0, 0.5f}, {100, kNoLock}, {200, 0.7f}};
    CHECK(laneValueAt(gap, 50) == 0.5f);
    CHECK(laneValueAt(gap, 150) == kNoLock);
}

TEST_CASE("automation: a recorded stretch leaves what is outside it as it sounded") {
    const AutoLane old = ramp(1000);
    const AutoLane l = laySpan(old, 400, 600, {{450, 0.9f}, {550, 0.8f}}, 1000);
    CHECK(laneValueAt(l, 200) == doctest::Approx(0.2f));
    CHECK(laneValueBefore(l, 400) == doctest::Approx(0.4f));
    CHECK(laneValueAt(l, 400) == 0.9f);   // the hand's first value from the edge on
    CHECK(laneValueAt(l, 500) == doctest::Approx(0.85f));
    CHECK(laneValueBefore(l, 600) == 0.8f);
    CHECK(laneValueAt(l, 600) == doctest::Approx(0.6f));
    CHECK(laneValueAt(l, 800) == doctest::Approx(0.8f));
    // Drawn over the same stretch, the curve joins up on both sides.
    const AutoLane d = drawSpan(old, 400, 600, {{400, 0.9f}, {600, 0.9f}});
    CHECK(laneValueAt(d, 200) == doctest::Approx(0.45f));
    CHECK(laneValueAt(d, 800) == doctest::Approx(0.95f));
}

TEST_CASE("automation: thinning keeps the shape with few points, and every jump") {
    std::vector<AutoPoint> p;
    for (int i = 0; i <= 400; ++i) p.push_back({i * 5, float(i <= 200 ? i / 200.0 : 2.0 - i / 200.0)});
    p.push_back({2000, 0.75f});
    p.push_back({2500, 0.75f});
    AutoLane before, after;
    before.points = p;
    thinPoints(p, kThinTolerance, false);
    after.points = p;
    CHECK(p.size() <= 6);
    for (int t = 0; t <= 2500; t += 7) CHECK(std::fabs(laneValueAt(before, t) - laneValueAt(after, t)) <= kThinTolerance + 1e-5f);
    CHECK(laneValueAt(after, 2000) == 0.75f);

    // A curve that bends keeps as many as it needs.
    std::vector<AutoPoint> sine;
    for (int i = 0; i <= 600; ++i) sine.push_back({i * 5, float(0.5 + 0.5 * std::sin(i * 0.05))});
    before.points = sine;
    thinPoints(sine, kThinTolerance, false);
    after.points = sine;
    CHECK(sine.size() > 20);
    CHECK(sine.size() < 150);   // an arc of a quarter radian strays 0.004 from its chord: 120 of them
    for (int t = 0; t <= 3000; t += 7) CHECK(std::fabs(laneValueAt(before, t) - laneValueAt(after, t)) <= kThinTolerance + 1e-5f);

    std::vector<AutoPoint> steps = {{0, 0.f}, {10, 0.f}, {20, 0.5f}, {30, 0.5f}, {40, 0.f}};
    thinPoints(steps, kThinTolerance, true);
    CHECK(steps.size() == 3);
}

TEST_CASE("automation: moves are laid into the clips under them, folded into a loop, the latest pass winning") {
    SeqIds ids;
    std::vector<uint32_t> take;
    // Over a plain clip: nothing but the lane changes.
    ArrangementPtr a = insertClip(*emptyArrangement(), 0, [] {
        Clip c;
        c.start = kBar;
        c.length = kBar;
        c.notes = {makeNote(0, 100, 60)};
        return c;
    }(), ids);
    ArrangementPtr b = layMoves(*a, 0, kBar, 2 * kBar, {moved(kBar + 960, kBar + 1920, {{int32_t(kBar + 960), 0.f}, {int32_t(kBar + 1920), 1.f}})}, take, ids);
    NR_REQUIRE_VALID(b);
    CHECK(take.empty());
    CHECK(clipOf(b).notes.size() == 1);
    CHECK(curveCount(clipOf(b)) == 1);
    CHECK(playedAt(*b, kBar) == 0.f);                                      // flat before the first point
    CHECK(playedAt(*b, kBar + 1440) == doctest::Approx(0.5f));
    CHECK(playedAt(*b, 2 * kBar - 1) == 1.f);                              // and after the last

    // A second pass over part of it leaves the rest.
    b = layMoves(*b, 0, kBar, 2 * kBar, {moved(kBar + 1200, kBar + 1440, {{int32_t(kBar + 1200), 0.9f}})}, take, ids);
    CHECK(playedAt(*b, kBar + 1100) == doctest::Approx(140.f / 960.f).epsilon(0.01));
    CHECK(playedAt(*b, kBar + 1300) == doctest::Approx(0.9f));
    CHECK(playedAt(*b, kBar + 1700) == doctest::Approx(740.f / 960.f).epsilon(0.01));

    // Over a pattern of one bar played four times: into its loop, where it was heard.
    SeqIds ids2;
    ArrangementPtr p = with(0, 4 * kBar, {}, ids2, int32_t(kBar), 16);
    p = layMoves(*p, 0, 0, 4 * kBar, {moved(kBar + 960, 2 * kBar + 480, {{int32_t(kBar + 960), 0.2f}, {int32_t(2 * kBar), 0.2f}, {int32_t(2 * kBar), 0.7f}, {int32_t(2 * kBar + 480), 0.7f}})}, take, ids2);
    NR_REQUIRE_VALID(p);
    CHECK(clipOf(p).steps == 16);
    CHECK(playedAt(*p, 100) == doctest::Approx(0.7f));
    CHECK(playedAt(*p, 700) == doctest::Approx(0.2f));
    CHECK(playedAt(*p, 3 * kBar + 3000) == doctest::Approx(0.2f));
}

TEST_CASE("automation: a move over empty tape makes a clip over its bars, and the recording's own clip grows") {
    SeqIds ids;
    std::vector<uint32_t> take;
    ArrangementPtr a = layMoves(*emptyArrangement(), 0, 0, 100 * kBar, {moved(kBar + 100, 2 * kBar + 50, {{int32_t(kBar + 100), 0.5f}})}, take, ids);
    NR_REQUIRE_VALID(a);
    REQUIRE(a->tracks[0]->clips.size() == 1);
    CHECK(clipOf(a).start == kBar);
    CHECK(clipOf(a).length == 2 * kBar);
    REQUIRE(take.size() == 1);
    a = layMoves(*a, 0, 0, 100 * kBar, {moved(3 * kBar + 10, 3 * kBar + 500, {{int32_t(3 * kBar + 10), 0.1f}}, 1, 0)}, take, ids);
    REQUIRE(a->tracks[0]->clips.size() == 1);
    CHECK(clipOf(a).length == 3 * kBar);
    CHECK(curveCount(clipOf(a)) == 2);
    // A neighbour is gone round, and the range is kept to.
    SeqIds ids2;
    take.clear();
    ArrangementPtr n = with(kBar + 1920, kBar, {}, ids2);
    n = layMoves(*n, 0, kBar + 480, 4 * kBar, {moved(0, 4 * kBar, {{0, 0.3f}, {int32_t(4 * kBar), 0.6f}})}, take, ids2);
    NR_REQUIRE_VALID(n);
    REQUIRE(n->tracks[0]->clips.size() == 3);
    CHECK(clipOf(n, 0).start == kBar + 480);
    CHECK(clipOf(n, 1).start == kBar + 1920);
    CHECK(playedAt(*n, 2 * kBar) == doctest::Approx(0.45f).epsilon(0.01));
}

TEST_CASE("automation: cutting, lifting, dropping, and joining change nothing that is played") {
    SeqIds ids;
    const ArrangementPtr a = with(kBar, 2 * kBar, {ramp(int32_t(2 * kBar))}, ids);
    const ArrangementPtr cut = splitClip(*a, clipOf(a).id, kBar + 2222, ids);
    REQUIRE(cut->tracks[0]->clips.size() == 2);
    CHECK(plays(*a, *cut, kBar, 3 * kBar));
    const ArrangementPtr back = joinClips(*cut, clipOf(cut, 0).id, clipOf(cut, 1).id);
    REQUIRE(back->tracks[0]->clips.size() == 1);
    CHECK(plays(*a, *back, kBar, 3 * kBar));

    // Dropped elsewhere, the move goes along.
    const TapeRange r = rangeFromTicks(*a, kBar, 3 * kBar);
    Clipboard cb;
    const ArrangementPtr lifted = liftRange(*a, 0, r, kRangeClips, &cb, ids);
    const ArrangementPtr dropped = dropClipboard(*lifted, 0, rangeFromTicks(*a, 5 * kBar, 7 * kBar), cb, ids);
    for (int64_t t = 0; t < 2 * kBar; t += 101) CHECK(playedAt(*dropped, 5 * kBar + t) == doctest::Approx(playedAt(*a, kBar + t)));

    // Joined to a clip without one, the parameter is the sound's own again there.
    SeqIds ids2;
    ArrangementPtr two = with(0, kBar, {ramp(int32_t(kBar))}, ids2);
    Clip plain;
    plain.start = kBar;
    plain.length = kBar;
    two = insertClip(*two, 0, plain, ids2);
    const ArrangementPtr one = joinClips(*two, clipOf(two, 0).id, clipOf(two, 1).id);
    REQUIRE(one->tracks[0]->clips.size() == 1);
    CHECK(plays(*two, *one, 0, 2 * kBar));
    CHECK(playedAt(*one, kBar + 5) == kNoLock);
}

TEST_CASE("automation: a pattern keeps its moves beside its locks through every change of its shape") {
    SeqIds ids;
    ArrangementPtr a = with(0, 3 * kBar, {ramp(int32_t(kBar))}, ids, int32_t(kBar), 16);
    a = replaceClip(*a, clipOf(a).id, withLock(clipOf(a), 4, 0, 3, 0.9f), ids);
    NR_REQUIRE_VALID(a);
    CHECK(clipOf(a).lanes.size() == 2);
    CHECK(lockedSteps(clipOf(a)) == (uint64_t(1) << 4));
    CHECK(playedAt(*a, 4 * kStep + 10) == 0.9f);          // the lock wins on its step
    CHECK(playedAt(*a, 5 * kStep) == doctest::Approx(5.f / 16.f));
    // Cleared, the move is there again; and clearing locks takes no move.
    CHECK(curveCount(withoutLocks(clipOf(a), 4)) == 1);
    CHECK(curveCount(pasteSteps(clipOf(a), 0, 4, copySteps(clipOf(a), 4, 4))) == 1);

    // Cut inside a pass and joined again: the same pattern.
    const ArrangementPtr cut = splitClip(*a, clipOf(a).id, kBar + 5 * kStep, ids);
    CHECK(plays(*a, *cut, 0, 3 * kBar));
    const ArrangementPtr back = joinClips(*cut, clipOf(cut, 0).id, clipOf(cut, 1).id);
    REQUIRE(back->tracks[0]->clips.size() == 1);
    CHECK(clipOf(back).steps == 16);
    CHECK(plays(*a, *back, 0, 3 * kBar));

    // Written out as notes, and made a pattern again.
    const ArrangementPtr notes = unmakePattern(*a, clipOf(a).id, ids);
    NR_REQUIRE_VALID(notes);
    CHECK(clipOf(notes).steps == 0);
    CHECK(curveCount(clipOf(notes)) == 1);
    CHECK(plays(*a, *notes, 0, 3 * kBar));
    const ArrangementPtr again = makePattern(*notes, clipOf(notes).id, 16, ids);
    CHECK(clipOf(again).steps == 16);
    CHECK(plays(*a, *again, 0, kBar));

    // More steps repeat it, fewer cut it, and other steps stretch it.
    const ArrangementPtr more = setPatternSteps(*a, clipOf(a).id, 24, ids);
    CHECK(plays(*a, *more, 0, kBar + 8 * kStep));
    const ArrangementPtr fewer = setPatternSteps(*a, clipOf(a).id, 8, ids);
    CHECK(playedAt(*fewer, 7 * kStep) == doctest::Approx(7.f / 16.f));
    CHECK(playedAt(*fewer, 8 * kStep) == doctest::Approx(0.f));
    const ArrangementPtr slow = setPatternStepTicks(*a, clipOf(a).id, 2 * kStep, ids);
    CHECK(playedAt(*slow, 16 * kStep) == doctest::Approx(0.5f));
    for (const ArrangementPtr& x : {more, fewer, slow}) NR_CHECK_VALID(x);
}

TEST_CASE("automation: a move belongs to its module, and one of another module lies beside it") {
    Clip c;
    c.length = kBar;
    c = withCurve(c, ramp(int32_t(kBar)));
    CHECK(findCurve(c, 0, 3, "nami.tide"));
    CHECK_FALSE(findCurve(c, 0, 3, "nami.beacon"));
    AutoLane other = newCurve(0, 3, true, "nami.beacon");
    other.points = {{0, 1.f}};
    c = withCurve(c, other);
    CHECK(curveCount(c) == 2);
    CHECK(findCurve(c, 0, 3, "nami.beacon")->hold);
    other.points.clear();
    c = withCurve(c, other);
    CHECK(curveCount(c) == 1);
    // A lane from before there were moves plays with any module, and is taken over by a new move.
    Clip old;
    old.length = kBar;
    old.lanes.resize(1);
    old.lanes[0].param = 3;
    old.lanes[0].points = {{0, 0.5f}};
    CHECK(findCurve(old, 0, 3, "anything"));
    old = withCurve(old, ramp(int32_t(kBar)));
    CHECK(old.lanes.size() == 1);
}

TEST_CASE("automation: at random, cuts, joins, and patterns written out never change what a parameter plays") {
    uint32_t seed = 20261230;
    auto roll = [&seed](int n) {
        seed = seed * 1664525u + 1013904223u;
        return int((seed >> 8) % uint32_t(n));
    };
    for (int round = 0; round < 400; ++round) {
        CAPTURE(round);
        SeqIds ids;
        const int steps = roll(3) == 0 ? 0 : 1 + roll(24);
        const int32_t loop = steps * kStep;
        const int64_t length = steps > 0 ? int64_t(loop) + roll(3 * loop) : 1 + roll(int(2 * kBar));
        AutoLane l = newCurve(0, 3, roll(4) == 0, "nami.tide");
        const int64_t content = steps > 0 && loop < length ? loop : length;
        std::vector<int> ticks;
        for (int i = 0, n = 1 + roll(9); i < n; ++i) ticks.push_back(roll(int(content) + 1));
        std::sort(ticks.begin(), ticks.end());
        for (int t : ticks) l.points.push_back({t, float(roll(101)) / 100.f});
        ArrangementPtr a = with(roll(4000), length, roll(5) == 0 && steps > 0 ? std::vector<AutoLane>() : std::vector<AutoLane>{l}, ids,
                                loop, steps);
        for (int i = 0; steps > 0 && i < roll(4); ++i)
            a = replaceClip(*a, clipOf(a).id, withLock(clipOf(a), roll(steps), 0, 3, float(roll(101)) / 100.f), ids);
        const int64_t from = clipOf(a).start, to = from + clipOf(a).length;
        ArrangementPtr b = a;
        for (int cut = 0; cut < 1 + roll(3); ++cut) {
            int64_t at = from + roll(int(to - from));
            // Locks are read a step at a time, so a pattern that has them is cut between steps.
            if (steps > 0 && lockedSteps(clipOf(a)) != 0) at -= (at - from) % kStep;
            const ClipHit hit = clipAt(*b, 0, at);
            if (hit && at > hit.clip->start) b = splitClip(*b, hit.clip->id, at, ids);
        }
        NR_REQUIRE_VALID(b);
        CHECK(plays(*a, *b, from, to));
        while (b->tracks[0]->clips.size() > 1) {
            const ArrangementPtr c = joinClips(*b, clipOf(b, 0).id, clipOf(b, 1).id);
            NR_REQUIRE_VALID(c);
            REQUIRE(c->tracks[0]->clips.size() + 1 == b->tracks[0]->clips.size());
            REQUIRE(plays(*a, *c, from, to));
            b = c;
        }
        if (steps > 0) {
            const ArrangementPtr n = unmakePattern(*a, clipOf(a).id, ids);
            NR_REQUIRE_VALID(n);
            CHECK(plays(*a, *n, from, to));
        }
    }
}

// ---- the file ----

namespace {

Project projectWith(const Clip& c) {
    Project p;
    Arrangement a = *emptyArrangement();
    auto lane = std::make_shared<TrackLane>();
    lane->clips.push_back(std::make_shared<Clip>(c));
    a.tracks[0] = lane;
    p.arrangement = std::make_shared<Arrangement>(a);
    p.sounds[0].instrument.id = "nami.tide";
    p.nextId = 100;
    return p;
}

Clip clipWith(const AutoLane& lane, int steps = 0) {
    Clip c;
    c.id = 7;
    c.length = 2 * kBar;
    if (steps > 0) {
        c.loopLength = int32_t(kBar);
        c.steps = uint8_t(steps);
    }
    c.lanes.push_back(lane);
    return c;
}

}  // namespace

TEST_CASE("automation: the file number is the lowest an older build plays the moves right with") {
    // A dial of the instrument or an effect on an ordinary clip: every build plays that.
    CHECK(projectFormatFor(projectWith(clipWith(ramp(960)))) == 1);
    AutoLane fx = ramp(960, 0.f, 1.f, kSlotFx2, 5);
    fx.module.clear();
    CHECK(projectFormatFor(projectWith(clipWith(fx))) == 1);
    // What older builds would play wrongly needs 4: on a pattern, a selector's, a source's.
    CHECK(projectFormatFor(projectWith(clipWith(ramp(960), 16))) == 4);
    AutoLane selector = ramp(960);
    selector.hold = true;
    CHECK(projectFormatFor(projectWith(clipWith(selector))) == 4);
    for (int slot : {int(kSlotMod), int(kSlotModB)}) {
        AutoLane mod = ramp(960, 0.f, 1.f, slot, 0);
        mod.module.clear();
        CHECK(projectFormatFor(projectWith(clipWith(mod))) == 4);
    }
    // Asleep: an older build would wake it on whatever module is there.
    Project p = projectWith(clipWith(ramp(960)));
    p.sounds[0].instrument.id = "nami.beacon";
    CHECK(projectFormatFor(p) == 4);
    // Without moves nothing changes: locks are 2, chance 3, and with either a move on a pattern is 4.
    Clip c = clipWith(ramp(960));
    c.lanes.clear();
    CHECK(projectFormatFor(projectWith(c)) == 1);
    c.loopLength = int32_t(kBar);
    c.steps = 16;
    CHECK(projectFormatFor(projectWith(withLock(c, 2, 0, 0, 0.5f))) == 2);
    c.notes = {makeNote(0, 100, 60)};
    c.notes[0].chance = 50;
    CHECK(projectFormatFor(projectWith(c)) == 3);
    c.lanes.push_back(ramp(960));
    CHECK(projectFormatFor(projectWith(c)) == 4);
}

TEST_CASE("automation: a tape with moves reads back as it was, and one without them is written as ever") {
    Clip c = clipWith(ramp(960));
    AutoLane b = ramp(480, 0.25f, 0.5f, kSlotModB, 9);
    b.module = "nami.gull";
    b.hold = true;
    c.lanes.push_back(b);
    const Project p = projectWith(c);
    Project q;
    std::string error;
    REQUIRE(projectFromJson(projectToJson(p), &q, &error));
    CHECK(equal(*q.arrangement->tracks[0]->clips[0], c));

    // Other lanes carry none of the new keys.
    Clip old = clipWith(ramp(960));
    old.lanes[0].curve = false;
    old.lanes[0].module.clear();
    const std::string text = projectToJson(projectWith(old));
    CHECK(text.find("\"curve\"") == std::string::npos);
    CHECK(text.find("\"module\"") == std::string::npos);
    CHECK(text.find("\"hold\"") == std::string::npos);
    // A lane on a modulation slot from before wave 11 is no move: it did nothing then and does not now.
    old.lanes[0].slot = kSlotMod;
    CHECK(projectFormatFor(projectWith(old)) == 1);
    CHECK(curveCount(old) == 0);
}
