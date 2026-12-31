// SPDX-License-Identifier: GPL-3.0-or-later
// The sequencer toys (model/toy.h, model/toy_clip.h): the note function above all.
#include <algorithm>
#include <cstdio>
#include <set>

#include "helpers.h"
#include "model/automation.h"
#include "model/chord_play.h"
#include "model/compare.h"
#include "model/document.h"
#include "model/music.h"
#include "model/project_io.h"
#include "model/tape_edit.h"
#include "model/toy_clip.h"

using namespace nr;
using namespace nrtest;

namespace {

constexpr int32_t kBar = 4 * kPPQ;
const ToyKind kKinds[kToyKinds] = {ToyKind::Ring, ToyKind::Buoys, ToyKind::Pool};

Clip toyClip(ToyKind kind, int64_t start, int64_t length, int32_t pass, uint32_t seed = 7, bool vary = false) {
    Clip c = makeClip(1, start, length);
    c.loopLength = pass;
    Toy t = newToy(kind, seed);
    t.vary = vary;
    c.toy = std::make_shared<const Toy>(t);
    return c;
}

Clip withValue(Clip c, int index, int value) {
    c.toy = std::make_shared<const Toy>(withToyValue(*c.toy, index, value));
    return c;
}

std::vector<Note> notesOf(const Clip& c, const Arrangement& a, bool pads = false) {
    std::vector<Note> out;
    toyNotes(c, a, pads, out);
    return out;
}

bool sameNotes(const std::vector<Note>& a, const std::vector<Note>& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i)
        if (!equal(a[i], b[i])) return false;
    return true;
}

// The notes of [from, to) of a clip, moved back to 0.
std::vector<Note> part(const std::vector<Note>& notes, int64_t from, int64_t to) {
    std::vector<Note> out;
    for (Note n : notes) {
        if (n.start < from || n.start >= to) continue;
        n.length = int32_t(std::min<int64_t>(n.length, to - n.start));
        n.start = int32_t(n.start - from);
        out.push_back(n);
    }
    return out;
}

uint64_t checksum(const std::vector<Note>& notes) {
    uint64_t h = 1469598103934665603ull;
    auto add = [&h](int64_t v) {
        for (int i = 0; i < 8; ++i) {
            h ^= uint64_t(v >> (8 * i)) & 0xFFu;
            h *= 1099511628211ull;
        }
    };
    for (const Note& n : notes) {
        add(n.start);
        add(n.length);
        add(n.pitch);
        add(n.velocity);
    }
    return h;
}

ArrangementPtr withChords(const Arrangement& a) {
    // One bar each: C, F, G7, then nothing.
    ChordEvent e;
    e.length = kBar;
    ArrangementPtr out = insertChordEvent(a, e);
    e.start = kBar;
    e.chord.degree = 3;
    out = insertChordEvent(*out, e);
    e.start = 2 * kBar;
    e.chord.degree = 4;
    e.chord.extensions = kExt7;
    return insertChordEvent(*out, e);
}

}  // namespace

TEST_CASE("toys: the same toy makes the same notes, on every machine") {
    const ArrangementPtr a = withChords(*emptyArrangement());
    // Worked out on the desktop: a build whose sums differ anywhere fails here.
    const uint64_t kWant[kToyKinds][2] = {{0x47a7c778f7a2f452ull, 0xfd6867e392b63128ull},
                                            {0xcc59034bc7c01c17ull, 0x2944028f297d62e3ull},
                                            {0xa787faa3bc3362c4ull, 0x2da7068c881ec28dull}};
    for (int k = 0; k < kToyKinds; ++k) {
        for (int pads = 0; pads < 2; ++pads) {
            const Clip c = toyClip(kKinds[k], 0, 8 * kBar, 2 * kBar, 7, true);
            const std::vector<Note> notes = notesOf(c, *a, pads != 0);
            CHECK(sameNotes(notes, notesOf(c, *a, pads != 0)));
            const uint64_t got = checksum(notes);
            char buf[96];
            std::snprintf(buf, sizeof buf, "%s %d: 0x%08x%08xull, %d notes", toyKindId(kKinds[k]), pads, unsigned(got >> 32),
                          unsigned(got & 0xFFFFFFFFu), int(notes.size()));
            INFO(std::string(buf));
            CHECK(got == kWant[k][pads]);
        }
    }
}

