// SPDX-License-Identifier: GPL-3.0-or-later
// Patterns II (model/pattern.h, wave 7): step counts from 1 to 64 and step lengths other than a
// sixteenth, lengths in passes or bars, a step's chance and ratchet and the dice behind them,
// a pattern written out as it plays, copying steps and locks, and the file format they need.
#include <algorithm>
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

const Clip& only(const ArrangementPtr& a, int track, size_t index = 0) {
    REQUIRE(a->tracks[size_t(track)]->clips.size() > index);
    return *a->tracks[size_t(track)]->clips[index];
}

// "start+length@pitch" for each note of a clip.
std::string notesOf(const Clip& c) {
    std::string s;
    for (const Note& n : c.notes) {
        if (!s.empty()) s += " ";
        s += std::to_string(n.start) + "+" + std::to_string(n.length) + "@" + std::to_string(int(n.pitch));
    }
    return s;
}

std::string lockRow(const Clip& c, int slot, int param) {
    std::string s;
    for (int i = 0; i < c.steps; ++i) {
        const float v = lockAt(c, i, slot, param);
        if (!s.empty()) s += " ";
        s += v < 0.f ? std::string("-") : std::to_string(int(v * 100.f + 0.5f));
    }
    return s;
}

// A pattern of `steps` steps of `step` ticks on track 0 at `at`, one pass long, with the notes
// given (starts in steps) and a lock on step 1's parameter 2 of the instrument.
ArrangementPtr patternOf(SeqIds& ids, int steps, int32_t step, const std::vector<int>& at, uint32_t* idOut,
                         int64_t start = 0) {
    uint32_t id = 0;
    ArrangementPtr a = addPattern(*emptyArrangement(), 0, start, steps, ids, &id, step);
    NR_REQUIRE_VALID(a);
    REQUIRE(id != 0);
    Clip c = only(a, 0);
    REQUIRE(c.steps == steps);
    for (int i : at) c.notes.push_back(makeNote(i * step, step, 60 + i));
    c = withLock(c, 1, 0, 2, 0.5f);
    a = replaceClip(*a, id, c, ids);
    NR_REQUIRE_VALID(a);
    *idOut = id;
    return a;
}

Project projectWith(const ArrangementPtr& a) {
    Project p;
    p.arrangement = a;
    return p;
}

}  // namespace

TEST_CASE("patterns II: any count from 1 to 64, odd ones too, and steps of 1/4 to 1/32 with triplets") {
    SeqIds ids;
    for (int32_t step : kPatternSizes) {
        for (int steps : {1, 5, 7, 12, 16, 23, 64}) {
            CAPTURE(step);
            CAPTURE(steps);
            uint32_t id = 0;
            const ArrangementPtr a = addPattern(*emptyArrangement(), 0, 0, steps, ids, &id, step);
            REQUIRE(id != 0);
            const Clip& c = only(a, 0);
            CHECK(isPattern(c));
            CHECK(c.steps == steps);
            CHECK(patternStep(c) == step);
            CHECK(c.loopLength == steps * step);
            CHECK(c.length == steps * step);
            // Only patterns: such a tape is read safely by waves 5 and 6.
            CHECK(projectFormatFor(projectWith(a)) == 2);
        }
    }
    // More than 64 is not offered: the most of the usual counts that fit instead.
    uint32_t id = 0;
    const ArrangementPtr a = addPattern(*emptyArrangement(), 0, 0, 65, ids, &id, kStep);
    CHECK(only(a, 0).steps == 32);
    // The count turns either way, a step at a time, as far as 64 and as near as 1.
    ArrangementPtr b = setPatternSteps(*a, id, 64, ids);
    CHECK(only(b, 0).steps == 64);
    CHECK(identical(*b, *setPatternSteps(*b, id, 65, ids)));
    b = setPatternSteps(*b, id, 1, ids);
    CHECK(only(b, 0).steps == 1);
    CHECK(identical(*b, *setPatternSteps(*b, id, 0, ids)));
    // Locks reach every step of 64.
    Clip c = only(setPatternSteps(*a, id, 64, ids), 0);
    c = withLock(c, 63, 0, 0, 0.5f);
    CHECK(lockedSteps(c) == (uint64_t(1) << 63));
}

