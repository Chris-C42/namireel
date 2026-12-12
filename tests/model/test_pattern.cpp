// SPDX-License-Identifier: GPL-3.0-or-later
// Pattern clips (model/pattern.h): making one, its steps and repeats, notes folded onto its
// steps, locks as lanes held flat over whole steps, and what the tape edits, saving, and
// loading do with them.
#include <string>
#include <vector>

#include "helpers.h"
#include "model/compare.h"
#include "model/pattern.h"
#include "model/project_io.h"
#include "model/tape_edit.h"

using namespace nr;
using namespace nrtest;

namespace {

const int64_t kBar = 4 * kPPQ;
const int32_t kStep = kPatternStepTicks;

ArrangementPtr withClip(const ArrangementPtr& a, int track, const Clip& c, SeqIds& ids) {
    ArrangementPtr b = insertClip(*a, track, c, ids);
    NR_REQUIRE_VALID(b);
    return b;
}

const Clip& only(const ArrangementPtr& a, int track, size_t index = 0) {
    REQUIRE(a->tracks[size_t(track)]->clips.size() > index);
    return *a->tracks[size_t(track)]->clips[index];
}

// "tick@pitch" for every note a clip plays over its whole length, in order: what is heard.
std::string heard(const Clip& c) {
    std::string s;
    const int64_t loop = (c.loopLength > 0 && c.loopLength < c.length) ? c.loopLength : c.length;
    for (int64_t base = 0; base < c.length; base += loop) {
        for (const Note& n : c.notes) {
            if (n.start >= loop || base + n.start >= c.length) continue;
            if (!s.empty()) s += " ";
            s += std::to_string(c.start + base + n.start) + "@" + std::to_string(int(n.pitch));
        }
    }
    return s;
}

// The lock of one parameter on every step, as text: "-" where there is none.
std::string lockRow(const Clip& c, int slot, int param) {
    std::string s;
    for (int i = 0; i < c.steps; ++i) {
        const float v = lockAt(c, i, slot, param);
        if (!s.empty()) s += " ";
        s += v < 0.f ? std::string("-") : std::to_string(int(v * 100.f + 0.5f));
    }
    return s;
}

// A 16-step pattern on track 0 at `at` with a few notes and two locks.
ArrangementPtr patternTape(SeqIds& ids, int64_t at = 0, uint32_t* idOut = nullptr) {
    uint32_t id = 0;
    ArrangementPtr a = addPattern(*emptyArrangement(), 0, at, 16, ids, &id);
    NR_REQUIRE_VALID(a);
    REQUIRE(id != 0);
    Clip c = only(a, 0);
    c.notes = {makeNote(0, kStep, 36), makeNote(4 * kStep, kStep, 38), makeNote(8 * kStep, kStep, 36),
               makeNote(12 * kStep, 2 * kStep, 38)};
    c = withLock(c, 4, 0, 1, 0.25f);
    c = withLock(c, 12, 1, 0, 0.8f);
    a = replaceClip(*a, id, c, ids);
    NR_REQUIRE_VALID(a);
    if (idOut) *idOut = id;
    return a;
}

}  // namespace

TEST_CASE("pattern: a new pattern is one pass of sixteen steps, fewer where the next clip is near, none on a clip") {
    SeqIds ids;
    uint32_t id = 0;
    ArrangementPtr a = addPattern(*emptyArrangement(), 2, kBar, 16, ids, &id);
    NR_REQUIRE_VALID(a);
    const Clip& p = only(a, 2);
    CHECK(id == p.id);
    CHECK(isPattern(p));
    CHECK(p.start == kBar);
    CHECK(p.length == kBar);
    CHECK(p.loopLength == kBar);
    CHECK(p.steps == 16);
    CHECK(patternStep(p) == kStep);
    CHECK(patternRepeats(p) == 1);
    CHECK(p.notes.empty());

    // On a clip: nothing. With half a bar of room: eight steps. With less than eight: nothing.
    CHECK(identical(*a, *addPattern(*a, 2, kBar + 100, 16, ids)));
    ArrangementPtr b = withClip(a, 3, makeClip(0, 3 * kBar, kBar), ids);
    b = addPattern(*b, 3, 2 * kBar + kBar / 2, 16, ids, &id);
    REQUIRE(b->tracks[3]->clips.size() == 2);
    CHECK(only(b, 3, 0).steps == 8);
    CHECK(only(b, 3, 0).length == kBar / 2);
    CHECK(identical(*b, *addPattern(*b, 3, 3 * kBar - kBar / 4, 16, ids)));
    // Thirty-two steps where there is room.
    b = addPattern(*b, 5, 0, 32, ids);
    CHECK(only(b, 5).steps == 32);
    CHECK(only(b, 5).loopLength == 2 * kBar);
    // A plain looping clip is not a pattern, nor is a pattern whose loop the steps do not divide.
    Clip loop = makeClip(1, 0, 4 * kBar);
    loop.loopLength = int32_t(kBar);
    CHECK_FALSE(isPattern(loop));
    loop.steps = 16;
    CHECK(isPattern(loop));
    loop.loopLength = int32_t(kBar) + 1;
    CHECK_FALSE(isPattern(loop));
}