TEST_CASE("toys: every note is inside the clip, in order, and none is there twice") {
    const ArrangementPtr a = withChords(*emptyArrangement());
    for (ToyKind kind : kKinds) {
        for (bool pads : {false, true}) {
            for (uint32_t seed = 0; seed < 24; ++seed) {
                Clip c = toyClip(kind, 1234, 3 * kBar + 777, kBar + 123, seed, seed % 2 == 0);
                Toy t = *c.toy;
                t.offset = int32_t(seed * 331) % c.loopLength;
                c.toy = std::make_shared<const Toy>(t);
                const std::vector<Note> notes = notesOf(c, *a, pads);
                CHECK(notes.size() > 8);
                std::set<std::pair<int, int>> seen;
                int32_t last = 0;
                for (const Note& n : notes) {
                    REQUIRE(n.start >= last);
                    last = n.start;
                    REQUIRE(int64_t(n.start) + n.length <= c.length);
                    REQUIRE(n.length > 0);
                    REQUIRE(n.velocity >= 1);
                    REQUIRE(n.velocity <= 127);
                    REQUIRE(n.pitch <= 127);
                    if (pads) REQUIRE((n.pitch >= 36 && n.pitch < 52));
                    REQUIRE(seen.insert({n.start, n.pitch}).second);
                }
            }
        }
    }
}

TEST_CASE("toys: passes are alike without vary, and each its own with it") {
    const ArrangementPtr a = emptyArrangement();
    for (ToyKind kind : kKinds) {
        const std::vector<Note> flat = notesOf(toyClip(kind, 0, 4 * kBar, kBar), *a);
        for (int p = 1; p < 4; ++p) CHECK(sameNotes(part(flat, 0, kBar), part(flat, p * kBar, (p + 1) * kBar)));

        const std::vector<Note> varied = notesOf(toyClip(kind, 0, 4 * kBar, kBar, 7, true), *a);
        int alike = 0;
        for (int p = 1; p < 4; ++p) alike += sameNotes(part(varied, 0, kBar), part(varied, p * kBar, (p + 1) * kBar)) ? 1 : 0;
        CHECK(alike == 0);

        // A varied pass belongs to its place on the tape: the same clip further on plays others,
        // and one that starts a pass later plays the same from there.
        const std::vector<Note> later = notesOf(toyClip(kind, kBar, 3 * kBar, kBar, 7, true), *a);
        CHECK(sameNotes(later, part(varied, kBar, 4 * kBar)));
        // Without vary the place does not matter.
        CHECK(sameNotes(notesOf(toyClip(kind, 5 * kBar, 4 * kBar, kBar), *a), flat));
    }
}

TEST_CASE("toys: a re-roll changes the notes, unless there is nothing for it to act on") {
    const ArrangementPtr a = emptyArrangement();
    for (ToyKind kind : kKinds) {
        Clip c = toyClip(kind, 0, 2 * kBar, 2 * kBar);
        std::vector<std::vector<Note>> rolls = {notesOf(c, *a)};
        for (int i = 0; i < 6; ++i) {
            c.toy = std::make_shared<const Toy>(rerolled(*c.toy));
            rolls.push_back(notesOf(c, *a));
        }
        for (size_t i = 0; i < rolls.size(); ++i)
            for (size_t k = i + 1; k < rolls.size(); ++k) CHECK_FALSE(sameNotes(rolls[i], rolls[k]));
        CHECK(rollMatters(*c.toy));
    }
    for (ToyKind kind : {ToyKind::Ring, ToyKind::Buoys}) {
        Clip c = withValue(toyClip(kind, 0, 4 * kBar, 2 * kBar, 7, true), kToyStray, 0);
        CHECK_FALSE(rollMatters(*c.toy));
        const std::vector<Note> before = notesOf(c, *a);
        c.toy = std::make_shared<const Toy>(rerolled(*c.toy));
        CHECK(sameNotes(before, notesOf(c, *a)));
        CHECK(sameNotes(part(before, 0, 2 * kBar), part(before, 2 * kBar, 4 * kBar)));
    }
}