TEST_CASE("patterns II: a new step length stretches the loop; notes keep their steps and their share of them") {
    SeqIds ids;
    uint32_t id = 0;
    ArrangementPtr a = patternOf(ids, 16, kStep, {0, 4, 9}, &id);
    {
        Clip c = only(a, 0);
        c.notes[1].length = kStep / 2;   // half a step
        a = setPatternRepeats(*replaceClip(*a, id, c, ids), id, 2, ids);
    }
    REQUIRE(only(a, 0).length == 2 * kBar);

    // Eighths: twice as long, notes on the same steps, the half-step note half an eighth, and as
    // many passes as before.
    const ArrangementPtr e = setPatternStepTicks(*a, id, kPPQ / 2, ids);
    NR_REQUIRE_VALID(e);
    const Clip& c = only(e, 0);
    CHECK(c.steps == 16);
    CHECK(patternStep(c) == kPPQ / 2);
    CHECK(c.loopLength == 2 * kBar);
    CHECK(c.length == 4 * kBar);
    CHECK(notesOf(c) == "0+480@60 1920+240@64 4320+480@69");
    CHECK(lockRow(c, 0, 2) == lockRow(only(a, 0), 0, 2));
    // And back: as it was.
    CHECK(equal(only(setPatternStepTicks(*e, id, kStep, ids), 0), only(a, 0)));

    // Sixteenth triplets: two thirds as long.
    const ArrangementPtr t = setPatternStepTicks(*a, id, kPPQ / 6, ids);
    CHECK(patternStep(only(t, 0)) == kPPQ / 6);
    CHECK(only(t, 0).length == 2 * 16 * (kPPQ / 6));
    CHECK(notesOf(only(t, 0)) == "0+160@60 640+80@64 1440+160@69");

    // Where the next clip is near, the pattern stops at it, partway through a pass.
    ArrangementPtr near = insertClip(*a, 0, makeClip(99, 3 * kBar, kBar), ids);
    const ArrangementPtr squeezed = setPatternStepTicks(*near, id, kPPQ / 2, ids);
    NR_REQUIRE_VALID(squeezed);
    CHECK(only(squeezed, 0).length == 3 * kBar);
    CHECK(only(squeezed, 0, 1).start == 3 * kBar);
    // Nothing to do: the same length, or one off the list's range.
    CHECK(identical(*a, *setPatternStepTicks(*a, id, kStep, ids)));
    CHECK(identical(*a, *setPatternStepTicks(*a, id, 0, ids)));
}

TEST_CASE("patterns II: a loop that is not whole bars steps through passes and bars, and fills its clip") {
    SeqIds ids;
    uint32_t id = 0;
    // Twelve sixteenths: three quarters of a bar.
    ArrangementPtr a = patternOf(ids, 12, kStep, {0, 3}, &id);
    const int64_t loop = 12 * kStep;
    REQUIRE(only(a, 0).length == loop);
    std::vector<int64_t> stops;
    for (int i = 0; i < 7; ++i) {
        const int64_t next = nextPatternLength(*a, id, kBar, 1);
        stops.push_back(next);
        a = setPatternLength(*a, id, next, ids);
        NR_REQUIRE_VALID(a);
    }
    // 1 bar, 2 passes, 2 bars, 3 passes, 3 bars (= 4 passes), 5 passes, 4 bars.
    const std::vector<int64_t> want = {kBar, 2 * loop, 2 * kBar, 3 * loop, 3 * kBar, 5 * loop, 4 * kBar};
    CHECK(stops == want);
    // Down again the same way; never below one pass.
    CHECK(nextPatternLength(*a, id, kBar, -1) == 5 * loop);
    a = setPatternLength(*a, id, loop, ids);
    CHECK(nextPatternLength(*a, id, kBar, -1) == loop);
    // A loop of whole bars steps through passes only, as before.
    uint32_t two = 0;
    const ArrangementPtr b = patternOf(ids, 32, kStep, {0}, &two);
    CHECK(nextPatternLength(*b, two, kBar, 1) == 4 * kBar);
    // A pattern four bars long with a loop of three quarters plays its notes in every pass, the
    // last cut short: the bake agrees with the loop.
    a = setPatternLength(*a, id, 4 * kBar, ids);
    std::vector<Note> heard;
    REQUIRE(heardPatternNotes(only(a, 0), 0, heard));
    CHECK(heard.size() == 12u);   // five whole passes, and a third of a sixth that holds both notes too
}