TEST_CASE("pattern: notes put on a pattern fold onto its steps, and it never grows for them") {
    SeqIds ids;
    uint32_t id = 0;
    ArrangementPtr a = patternTape(ids, kBar, &id);
    a = setPatternRepeats(*a, id, 3, ids);
    NR_REQUIRE_VALID(a);
    REQUIRE(only(a, 0).length == 3 * kBar);

    // A note in the third pass lands on its step in the first; one between steps goes to the
    // nearest; one just before the loop's end goes to the first step.
    std::vector<Note> add = {makeNote(int32_t(kBar + 2 * kBar + 2 * kStep), kStep, 40),
                             makeNote(int32_t(kBar + 6 * kStep + 100), kStep, 41),
                             makeNote(int32_t(kBar + 16 * kStep - 30), kStep, 42)};
    ArrangementPtr b = rewriteNotes(*a, 0, {}, add, ids);
    NR_REQUIRE_VALID(b);
    const Clip& p = only(b, 0);
    CHECK(p.length == 3 * kBar);
    CHECK(p.start == kBar);
    NoteRef r;
    r.tick = kBar + 2 * kStep;
    r.pitch = 40;
    CHECK(noteAt(*b, 0, r));
    r.tick = kBar + 6 * kStep;
    r.pitch = 41;
    CHECK(noteAt(*b, 0, r));
    r.tick = kBar;
    r.pitch = 42;
    CHECK(noteAt(*b, 0, r));

    // A long note on the last pass is cut at the clip's end; the pattern stays three passes.
    b = rewriteNotes(*a, 0, {}, {makeNote(int32_t(kBar + 15 * kStep), int32_t(4 * kBar), 43)}, ids);
    CHECK(only(b, 0).length == 3 * kBar);
    // A note just after the pattern does not make it grow: it gets a clip of its own, as does
    // one in the bar before it.
    b = rewriteNotes(*a, 0, {}, {makeNote(int32_t(4 * kBar + kStep), kStep, 50), makeNote(int32_t(kStep), kStep, 51)},
                     ids);
    NR_REQUIRE_VALID(b);
    REQUIRE(b->tracks[0]->clips.size() == 3);
    CHECK(only(b, 0, 0).start == 0);
    CHECK(only(b, 0, 0).length == kBar);
    CHECK(only(b, 0, 1).start == kBar);
    CHECK(only(b, 0, 1).length == 3 * kBar);
    CHECK(only(b, 0, 2).start == 4 * kBar);
    CHECK(only(b, 0, 2).steps == 0);

    // Recording: what is played over the pattern is folded onto its steps.
    const Clip folded = foldIntoPattern(only(a, 0), {makeNote(int32_t(kBar + kBar + 3 * kStep + 20), 90, 47)});
    bool found = false;
    for (const Note& n : folded.notes) found = found || (n.start == 3 * kStep && n.pitch == 47);
    CHECK(found);
    CHECK(folded.length == 3 * kBar);
}