TEST_CASE("toys: a ring spreads its hits as evenly as they go") {
    Toy t = newToy(ToyKind::Ring, 1);
    auto shape = [&t](int steps, int hits, int turn) {
        t = withToyValue(t, kRingSteps, steps);
        t = withToyValue(t, kRingHits, hits);
        t = withToyValue(t, kRingTurn, turn);
        std::string s;
        for (int i = 0; i < steps; ++i) s += ringHit(t, 0, i) ? 'x' : '.';
        return s;
    };
    CHECK(shape(8, 3, 0) == "x..x..x.");
    CHECK(shape(16, 4, 0) == "x...x...x...x...");
    CHECK(shape(16, 2, 4) == "....x.......x...");
    CHECK(shape(8, 5, 0) == "x.x.xx.x");
    CHECK(shape(5, 5, 2) == "xxxxx");
    CHECK(shape(4, 9, 0) == "xxxx");   // more hits than steps: all of them
    CHECK(shape(7, 0, 0) == ".......");
    for (int steps = 1; steps <= 32; ++steps) {
        for (int hits = 0; hits <= steps; ++hits) {
            const std::string s = shape(steps, hits, steps / 3);
            CHECK(std::count(s.begin(), s.end(), 'x') == hits);
            // The gaps between hits differ by one step at the most.
            int least = 99, most = 0, first = -1, prev = -1;
            for (int i = 0; i < steps; ++i) {
                if (s[size_t(i)] != 'x') continue;
                if (first < 0) first = i;
                if (prev >= 0) {
                    least = std::min(least, i - prev);
                    most = std::max(most, i - prev);
                }
                prev = i;
            }
            if (hits > 1) {
                least = std::min(least, first + steps - prev);
                most = std::max(most, first + steps - prev);
                CHECK(most - least <= 1);
            }
        }
    }
}

TEST_CASE("toys: buoys ring on a grid of simple fractions, and together at the start with no stray") {
    const ArrangementPtr held = emptyArrangement();   // kept: a reference into a temporary would dangle
    const Arrangement& a = *held;
    for (int period = 0; period < kBuoyPeriodChoices; ++period) {
        Clip c = withValue(toyClip(ToyKind::Buoys, 0, 8 * kBar, 8 * kBar), kBuoyPeriod, period);
        for (const Note& n : notesOf(c, a)) REQUIRE(n.start % (kBuoyPeriods[period] / 4) == 0);
        c = withValue(c, kToyStray, 0);
        std::vector<ToyHit> hits;
        toyPass(*c.toy, 8 * kBar, passRoll(*c.toy, 0), hits);
        const long together = std::count_if(hits.begin(), hits.end(), [](const ToyHit& h) { return h.tick == 0; });
        CHECK(together == c.toy->v[kBuoyCount]);
    }
    // A higher swell rings harder.
    auto loud = [&a](int swell) {
        long sum = 0;
        const std::vector<Note> notes = notesOf(withValue(toyClip(ToyKind::Buoys, 0, 4 * kBar, 4 * kBar), kBuoySwell, swell), a);
        for (const Note& n : notes) sum += n.velocity;
        return sum / long(notes.size());
    };
    CHECK(loud(0) < loud(50));
    CHECK(loud(50) < loud(100));
}