TEST_CASE("patterns II: chance and ratchet belong to a step; a note joining a step takes them") {
    SeqIds ids;
    uint32_t id = 0;
    ArrangementPtr a = patternOf(ids, 16, kStep, {0, 4}, &id);
    Clip c = only(a, 0);
    c.notes.push_back(makeNote(4 * kStep, kStep, 67));   // a second note on step 5
    std::stable_sort(c.notes.begin(), c.notes.end(), [](const Note& x, const Note& y) { return x.start < y.start; });
    a = replaceClip(*a, id, c, ids);

    CHECK(stepPlayOf(only(a, 0), 4).notes == 2);
    CHECK(stepPlayOf(only(a, 0), 4).chance == 100);
    CHECK(stepPlayOf(only(a, 0), 4).ratchet == 1);
    Clip d = withStepChance(only(a, 0), 4, 35);
    d = withStepRatchet(d, 4, 3);
    for (const Note& n : d.notes) {
        CHECK(n.chance == (n.start == 4 * kStep ? 35 : 100));
        CHECK(n.ratchet == (n.start == 4 * kStep ? 3 : 1));
    }
    CHECK(withStepRatchet(d, 4, 9).notes[1].ratchet == kMaxStepRatchet);
    CHECK(withStepChance(d, 4, -5).notes[1].chance == 0);
    // A step without notes has nothing to hold them.
    CHECK(equal(withStepChance(d, 7, 50), d));
    CHECK(stepPlayOf(d, 7).notes == 0);
    a = replaceClip(*a, id, d, ids);
    CHECK(usesStepPlay(only(a, 0)));

    // A note put on step 5 in the roll plays as the step does; one on an empty step as it came.
    Note added = makeNote(int32_t(4 * kStep + 30), kStep, 72);   // near enough: folded onto step 5
    Note alone = makeNote(int32_t(9 * kStep), kStep, 72);
    a = rewriteNotes(*a, 0, {}, {added, alone}, ids);
    NR_REQUIRE_VALID(a);
    for (const Note& n : only(a, 0).notes) {
        CAPTURE(n.start);
        CAPTURE(int(n.pitch));
        if (n.start == 4 * kStep) {
            CHECK(n.chance == 35);
            CHECK(n.ratchet == 3);
        } else {
            CHECK(n.chance == 100);
            CHECK(n.ratchet == 1);
        }
    }
    // Recording folds the same way.
    const Clip folded = foldIntoPattern(only(a, 0), {makeNote(int32_t(4 * kStep), kStep, 74)});
    for (const Note& n : folded.notes)
        if (n.pitch == 74) CHECK(n.chance == 35);
}