TEST_CASE("pattern: locks are lanes held flat over whole steps; a step without one leaves the sound alone") {
    SeqIds ids;
    ArrangementPtr a = patternTape(ids);
    const Clip& p = only(a, 0);
    CHECK(lockRow(p, 0, 1) == "- - - - 25 - - - - - - - - - - -");
    CHECK(lockRow(p, 1, 0) == "- - - - - - - - - - - - 80 - - -");
    CHECK(lockRow(p, 0, 0) == "- - - - - - - - - - - - - - - -");
    CHECK(lockedSteps(p) == ((1u << 4) | (1u << 12)));
    // The lane: kNoLock where there is no lock, two points at each change.
    const AutoLane* lane = nullptr;
    for (const AutoLane& l : p.lanes)
        if (l.slot == 0 && l.param == 1) lane = &l;
    REQUIRE(lane);
    REQUIRE(lane->points.size() == 6);
    CHECK(lane->points[0].value == kNoLock);
    CHECK(lane->points[1].tick == 4 * kStep);
    CHECK(lane->points[2].tick == 4 * kStep);
    CHECK(lane->points[2].value == 0.25f);
    CHECK(lane->points[3].tick == 5 * kStep);

    // Neighbouring locks of the same value make one run; another value a step of its own.
    Clip c = withLock(p, 5, 0, 1, 0.25f);
    c = withLock(c, 6, 0, 1, 0.5f);
    CHECK(lockRow(c, 0, 1) == "- - - - 25 25 50 - - - - - - - - -");
    // Clearing one lock, then every lock of a step.
    c = withLock(c, 5, 0, 1, kNoLock);
    CHECK(lockRow(c, 0, 1) == "- - - - 25 - 50 - - - - - - - - -");
    c = withLock(c, 12, 0, 1, 1.f);
    c = withoutLocks(c, 12);
    CHECK(lockRow(c, 0, 1) == "- - - - 25 - 50 - - - - - - - - -");
    CHECK(lockRow(c, 1, 0) == "- - - - - - - - - - - - - - - -");
    CHECK(c.lanes.size() == 1);   // a lane with no lock left is gone
    c = withoutLocks(withoutLocks(c, 4), 6);
    CHECK(c.lanes.empty());
    // Out of range asks change nothing.
    CHECK(equal(withLock(p, 16, 0, 1, 0.5f), p));
    CHECK(equal(withLock(p, 2, 3, 1, 0.5f), p));
    CHECK(lockAt(p, -1, 0, 1) == kNoLock);

    // The arrangement with them is valid, and tidying keeps kNoLock as it is.
    const ArrangementPtr b = replaceClip(*a, p.id, withLock(p, 0, 2, 3, 0.f), ids);
    NR_CHECK_VALID(b);
    CHECK(lockRow(only(b, 0), 2, 3) == "0 - - - - - - - - - - - - - - -");
}

TEST_CASE("pattern: more steps repeat the pattern, fewer keep the first; repeats follow the room") {
    SeqIds ids;
    uint32_t id = 0;
    ArrangementPtr a = patternTape(ids, 0, &id);
    a = withClip(a, 0, makeClip(0, 6 * kBar, kBar), ids);

    ArrangementPtr b = setPatternSteps(*a, id, 32, ids);
    NR_REQUIRE_VALID(b);
    const Clip& p32 = only(b, 0);
    CHECK(p32.steps == 32);
    CHECK(p32.loopLength == 2 * kBar);
    CHECK(p32.length == 2 * kBar);          // one whole pass of the new loop
    CHECK(heard(p32) == "0@36 960@38 1920@36 2880@38 3840@36 4800@38 5760@36 6720@38");
    CHECK(lockRow(p32, 0, 1) == "- - - - 25 - - - - - - - - - - - - - - - 25 - - - - - - - - - - -");

    ArrangementPtr c = setPatternSteps(*b, id, 8, ids);
    NR_REQUIRE_VALID(c);
    const Clip& p8 = only(c, 0);
    CHECK(p8.steps == 8);
    CHECK(p8.loopLength == kBar / 2);
    CHECK(p8.length == 2 * kBar);           // the clip keeps its length: four passes now
    CHECK(patternRepeats(p8) == 4);
    CHECK(heard(p8) == "0@36 960@38 1920@36 2880@38 3840@36 4800@38 5760@36 6720@38");
    CHECK(lockRow(p8, 0, 1) == "- - - - 25 - - -");
    CHECK(lockRow(p8, 1, 0) == "- - - - - - - -");   // step 13 is gone
    CHECK(identical(*c, *setPatternSteps(*c, id, 8, ids)));
    CHECK(identical(*c, *setPatternSteps(*c, id, 0, ids)));

    // Repeats: as many as asked, as far as the next clip (at bar 6) lets them.
    ArrangementPtr d = setPatternRepeats(*a, id, 4, ids);
    NR_REQUIRE_VALID(d);
    CHECK(only(d, 0).length == 4 * kBar);
    CHECK(patternRoom(*d, id) == 6);
    d = setPatternRepeats(*d, id, 50, ids);
    CHECK(only(d, 0).length == 6 * kBar);
    CHECK(only(d, 0, 1).start == 6 * kBar);   // the next clip is untouched
    CHECK(only(d, 0, 1).length == kBar);
    d = setPatternRepeats(*d, id, 0, ids);
    CHECK(only(d, 0).length == kBar);
    CHECK(lockRow(only(d, 0), 0, 1) == "- - - - 25 - - - - - - - - - - -");
    CHECK(identical(*d, *setPatternRepeats(*d, id, 1, ids)));
}