TEST_CASE("toys: pebbles stay in the pool, never flood a wall, and never fall silent") {
    std::vector<ToyHit> hits;
    PebbleTrace trace;
    int washed = 0;
    double most = 0.0, least = 99.0;
    for (int gravity : {0, 1, 35, 100}) {
        for (int spin : {-100, 0, 25, 100}) {
            for (int bounce : {0, 75, 100}) {
                for (int walls : {3, 8}) {
                    for (uint32_t seed = 0; seed < 6; ++seed) {
                        Toy t = newToy(ToyKind::Pool, seed);
                        t = withToyValue(t, kPoolGravity, gravity);
                        t = withToyValue(t, kPoolSpin, spin);
                        t = withToyValue(t, kPoolBounce, bounce);
                        t = withToyValue(t, kPoolWalls, walls);
                        t = withToyValue(t, kPoolPebbles, 1 + int(seed));
                        t = withToyValue(t, kPoolSnap, 0);
                        const int32_t pass = 16 * kBar;
                        const uint32_t roll = passRoll(t, 0);
                        toyPass(t, pass, roll, hits);
                        pebbleTrace(t, pass, roll, trace);
                        washed += int(trace.waves.size());
                        REQUIRE(trace.pebbles == 1 + int(seed));
                        REQUIRE(trace.steps() == pass / kPoolStep);
                        for (size_t i = 0; i < trace.xy.size(); i += 2) {
                            const int64_t x = trace.xy[i], y = trace.xy[i + 1];
                            REQUIRE(x * x + y * y <= int64_t(kPoolRadius + 2) * (kPoolRadius + 2));
                        }
                        // No wall twice within a sixteenth, and no more than a few a beat in all.
                        int32_t last[kToyThings];
                        for (int32_t& l : last) l = -1000;
                        int32_t before = 0;
                        for (const ToyHit& h : hits) {
                            REQUIRE(h.thing < walls);
                            REQUIRE(h.tick - last[h.thing] >= 240);
                            last[h.thing] = h.tick;
                            // At rest for two beats, a wave comes; its pebble is at a wall soon after.
                            CHECK_MESSAGE(h.tick - before <= 7 * kPPQ, "gravity " << gravity << " spin " << spin << " bounce " << bounce << " seed " << seed);
                            before = h.tick;
                        }
                        CHECK(pass - before <= 7 * kPPQ);
                        const double each = double(hits.size()) / 64.0 / double(1 + seed);   // a pebble a beat
                        most = std::max(most, each);
                        least = std::min(least, each);
                    }
                }
            }
        }
    }
    CHECK(washed > 0);
    MESSAGE("notes a pebble a beat: " << least << " to " << most << "; waves " << washed);
    CHECK(most < 3.0);
    CHECK(least > 0.2);
}

TEST_CASE("toys: a synth track plays the chord lane, and the scale where there is no chord") {
    const ArrangementPtr a = withChords(*emptyArrangement());
    const Toy t = newToy(ToyKind::Ring, 1);
    int chord[kMaxChordNotes];
    for (int bar = 0; bar < 3; ++bar) {
        const int n = chordNotes(a->chords[size_t(bar)].chord, 0, 0, chord);
        for (int v = 0; v < 2 * n; ++v) CHECK(toyVoiceNote(t, *a, bar * kBar + 100, v) == chord[v % n] + 12 * (v / n));
    }
    // The base is the octave the chord is played in.
    Toy low = t;
    low.base = 36;
    CHECK(toyVoiceNote(low, *a, 0, 0) == toyVoiceNote(t, *a, 0, 0) - 24);
    // No chord in the fourth bar: thirds up the scale from the base, C E G B D.
    const int kUp[5] = {60, 64, 67, 71, 74};
    for (int v = 0; v < 5; ++v) CHECK(toyVoiceNote(t, *a, 3 * kBar, v) == kUp[v]);
    const ArrangementPtr minor = setKey(*emptyArrangement(), 9, kScaleMinorPentatonic);
    for (int v = 0; v < 16; ++v) CHECK(inScale(toyVoiceNote(t, *minor, 0, v), 9, kScaleMinorPentatonic));

    // Each note takes the chord sounding where it starts.
    for (ToyKind kind : kKinds) {
        const std::vector<Note> notes = notesOf(toyClip(kind, 0, 3 * kBar, kBar), *a);
        for (const Note& n : notes) {
            const int m = chordNotes(a->chords[size_t(n.start / kBar)].chord, 0, 0, chord);
            bool in = false;
            for (int i = 0; i < m; ++i) in = in || (n.pitch - chord[i]) % 12 == 0;
            CHECK(in);
        }
        // On a drum track the lane changes nothing.
        CHECK(sameNotes(notesOf(toyClip(kind, 0, 3 * kBar, kBar), *a, true), notesOf(toyClip(kind, 0, 3 * kBar, kBar), *emptyArrangement(), true)));
    }
}