TEST_CASE("patterns II: recording folds onto steps of any length and count, in either record mode") {
    SeqIds ids;
    uint32_t id = 0;
    // Seven steps of eighth triplets (320 ticks), from bar 2, played three times.
    ArrangementPtr a = patternOf(ids, 7, kPPQ / 3, {0}, &id, kBar);
    a = setPatternRepeats(*a, id, 3, ids);
    NR_REQUIRE_VALID(a);
    const int64_t loop = 7 * (kPPQ / 3);
    for (bool overdub : {false, true}) {
        CAPTURE(overdub);
        std::vector<uint32_t> take;
        // In the third pass, a little after step 5 (4 * 320 + 100): it folds onto step 5. And one
        // just before the end of a pass: onto the next pass's first step, step 1.
        const std::vector<Note> played = {makeNote(int32_t(kBar + 2 * loop + 4 * 320 + 100), 200, 70),
                                          makeNote(int32_t(kBar + loop - 60), 200, 72)};
        const ArrangementPtr b = recordTake(*a, 0, 0, tapeLengthTicks(*a), played, take, ids, overdub);
        NR_REQUIRE_VALID(b);
        const Clip& c = only(b, 0);
        CHECK(c.id == id);
        CHECK(c.length == 3 * loop);   // a pattern is never cut, nor grown
        CHECK(notesOf(c) == "0+320@60 0+200@72 1280+200@70");
        CHECK(take.empty());
    }
}

TEST_CASE("patterns II: the dice are the same every time, differ from place to place, and keep the odds") {
    // The same place on the same track: the same roll.
    for (int64_t t = 0; t < 200000; t += 997) CHECK(stepRoll(3, t) == stepRoll(3, t));
    // Over many places, a chance of 30 plays about three times in ten, and tracks differ.
    int played = 0, differ = 0;
    const int n = 4000;
    for (int i = 0; i < n; ++i) {
        const int64_t at = int64_t(i) * kStep;
        if (stepRoll(0, at) < 30u) ++played;
        if (stepRoll(0, at) != stepRoll(1, at)) ++differ;
        CHECK(stepRoll(0, at) < 100u);
    }
    CHECK(played > n * 26 / 100);
    CHECK(played < n * 34 / 100);
    CHECK(differ > n * 9 / 10);
    // 0 never, 100 always.
    Note never = makeNote(0, kStep, 60);
    never.chance = 0;
    Note always = never;
    always.chance = 100;
    for (int64_t t = 0; t < 100000; t += 241) {
        CHECK_FALSE(patternNotePlays(never, 0, t));
        CHECK(patternNotePlays(always, 0, t));
    }
}

TEST_CASE("patterns II: a ratchet spreads across the step; the last repeat holds a tied note to its end") {
    int64_t on = 0, off = 0;
    // A note a step long, four times: four quarters of the step, each sounding through.
    for (int j = 0; j < 4; ++j) {
        ratchetSpan(240, 240, 4, j, &on, &off);
        CHECK(on == 60 * j);
        CHECK(off == 60 * (j + 1));
    }
    // A short note keeps its share: half a step long, twice: two quarters, each sounding half.
    ratchetSpan(240, 120, 2, 1, &on, &off);
    CHECK(on == 120);
    CHECK(off == 180);
    // Tied over two steps, three times: the third repeat holds to the note's end.
    ratchetSpan(240, 480, 3, 2, &on, &off);
    CHECK(on == 160);
    CHECK(off == 480);
    // Once is the note as it is.
    ratchetSpan(240, 97, 1, 0, &on, &off);
    CHECK(on == 0);
    CHECK(off == 97);
}