TEST_CASE("pattern: an ordinary clip becomes a pattern, and a pattern an ordinary clip that sounds the same") {
    SeqIds ids;
    Clip plain = makeClip(1, kBar, 2 * kBar);
    plain.notes = {makeNote(0, kStep, 60), makeNote(3 * kStep + 70, kStep, 62), makeNote(15 * kStep + 200, kStep, 64),
                   makeNote(int32_t(kBar + kStep), kStep, 65)};
    AutoLane level;
    level.slot = 0;
    level.param = 2;
    level.points = {{0, 0.f}, {int32_t(kBar), 1.f}};   // a ramp over the first bar
    plain.lanes.push_back(level);
    ArrangementPtr a = withClip(emptyArrangement(), 0, plain, ids);

    PatternChange ch;
    ArrangementPtr b = makePattern(*a, 1, 16, ids, &ch);
    NR_REQUIRE_VALID(b);
    const Clip& p = only(b, 0);
    CHECK(isPattern(p));
    CHECK(p.length == 2 * kBar);               // it keeps its length: two passes
    CHECK(ch.moved == 2);                       // one onto step 4, one round to step 1
    CHECK(ch.dropped == 1);                     // the note in the second bar
    CHECK(heard(p) == "3840@60 3840@64 4560@62 7680@60 7680@64 8400@62");
    // The ramp became a lock on every step, each its value at the step's middle.
    CHECK(lockAt(p, 0, 0, 2) == doctest::Approx(1.0 / 32.0));
    CHECK(lockAt(p, 15, 0, 2) == doctest::Approx(31.0 / 32.0));
    CHECK(identical(*b, *makePattern(*b, 1, 16, ids)));   // already one

    // Back: the notes and the locks written out over the clip's length.
    ArrangementPtr c = unmakePattern(*b, 1, ids);
    NR_REQUIRE_VALID(c);
    const Clip& o = only(c, 0);
    CHECK_FALSE(isPattern(o));
    CHECK(o.loopLength == 0);
    CHECK(heard(o) == heard(p));
    REQUIRE(o.lanes.size() == 1);
    // And round again: the same pattern.
    ArrangementPtr d = makePattern(*c, 1, 16, ids, &ch);
    CHECK(heard(only(d, 0)) == heard(p));
    CHECK(lockAt(only(d, 0), 7, 0, 2) == lockAt(p, 7, 0, 2));

    // Unmaking a pattern with steps that have no lock writes kNoLock there.
    uint32_t id = 0;
    ArrangementPtr e = patternTape(ids, 0, &id);
    e = setPatternRepeats(*e, id, 2, ids);
    e = unmakePattern(*e, id, ids);
    NR_REQUIRE_VALID(e);
    bool none = false, some = false;
    for (const AutoLane& l : only(e, 0).lanes)
        for (const AutoPoint& pt : l.points) {
            none = none || pt.value == kNoLock;
            some = some || pt.value == 0.25f;
        }
    CHECK(none);
    CHECK(some);
}