TEST_CASE("toys: a cut toy goes on playing what it played, and joins again") {
    const ArrangementPtr empty = emptyArrangement();
    SeqIds ids;
    for (ToyKind kind : kKinds) {
        for (bool vary : {false, true}) {
            Clip whole = toyClip(kind, kBar, 4 * kBar, kBar, 3, vary);
            AutoLane move = newCurve(0, 3, false, "nami.tide");
            move.points = {{0, 0.1f}, {kPPQ, 0.9f}, {kBar, 0.4f}};
            for (int lanes = 0; lanes < 2; ++lanes) {
                if (lanes) whole.lanes.push_back(move);
                const ArrangementPtr a = insertClip(*empty, 2, whole, ids);
                NR_REQUIRE_VALID(a);
                const std::vector<Note> all = notesOf(*a->tracks[2]->clips[0], *a);
                for (int64_t at : {2 * int64_t(kBar), 2 * int64_t(kBar) + 700, 3 * int64_t(kBar) + 240}) {
                    const ArrangementPtr cut = splitClip(*a, 1, at, ids);
                    NR_REQUIRE_VALID(cut);
                    REQUIRE(cut->tracks[2]->clips.size() == 2);
                    const Clip &l = *cut->tracks[2]->clips[0], &r = *cut->tracks[2]->clips[1];
                    CHECK(sameNotes(notesOf(l, *cut), part(all, 0, at - kBar)));
                    CHECK(sameNotes(notesOf(r, *cut), part(all, at - kBar, 4 * kBar)));
                    const ArrangementPtr back = joinClips(*cut, l.id, r.id);
                    REQUIRE(back->tracks[2]->clips.size() == 1);
                    CHECK(equal(*back->tracks[2]->clips[0], *a->tracks[2]->clips[0]));
                }
                // Pulled out to the left again, it plays the passes that were there.
                const ArrangementPtr shorter = resizeClip(*a, 1, 2 * kBar + 500, 2 * kBar, ids);
                const ArrangementPtr longer = resizeClip(*shorter, 1, kBar, 4 * kBar, ids);
                CHECK(sameNotes(notesOf(*longer->tracks[2]->clips[0], *longer), all));
            }
        }
    }
    // Two toys that are not one, and a toy beside notes, stay two.
    ArrangementPtr a = insertClip(*empty, 0, toyClip(ToyKind::Ring, 0, kBar, kBar, 1), ids);
    a = insertClip(*a, 0, toyClip(ToyKind::Ring, kBar, kBar, kBar, 2), ids);
    a = insertClip(*a, 0, makeClip(0, 2 * kBar, kBar), ids);
    JoinCount n;
    CHECK(identical(*joinInRange(*a, 0, rangeFromTicks(*a, 0, 4 * kBar), kRangeClips, &n), *a));
    CHECK(n.joined == 0);
}

TEST_CASE("toys: turned into notes they play the same, moves and all") {
    SeqIds ids;
    const ArrangementPtr base = withChords(*emptyArrangement());
    for (ToyKind kind : kKinds) {
        for (bool pads : {false, true}) {
            Clip c = toyClip(kind, 300, 3 * kBar + 500, kBar, 9, true);
            AutoLane move = newCurve(1, 2, false, "nami.cove");
            move.points = {{0, 0.1f}, {kPPQ, 0.9f}, {kBar, 0.4f}};
            c.lanes.push_back(move);
            const ArrangementPtr a = insertClip(*base, 4, c, ids);
            const ArrangementPtr b = toyToNotes(*a, 1, pads, ids);
            NR_REQUIRE_VALID(b);
            const Clip& toy = *a->tracks[4]->clips[0];
            const Clip& plain = *b->tracks[4]->clips[0];
            CHECK_FALSE(isToy(plain));
            CHECK(plain.id == toy.id);
            CHECK(plain.start == toy.start);
            CHECK(plain.length == toy.length);
            CHECK(plain.loopLength == 0);
            CHECK(sameNotes(plain.notes, notesOf(toy, *a, pads)));
            CHECK(equal(plain, playedToy(toy, *a, pads)));   // what the snapshot plays, field for field
            REQUIRE(plain.lanes.size() == 1);
            for (int64_t t = 0; t < toy.length; t += 97)
                REQUIRE(laneValueAt(plain.lanes[0], t) == doctest::Approx(laneValueAt(move, t % kBar)));
            CHECK(identical(*toyToNotes(*b, 1, pads, ids), *b));
        }
    }
}