TEST_CASE("patterns II: written out, a pattern plays as it did: chance decided, ratchets as notes") {
    SeqIds ids;
    uint32_t id = 0;
    ArrangementPtr a = patternOf(ids, 16, kStep, {0, 2, 4, 6, 8, 10, 12, 14}, &id, 2 * kBar);
    Clip c = only(a, 0);
    for (int st : {0, 2, 4, 6, 8, 10, 12, 14}) c = withStepChance(c, st, 50);
    c = withStepRatchet(c, 6, 2);
    a = setPatternRepeats(*replaceClip(*a, id, c, ids), id, 4, ids);
    NR_REQUIRE_VALID(a);
    const Clip& pat = only(a, 0);

    // Each note of each pass that its dice let play, at its place; a ratcheted one twice.
    std::vector<Note> heard;
    REQUIRE(heardPatternNotes(pat, 0, heard));
    size_t want = 0;
    for (int pass = 0; pass < 4; ++pass)
        for (const Note& n : pat.notes)
            if (patternNotePlays(n, 0, pat.start + pass * kBar + n.start)) want += n.ratchet;
    CHECK(heard.size() == want);
    CHECK(heard.size() > 8u);    // some play...
    CHECK(heard.size() < 36u);   // ...and some do not
    for (const Note& n : heard) {
        CHECK(n.chance == 100);
        CHECK(n.ratchet == 1);
    }
    // Another track throws other dice.
    std::vector<Note> other;
    REQUIRE(heardPatternNotes(pat, 6, other));
    bool differs = other.size() != heard.size();
    for (size_t i = 0; i < other.size() && i < heard.size() && !differs; ++i) differs = other[i].start != heard[i].start;
    CHECK(differs);

    // Turned into notes, the clip holds what the pattern played.
    const ArrangementPtr b = unmakePattern(*a, id, ids);
    NR_REQUIRE_VALID(b);
    CHECK_FALSE(isPattern(only(b, 0)));
    CHECK(notesOf(only(b, 0)) == [&] {
        Clip h;
        h.notes = heard;
        return notesOf(h);
    }());
    CHECK(projectFormatFor(projectWith(b)) == 2);   // a written-out lock is still kNoLock in places
}

TEST_CASE("patterns II: a cut pattern plays its dice where it did, and joins back whole") {
    SeqIds ids;
    uint32_t id = 0;
    ArrangementPtr a = patternOf(ids, 16, kStep, {0, 3, 5, 8, 11, 13}, &id);
    Clip c = only(a, 0);
    for (int st : {0, 3, 5, 8, 11, 13}) c = withStepChance(c, st, 40);
    c = withStepRatchet(c, 5, 3);
    a = setPatternRepeats(*replaceClip(*a, id, c, ids), id, 4, ids);
    std::vector<Note> before;
    REQUIRE(heardPatternNotes(only(a, 0), 2, before));

    // Cut in the middle of a step (an empty one: a cut through a sounding note ends it, as tape
    // does): each piece rolls the dice where its notes fall on the tape, which is where they were.
    uint32_t right = 0;
    const ArrangementPtr cut = splitClip(*a, id, kBar + 9 * kStep + 70, ids, &right);
    NR_REQUIRE_VALID(cut);
    std::vector<Note> l, r;
    REQUIRE(heardPatternNotes(only(cut, 0, 0), 2, l));
    REQUIRE(heardPatternNotes(only(cut, 0, 1), 2, r));
    for (Note& n : r) n.start += int32_t(only(cut, 0, 0).length);
    l.insert(l.end(), r.begin(), r.end());
    std::vector<int64_t> a1, a2;
    for (const Note& n : before) a1.push_back(n.start);
    for (const Note& n : l) a2.push_back(n.start);
    CHECK(a1 == a2);
    // Joined, it is the pattern again.
    const ArrangementPtr back = joinClips(*cut, id, right);
    NR_REQUIRE_VALID(back);
    CHECK(isPattern(only(back, 0)));
    CHECK(equal(only(back, 0), only(a, 0)));
}