TEST_CASE("pattern: a cut leaves two patterns that play the same, and a join gives the one back, locks and all") {
    SeqIds ids;
    uint32_t id = 0;
    ArrangementPtr a = patternTape(ids, 0, &id);
    a = setPatternRepeats(*a, id, 4, ids);
    const std::string before = heard(only(a, 0));

    // On a bar line, on a step, inside the first pass, and between two steps where nothing is
    // sounding. (A cut through a sounding note shortens it, and the join then writes the loop
    // out, as for any looping clip.)
    for (int64_t at : {int64_t(kBar), int64_t(kBar + 4 * kStep), int64_t(kBar / 2), int64_t(2 * kBar + 600)}) {
        CAPTURE(at);
        uint32_t right = 0;
        const ArrangementPtr cut = splitClip(*a, id, at, ids, &right);
        NR_REQUIRE_VALID(cut);
        REQUIRE(cut->tracks[0]->clips.size() == 2);
        const Clip& l = only(cut, 0, 0);
        const Clip& r = only(cut, 0, 1);
        CHECK(l.steps == 16);
        CHECK(r.steps == 16);
        CHECK(heard(l) + " " + heard(r) == before);
        if (at % kStep == 0) {
            // The right piece's step 1 is the step the cut fell on.
            const int first = int(at % kBar / kStep);
            CHECK(lockAt(r, (4 - first + 16) % 16, 0, 1) == 0.25f);
        }
        const ArrangementPtr joined = joinAt(*cut, 0, at, 0);
        NR_REQUIRE_VALID(joined);
        REQUIRE(joined->tracks[0]->clips.size() == 1);
        const Clip& j = only(joined, 0);
        CHECK(heard(j) == before);
        CHECK(isPattern(j));
        CHECK(j.loopLength == kBar);
        CHECK(lockRow(j, 0, 1) == lockRow(only(a, 0), 0, 1));
        CHECK(lockRow(j, 1, 0) == lockRow(only(a, 0), 1, 0));
    }

    // Two patterns that are not one cut apart are written out as an ordinary clip.
    uint32_t other = 0;
    ArrangementPtr b = addPattern(*a, 0, 4 * kBar, 16, ids, &other);
    Clip o = only(b, 0, 1);
    o.notes = {makeNote(0, kStep, 70)};
    b = replaceClip(*b, other, o, ids);
    const ArrangementPtr written = joinAt(*b, 0, 4 * kBar, 0);
    NR_REQUIRE_VALID(written);
    REQUIRE(written->tracks[0]->clips.size() == 1);
    CHECK_FALSE(isPattern(only(written, 0)));
    CHECK(only(written, 0).steps == 0);
    CHECK(heard(only(written, 0)) == before + " 15360@70");
}

TEST_CASE("pattern: a lift and a drop carry a pattern with its locks; a copy of part of one is still one") {
    SeqIds ids;
    uint32_t id = 0;
    ArrangementPtr a = patternTape(ids, 0, &id);
    a = setPatternRepeats(*a, id, 2, ids);
    Clipboard cb;
    const ArrangementPtr lifted = liftRange(*a, 0, rangeFromTicks(*a, 0, 2 * kBar), kRangeClips, &cb, ids);
    CHECK(lifted->tracks[0]->clips.empty());
    const ArrangementPtr dropped = dropClipboard(*lifted, 3, rangeFromTicks(*lifted, 8 * kBar, 8 * kBar), cb, ids);
    NR_REQUIRE_VALID(dropped);
    const Clip& p = only(dropped, 3);
    CHECK(isPattern(p));
    CHECK(p.start == 8 * kBar);
    CHECK(lockRow(p, 0, 1) == lockRow(only(a, 0), 0, 1));
    CHECK(lockRow(p, 1, 0) == lockRow(only(a, 0), 1, 0));

    const Clipboard part = copyRange(*a, 0, rangeFromTicks(*a, kBar / 2, 2 * kBar), kRangeClips);
    REQUIRE(part.clips.size() == 1);
    CHECK(isPattern(part.clips[0]));
    CHECK(lockAt(part.clips[0], (4 + 8) % 16, 0, 1) == 0.25f);   // turned by the eight steps left behind
}

TEST_CASE("pattern: saved and loaded with its steps and its steps without locks; older files load as before") {
    SeqIds ids;
    uint32_t id = 0;
    Project p;
    p.arrangement = patternTape(ids, kBar, &id);
    const std::string text = projectToJson(p);
    CHECK(text.find("\"steps\"") != std::string::npos);
    Project back;
    REQUIRE(projectFromJson(text, &back));
    NR_REQUIRE_VALID(back.arrangement);
    const Clip& q = only(back.arrangement, 0);
    CHECK(equal(q, only(p.arrangement, 0)));
    CHECK(lockRow(q, 0, 1) == "- - - - 25 - - - - - - - - - - -");

    // A clip without the key is not a pattern, and a file without patterns gains no key.
    Project plain;
    Clip c = makeClip(1, 0, kBar);
    c.notes = {makeNote(0, kStep, 60)};
    plain.arrangement = withClip(emptyArrangement(), 0, c, ids);
    const std::string text2 = projectToJson(plain);
    CHECK(text2.find("\"steps\"") == std::string::npos);
    Project back2;
    REQUIRE(projectFromJson(text2, &back2));
    CHECK(only(back2.arrangement, 0).steps == 0);
}