TEST_CASE("toys: laying one down, its pass, and its length") {
    SeqIds ids;
    ArrangementPtr a = insertClip(*emptyArrangement(), 0, makeClip(0, 6 * kBar, kBar), ids);
    uint32_t id = 0;
    a = addToy(*a, 0, 4 * kBar, newToy(ToyKind::Pool, 5), 2 * kBar, 4 * kBar, ids, &id);
    NR_REQUIRE_VALID(a);
    REQUIRE(id != 0);
    CHECK(clipById(*a, id).clip->length == 2 * kBar);   // as far as the next clip
    CHECK(toyPassTicks(*clipById(*a, id).clip) == 2 * kBar);
    uint32_t none = 1;
    CHECK(identical(*addToy(*a, 0, 4 * kBar + 5, newToy(ToyKind::Ring, 5), kBar, kBar, ids, &none), *a));
    CHECK(none == 0);
    CHECK(identical(*addToy(*a, 0, 6 * kBar - 100, newToy(ToyKind::Ring, 5), kBar, kBar, ids, &none), *a));

    a = setToyPass(*a, id, kBar, ids);
    CHECK(toyPassTicks(*clipById(*a, id).clip) == kBar);
    CHECK(clipById(*a, id).clip->length == 2 * kBar);
    a = setToyLength(*a, id, 9 * kBar, ids);
    CHECK(clipById(*a, id).clip->length == 2 * kBar);   // no room to grow
    a = setToyLength(*a, id, kBar, ids);
    CHECK(clipById(*a, id).clip->length == kBar);
    CHECK(identical(*setToy(*a, id, *clipById(*a, id).clip->toy, ids), *a));
    CHECK_FALSE(identical(*rerollToy(*a, id, ids), *a));

    const std::vector<int32_t> choices = toyPassChoices(*a);
    CHECK(std::is_sorted(choices.begin(), choices.end()));
    CHECK(std::find(choices.begin(), choices.end(), 2 * kBar) != choices.end());
}

TEST_CASE("toys: notes never go into one; recording cuts it, and overdub turns it into notes") {
    SeqIds ids;
    const ArrangementPtr a = insertClip(*emptyArrangement(), 0, toyClip(ToyKind::Ring, 0, 4 * kBar, kBar), ids);
    CHECK(identical(*rewriteNotes(*a, 0, {}, {makeNote(100, 200, 60)}, ids), *a));
    // Beside a toy, a note gets a clip of its own.
    const ArrangementPtr beside = rewriteNotes(*a, 0, {}, {makeNote(4 * kBar + 10, 200, 60)}, ids);
    CHECK(beside->tracks[0]->clips.size() == 2);
    CHECK(equal(*beside->tracks[0]->clips[0], *a->tracks[0]->clips[0]));

    const std::vector<Note> all = notesOf(*a->tracks[0]->clips[0], *a);
    std::vector<uint32_t> take;
    const std::vector<Note> played = {makeNote(kBar + 7, 200, 61)};
    const ArrangementPtr cut = recordTake(*a, 0, 0, 100 * kBar, played, take, ids, false);
    NR_REQUIRE_VALID(cut);
    REQUIRE(cut->tracks[0]->clips.size() == 3);
    CHECK(isToy(*cut->tracks[0]->clips[0]));
    CHECK(cut->tracks[0]->clips[1]->notes.size() == 1);
    CHECK(sameNotes(notesOf(*cut->tracks[0]->clips[2], *cut), part(all, 2 * kBar, 4 * kBar)));

    take.clear();
    const ArrangementPtr turned = toysUnderToNotes(*a, 0, played, 0, 100 * kBar, false, ids);
    const ArrangementPtr over = recordTake(*turned, 0, 0, 100 * kBar, played, take, ids, true);
    REQUIRE(over->tracks[0]->clips.size() == 1);
    CHECK(over->tracks[0]->clips[0]->notes.size() == all.size() + 1);
    // A note elsewhere leaves the toy alone.
    CHECK(identical(*toysUnderToNotes(*a, 0, {makeNote(5 * kBar, 10, 60)}, 0, 100 * kBar, false, ids), *a));
}