TEST_CASE("patterns II: a step and a run of steps copied: notes, chance, ratchet, and locks, at any step length") {
    SeqIds ids;
    uint32_t id = 0;
    ArrangementPtr a = patternOf(ids, 16, kStep, {0, 2, 9}, &id);
    Clip c = only(a, 0);
    c.notes.push_back(makeNote(1 * kStep + 60, kStep / 2, 50));   // step 2: a quarter of the way in
    std::stable_sort(c.notes.begin(), c.notes.end(), [](const Note& x, const Note& y) { return x.start < y.start; });
    c = withStepChance(c, 1, 25);
    c = withStepRatchet(c, 1, 2);
    c = withLock(c, 2, 1, 3, 0.75f);
    REQUIRE(lockRow(c, 0, 2) == "- 50 - - - - - - - - - - - - - -");

    // Steps 2 and 3, onto steps 10 and 11: what was on 10 (a note) goes.
    const CopiedSteps two = copySteps(c, 1, 2);
    CHECK(two.count == 2);
    CHECK(two.stepNotes.size() == 2u);
    CHECK(two.locks.size() == 2u);
    const Clip d = pasteSteps(c, 9, 2, two);
    CHECK(notesOf(d) == "0+240@60 300+120@50 480+240@62 2220+120@50 2400+240@62");
    CHECK(d.notes[3].chance == 25);
    CHECK(d.notes[3].ratchet == 2);
    CHECK(lockRow(d, 0, 2) == "- 50 - - - - - - - 50 - - - - - -");
    CHECK(lockRow(d, 1, 3) == "- - 75 - - - - - - - 75 - - - - -");

    // One step over a run of four: repeated; round the loop past the last step.
    const CopiedSteps one = copySteps(c, 0, 1);
    const Clip e = pasteSteps(c, 14, 4, one);
    CHECK(notesOf(e) == "0+240@60 240+240@60 480+240@62 2160+240@69 3360+240@60 3600+240@60");
    // Locks alone: the notes stay, the locks are the copy's (here none: step 2's lock goes).
    const CopiedSteps bare = copySteps(c, 5, 1, false);
    CHECK_FALSE(bare.notes);
    const Clip f = pasteSteps(c, 1, 1, bare);
    CHECK(notesOf(f) == notesOf(c));
    CHECK(lockRow(f, 0, 2) == "- - - - - - - - - - - - - - - -");
    // A slot left out keeps what it had and takes nothing.
    const Clip g = pasteSteps(c, 2, 1, copySteps(c, 1, 1, false), 1u);   // the instrument's locks only
    CHECK(lockRow(g, 0, 2) == "- 50 50 - - - - - - - - - - - - -");
    CHECK(lockRow(g, 1, 3) == "- - 75 - - - - - - - - - - - - -");

    // Into a pattern of eighth triplets: the same steps, each note its share of the new step.
    uint32_t tid = 0;
    const ArrangementPtr t = patternOf(ids, 12, kPPQ / 3, {}, &tid, 4 * kBar);
    const Clip h = pasteSteps(only(t, 0), 0, 2, two);
    CHECK(notesOf(h) == "80+160@50 320+320@62");
    // Nothing copied, nothing changes.
    CHECK(equal(pasteSteps(c, 0, 4, CopiedSteps()), c));
}

TEST_CASE("patterns II: a tape is written as format 3 only for a pattern step's chance or ratchet") {
    SeqIds ids;
    uint32_t id = 0;
    ArrangementPtr a = patternOf(ids, 12, kPPQ / 2, {0, 5}, &id);
    CHECK(projectFormatFor(projectWith(a)) == 2);
    Clip c = withStepChance(only(a, 0), 5, 60);
    const ArrangementPtr chancy = replaceClip(*a, id, c, ids);
    CHECK(projectFormatFor(projectWith(chancy)) == 3);
    const ArrangementPtr ratcheted = replaceClip(*a, id, withStepRatchet(only(a, 0), 0, 2), ids);
    CHECK(projectFormatFor(projectWith(ratcheted)) == 3);
    // An ordinary clip's note with a chance is played as it always was: no new format.
    Clip plain = makeClip(77, 4 * kBar, kBar);
    Note n = makeNote(0, kStep, 60);
    n.chance = 50;
    plain.notes.push_back(n);
    const ArrangementPtr p = insertClip(*emptyArrangement(), 1, plain, ids);
    CHECK(projectFormatFor(projectWith(p)) == 1);

    // Saved and read back, the chance, the ratchet, the count, and the step length come back.
    Project out;
    std::string error;
    REQUIRE(projectFromJson(projectToJson(projectWith(chancy)), &out, &error));
    const Clip& back = *out.arrangement->tracks[0]->clips[0];
    CHECK(back.steps == 12);
    CHECK(patternStep(back) == kPPQ / 2);
    CHECK(stepPlayOf(back, 5).chance == 60);
    CHECK(equal(back, only(chancy, 0)));
}