TEST_CASE("toys: a tape that holds one is format 5 and comes back the same") {
    SeqIds ids;
    for (ToyKind kind : kKinds) {
        Project p;
        p.arrangement = insertClip(*emptyArrangement(), 3, makeClip(0, 0, kBar), ids);
        CHECK(projectFormatFor(p) == 1);
        Clip c = toyClip(kind, kBar, 4 * kBar, kBar, 4000000000u, true);
        Toy t = withToyValue(*c.toy, kToyGate, 1);
        t.base = 41;
        t.offset = 77;
        c.toy = std::make_shared<const Toy>(t);
        p.arrangement = insertClip(*p.arrangement, 3, c, ids);
        CHECK(projectFormatFor(p) == 5);
        const std::string text = projectToJson(p);
        Project q;
        std::string error;
        REQUIRE_MESSAGE(projectFromJson(text, &q, &error), error);
        CHECK(equal(*q.arrangement, *p.arrangement));
        // Turned into notes, the tape is an ordinary one again.
        p.arrangement = toyToNotes(*p.arrangement, 1, false, ids);
        CHECK(projectFormatFor(p) == 1);
    }
}

TEST_CASE("toys: a damaged toy loads as far as it can be read") {
    Project q;
    auto load = [&q](const std::string& clip) {
        return projectFromJson("{\"format\":5,\"arrangement\":{\"tracks\":[{\"clips\":[" + clip + "]}]}}", &q);
    };
    REQUIRE(load("{\"id\":1,\"start\":0,\"length\":3840,\"loopLength\":1920,\"toy\":{\"kind\":\"ring\",\"seed\":-4,"
                 "\"base\":900,\"offset\":99999,\"values\":{\"steps1\":0,\"hits1\":\"x\",\"scatter\":1e30}}}"));
    REQUIRE(q.arrangement->tracks[0]->clips.size() == 1);
    const Clip& c = *q.arrangement->tracks[0]->clips[0];
    REQUIRE(isToy(c));
    CHECK(c.toy->base == 127);
    CHECK(c.toy->offset < 1920);
    CHECK(c.toy->v[kRingSteps] == 1);
    CHECK(c.toy->v[kRingHits] == 4);
    CHECK(c.toy->v[kToyStray] == 100);
    CHECK(equal(tidyToy(*c.toy), *c.toy));
    // A toy this build does not know is an empty clip.
    REQUIRE(load("{\"id\":1,\"start\":0,\"length\":3840,\"loopLength\":1920,\"toy\":{\"kind\":\"kelp\"}}"));
    CHECK_FALSE(isToy(*q.arrangement->tracks[0]->clips[0]));
    REQUIRE(load("{\"id\":1,\"start\":0,\"length\":3840,\"toy\":{\"kind\":\"ring\"}}"));   // no pass
    CHECK_FALSE(isToy(*q.arrangement->tracks[0]->clips[0]));
}

TEST_CASE("toys: the fixed-point sine") {
    CHECK(sin15(0) == 0);
    CHECK(sin15(16384) == 32767);
    CHECK(sin15(32768) == 0);
    CHECK(sin15(49152) == -32767);
    CHECK(cos15(0) == 32767);
    for (uint32_t p = 0; p < 65536; p += 13) {
        CHECK(sin15(p) == -sin15(p + 32768));
        const int64_t s = sin15(p), c = cos15(p);
        const int64_t one = s * s + c * c;
        REQUIRE(one > int64_t(32700) * 32700);
        REQUIRE(one < int64_t(32780) * 32780);
    }
}

TEST_CASE("toys: the octave a lane chord was played in does not move a toy") {
    // The lane is harmony: a chord recorded from a track an octave up plays where the toy's base puts it.
    const ArrangementPtr a = withChords(*emptyArrangement());
    auto high = std::make_shared<Arrangement>(*a);
    for (ChordEvent& e : high->chords) e.chord.octave = 2;
    for (ToyKind kind : kKinds)
        CHECK(sameNotes(notesOf(toyClip(kind, 0, 3 * kBar, kBar), *a), notesOf(toyClip(kind, 0, 3 * kBar, kBar), *high)));
}
