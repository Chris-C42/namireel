// SPDX-License-Identifier: GPL-3.0-or-later
// Seeded random editing. Three tests:
//   1. wild inputs (bad tracks, positions off the tape, absurd sizes): every result is valid,
//      and lanes an edit did not touch are shared with the input;
//   2. regions against a frame-by-frame model of what the tape should play;
//   3. clips against a model of where every note should be.
// The models are written out plainly here and know nothing of how edit.cpp works.
#include <algorithm>
#include <cmath>
#include <limits>
#include <random>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "doctest.h"

#include "helpers.h"
#include "model/compare.h"
#include "model/edit.h"

using namespace nr;
using namespace nrtest;

namespace {

struct Rng {
    std::mt19937 gen;
    explicit Rng(uint32_t seed) : gen(seed) {}
    int64_t range(int64_t lo, int64_t hi) {   // inclusive
        if (hi <= lo) return lo;
        return std::uniform_int_distribution<int64_t>(lo, hi)(gen);
    }
    bool chance(int percent) { return range(1, 100) <= percent; }
};

struct ItemRef {
    uint32_t id = 0;
    int track = -1;
};

std::vector<ItemRef> allClips(const Arrangement& a) {
    std::vector<ItemRef> out;
    for (int t = 0; t < kTracks; ++t) {
        for (const auto& c : a.tracks[size_t(t)]->clips) out.push_back({c->id, t});
    }
    return out;
}

std::vector<ItemRef> allRegions(const Arrangement& a) {
    std::vector<ItemRef> out;
    for (int t = 0; t < kTracks; ++t) {
        for (const Region& r : a.tracks[size_t(t)]->regions) out.push_back({r.id, t});
    }
    return out;
}

// One of the items, or now and then an id picked blindly. A blind id usually names nothing,
// but when it happens to exist the track it is on is reported, so the caller knows which
// lane the edit may change.
ItemRef pickFrom(Rng& rng, const std::vector<ItemRef>& items) {
    if (items.empty() || rng.chance(4)) {
        ItemRef blind;
        blind.id = uint32_t(rng.range(0, 5000));
        for (const ItemRef& item : items) {
            if (item.id == blind.id) blind.track = item.track;
        }
        return blind;
    }
    return items[size_t(rng.range(0, int64_t(items.size()) - 1))];
}

}  // namespace

// ---------------------------------------------------------------------------------------
// 1. Wild inputs
// ---------------------------------------------------------------------------------------

namespace {

struct Wild {
    Rng rng;
    SeqIds ids;
    ArrangementPtr arr = emptyArrangement();
    explicit Wild(uint32_t seed) : rng(seed) {}

    int track() { return rng.chance(3) ? int(rng.range(-2, kTracks + 1)) : int(rng.range(0, kTracks - 1)); }

    int64_t tick() {
        const int64_t tape = tapeLengthTicks(*arr);
        const int kind = int(rng.range(0, 99));
        if (kind < 80) return rng.range(0, 20000);
        if (kind < 88) return tape - rng.range(-500, 3000);
        if (kind < 94) return rng.range(-3000, 0);
        if (kind < 97) return rng.range(0, tape);
        if (kind < 98) return std::numeric_limits<int64_t>::max();
        if (kind < 99) return std::numeric_limits<int64_t>::min();
        return std::numeric_limits<int64_t>::max() / 2;
    }
    int64_t frame() {
        const int kind = int(rng.range(0, 99));
        if (kind < 80) return rng.range(0, 500000);
        if (kind < 88) return kTapeFrames - rng.range(-5000, 80000);
        if (kind < 94) return rng.range(-80000, 0);
        if (kind < 97) return rng.range(0, kTapeFrames);
        if (kind < 98) return std::numeric_limits<int64_t>::max();
        if (kind < 99) return std::numeric_limits<int64_t>::min();
        return std::numeric_limits<int64_t>::min() / 2;
    }
    int64_t length(int64_t typical) {
        const int kind = int(rng.range(0, 99));
        if (kind < 85) return rng.range(1, typical);
        if (kind < 90) return rng.range(-5, 0);
        if (kind < 97) return rng.range(1, typical * 50);
        if (kind < 99) return std::numeric_limits<int64_t>::max();
        return std::numeric_limits<int64_t>::min();
    }

    Note note(int64_t clipLength) {
        Note n;
        n.start = int32_t(rng.range(-20, clipLength > 99000 ? 100000 : clipLength + 20));
        n.length = int32_t(rng.range(-5, 2000));
        n.pitch = uint8_t(rng.range(0, 255));
        n.velocity = uint8_t(rng.range(0, 255));
        n.chance = uint8_t(rng.range(0, 255));
        n.ratchet = uint8_t(rng.range(0, 8));
        n.micro = int16_t(rng.range(-100, 100));
        n.glide = rng.chance(10);
        return n;
    }

    Clip clip() {
        Clip c;
        const int idKind = int(rng.range(0, 9));
        if (idKind < 5) c.id = 0;
        else if (idKind < 8) c.id = ids.newId();
        else c.id = pickFrom(rng, allClips(*arr)).id;   // an id already in use
        c.start = tick();
        c.length = length(4000);
        c.loopLength = rng.chance(25) ? int32_t(rng.range(-10, 2000)) : 0;
        c.drum = rng.chance(20);
        if (rng.chance(20)) c.follow = FollowMode::Root;
        const int count = int(rng.range(0, 12));
        for (int i = 0; i < count; ++i) c.notes.push_back(note(c.length));
        if (rng.chance(30)) {
            AutoLane lane;
            lane.slot = uint8_t(rng.range(0, 6));
            lane.param = uint8_t(rng.range(0, 40));
            const int points = int(rng.range(0, 6));
            for (int i = 0; i < points; ++i) {
                AutoPoint p;
                p.tick = int32_t(rng.range(-50, 5000));
                p.value = rng.chance(5) ? std::numeric_limits<float>::quiet_NaN() : float(rng.range(-200, 1200)) / 1000.f;
                lane.points.push_back(p);
            }
            lane.curve = rng.chance(50);
            lane.hold = lane.curve && rng.chance(30);
            if (lane.curve && rng.chance(50)) lane.module = rng.chance(50) ? "nami.tide" : "nami.beacon";
            c.lanes.push_back(lane);
        }
        return c;
    }

    Region region() {
        Region r;
        const int idKind = int(rng.range(0, 9));
        if (idKind < 5) r.id = 0;
        else if (idKind < 8) r.id = ids.newId();
        else r.id = pickFrom(rng, allRegions(*arr)).id;
        r.take = TakeId(rng.range(0, 6));
        r.start = frame();
        r.length = length(100000);
        r.offset = rng.chance(10) ? rng.range(-50000, 0) : rng.range(0, 200000);
        r.reversed = rng.chance(30);
        r.gain = rng.chance(5) ? std::numeric_limits<float>::quiet_NaN() : float(rng.range(-100, 600)) / 100.f;
        return r;
    }

    // Arguments that each draw from the generator are drawn into locals first, here and
    // below: the order in which a compiler evaluates call arguments is not fixed, and a
    // failing seed must replay the same way everywhere.
    TapeRange range() {
        if (rng.chance(50)) {
            const int64_t a = tick();
            const int64_t b = tick();
            return rangeFromTicks(*arr, a, b);
        }
        if (rng.chance(80)) {
            const int64_t a = frame();
            const int64_t b = frame();
            return rangeFromFrames(*arr, a, b);
        }
        TapeRange raw;   // not built by either helper: may be backwards or off the tape
        raw.tickStart = tick();
        raw.tickEnd = tick();
        raw.frameStart = frame();
        raw.frameEnd = frame();
        return raw;
    }
};

}  // namespace

TEST_CASE("fuzz: thousands of wild edits always leave a valid arrangement") {
    long steps = 0;
    for (uint32_t seed : {1u, 20261130u, 987654321u}) {
        Wild w(seed);
        for (int step = 0; step < 4000; ++step, ++steps) {
            const ArrangementPtr before = w.arr;
            int touchedA = -1, touchedB = -1;   // tracks this edit may change
            bool anyTrack = false;
            const int op = int(w.rng.range(0, 27));
            switch (op) {
            case 0:
            case 1:
            case 2: {
                touchedA = w.track();
                w.arr = insertClip(*w.arr, touchedA, w.clip(), w.ids);
                break;
            }
            case 3: {
                const ItemRef c = pickFrom(w.rng, allClips(*w.arr));
                touchedA = c.track;
                w.arr = removeClip(*w.arr, c.id);
                break;
            }
            case 4: {
                const ItemRef c = pickFrom(w.rng, allClips(*w.arr));
                touchedA = c.track;
                w.arr = replaceClip(*w.arr, c.id, w.clip(), w.ids);
                break;
            }
            case 5: {
                const ItemRef c = pickFrom(w.rng, allClips(*w.arr));
                touchedA = c.track;
                touchedB = w.track();
                const int64_t to = w.tick();
                w.arr = moveClip(*w.arr, c.id, touchedB, to, w.ids);
                break;
            }
            case 6: {
                const ItemRef c = pickFrom(w.rng, allClips(*w.arr));
                touchedA = c.track;
                const int64_t start = w.tick();
                const int64_t length = w.length(4000);
                w.arr = resizeClip(*w.arr, c.id, start, length, w.ids);
                break;
            }
            case 7: {
                const ItemRef c = pickFrom(w.rng, allClips(*w.arr));
                touchedA = c.track;
                const ClipHit hit = clipById(*w.arr, c.id);
                const int64_t at = (hit && w.rng.chance(85)) ? hit.clip->start + w.rng.range(-1, hit.clip->length + 1) : w.tick();
                w.arr = splitClip(*w.arr, c.id, at, w.ids);
                break;
            }
            case 8: {
                const ItemRef c = pickFrom(w.rng, allClips(*w.arr));
                touchedA = w.track();
                const int64_t to = w.tick();
                w.arr = duplicateClip(*w.arr, c.id, touchedA, to, w.ids);
                break;
            }
            case 9:
            case 10:
            case 11: {
                touchedA = w.track();
                w.arr = insertRegion(*w.arr, touchedA, w.region(), w.ids);
                break;
            }
            case 12: {
                const ItemRef r = pickFrom(w.rng, allRegions(*w.arr));
                touchedA = r.track;
                w.arr = removeRegion(*w.arr, r.id);
                break;
            }
            case 13: {
                const ItemRef r = pickFrom(w.rng, allRegions(*w.arr));
                touchedA = r.track;
                touchedB = w.track();
                const int64_t to = w.frame();
                w.arr = moveRegion(*w.arr, r.id, touchedB, to, w.ids);
                break;
            }
            case 14: {
                const ItemRef r = pickFrom(w.rng, allRegions(*w.arr));
                touchedA = r.track;
                const int64_t takeFrames = w.rng.chance(20) ? w.rng.range(-5, 0) : w.rng.range(1, 400000);
                const int64_t start = w.frame();
                const int64_t length = w.length(100000);
                w.arr = resizeRegion(*w.arr, r.id, start, length, takeFrames, w.ids);
                break;
            }
            case 15: {
                const ItemRef r = pickFrom(w.rng, allRegions(*w.arr));
                touchedA = r.track;
                const RegionHit hit = regionById(*w.arr, r.id);
                const int64_t at = (hit && w.rng.chance(85)) ? hit.region->start + w.rng.range(-1, hit.region->length + 1) : w.frame();
                w.arr = splitRegion(*w.arr, r.id, at, w.ids);
                break;
            }
            case 16: {
                const ItemRef r = pickFrom(w.rng, allRegions(*w.arr));
                touchedA = r.track;
                const float gain = w.rng.chance(10) ? std::numeric_limits<float>::infinity() : float(w.rng.range(-100, 900)) / 100.f;
                w.arr = setRegionGain(*w.arr, r.id, gain);
                break;
            }
            case 17: {
                const ItemRef r = pickFrom(w.rng, allRegions(*w.arr));
                touchedA = r.track;
                w.arr = setRegionReversed(*w.arr, r.id, w.rng.chance(50));
                break;
            }
            case 18:
            case 19: {
                touchedA = w.track();
                const TapeRange range = w.range();
                const unsigned kinds = unsigned(w.rng.range(0, 3));
                w.arr = eraseRange(*w.arr, touchedA, range, kinds, w.ids);
                break;
            }
            case 20:
            case 21: {
                touchedA = w.track();
                touchedB = w.track();
                Clipboard cb;
                const unsigned kinds = unsigned(w.rng.range(0, 3));
                const TapeRange from = w.range();
                const bool keep = w.rng.chance(90);
                w.arr = liftRange(*w.arr, touchedA, from, kinds, keep ? &cb : nullptr, w.ids);
                NR_REQUIRE_VALID(w.arr);
                for (const Clip& piece : cb.clips) REQUIRE(piece.id == 0);
                for (const Region& piece : cb.regions) REQUIRE(piece.id == 0);
                const TapeRange to = w.range();
                w.arr = dropClipboard(*w.arr, touchedB, to, cb, w.ids);
                break;
            }
            case 22: {
                const bool on = w.rng.chance(60);
                const int64_t in = w.tick();
                const int64_t out = w.tick();
                w.arr = setLoop(*w.arr, on, in, out);
                break;
            }
            case 23: {
                anyTrack = true;   // a slower tempo may trim clips anywhere
                const double bpm = w.rng.chance(10) ? std::numeric_limits<double>::quiet_NaN()
                                                    : double(w.rng.range(200, 2800)) / 10.0;
                w.arr = setTempo(*w.arr, bpm);
                break;
            }
            case 24: {
                const int which = int(w.rng.range(0, 3));
                const int x = int(w.rng.range(-30, 40));
                const int y = int(w.rng.range(-3, 70));
                if (which == 0) w.arr = setTimeSignature(*w.arr, x, y);
                else if (which == 1) w.arr = setKey(*w.arr, x, y);
                else if (which == 2) w.arr = setSwing(*w.arr, float(x) / 20.f);
                else w.arr = setMachine(*w.arr, x > 0 ? "nami.cassette" : "");
                break;
            }
            case 25: {
                ChordEvent e;
                e.start = w.tick();
                e.length = w.length(8000);
                e.chord.degree = int8_t(w.rng.range(-128, 127));
                const int64_t other = w.tick();
                if (w.rng.chance(70)) w.arr = insertChordEvent(*w.arr, e);
                else w.arr = eraseChordRange(*w.arr, e.start, other);
                break;
            }
            default: {   // 26, 27: note edits on a clip, put back with replaceClip
                const ItemRef c = pickFrom(w.rng, allClips(*w.arr));
                touchedA = c.track;
                const ClipHit hit = clipById(*w.arr, c.id);
                if (!hit) break;
                Clip edited = *hit.clip;
                const int index = int(w.rng.range(-1, int64_t(edited.notes.size())));
                const int kind = int(w.rng.range(0, 9));
                const int p = int(w.rng.range(-140, 6000));
                const int q = int(w.rng.range(-20, 300));
                const Note n1 = w.note(edited.length);
                const Note n2 = w.note(edited.length);
                switch (kind) {
                case 0: edited = addNote(edited, n1); break;
                case 1: edited = removeNote(edited, index); break;
                case 2: edited = moveNote(edited, index, int32_t(p), q); break;
                case 3: edited = setNoteLength(edited, index, int32_t(p)); break;
                case 4: edited = setNoteVelocity(edited, index, q); break;
                case 5: edited = transposeNotes(edited, q - 140); break;
                case 6: edited = quantizeNotes(edited, int32_t(p % 500), float(q - 20) / 100.f, (p & 1) != 0, (p & 2) != 0); break;
                case 7: edited = mergeNotes(edited, {n1, n2, n1}); break;
                case 8: edited = removeNotes(edited, {index, 0, q % 20}); break;
                default: edited = replaceNote(edited, index, n2); break;
                }
                w.arr = replaceClip(*w.arr, c.id, edited, w.ids);
                break;
            }
            }

            REQUIRE(w.arr != nullptr);
            std::string why;
            if (!validate(*w.arr, &why)) {
                FAIL("seed " << seed << " step " << step << " op " << op << ": " << why);
            }
            if (!anyTrack) {
                for (int t = 0; t < kTracks; ++t) {
                    if (t == touchedA || t == touchedB) continue;
                    if (before->tracks[size_t(t)] != w.arr->tracks[size_t(t)]) {
                        FAIL("seed " << seed << " step " << step << " op " << op << ": track " << t
                                     << " was rebuilt although the edit did not touch it");
                    }
                }
            }
            // Within a lane that did change, clips the edit left alone are still shared.
            if (op <= 2 && touchedA >= 0 && touchedA < kTracks) {
                const auto& oldClips = before->tracks[size_t(touchedA)]->clips;
                for (const auto& c : w.arr->tracks[size_t(touchedA)]->clips) {
                    for (const auto& o : oldClips) {
                        if (o->id == c->id && o->start == c->start && o->length == c->length) REQUIRE(o == c);
                    }
                }
            }
        }
    }
    CHECK(steps == 12000);
}

// ---------------------------------------------------------------------------------------
// 2. Regions against a frame-by-frame model
// ---------------------------------------------------------------------------------------

namespace {

const int kModelTracks = 3;
const int64_t kWindow = 3000;        // every edit stays inside frames 0..3000
const int64_t kModelTake = 2000;     // every take is this long

// What one tape frame plays: which take, and which frame of it. take 0 = silence.
using Cell = std::pair<TakeId, int64_t>;
using TapeModel = std::vector<std::vector<Cell>>;

TapeModel readTape(const Arrangement& a) {
    TapeModel tape(kModelTracks, std::vector<Cell>(size_t(kWindow), Cell(0, 0)));
    for (int t = 0; t < kModelTracks; ++t) {
        for (const Region& r : a.tracks[size_t(t)]->regions) {
            REQUIRE(r.start >= 0);
            REQUIRE(r.start + r.length <= kWindow);
            for (int64_t f = r.start; f < r.start + r.length; ++f) {
                tape[size_t(t)][size_t(f)] = Cell(r.take, takeFrameAt(r, f));
            }
        }
    }
    return tape;
}

}  // namespace

TEST_CASE("fuzz: region edits play exactly what a frame-by-frame model says") {
    for (uint32_t seed : {7u, 4242u}) {
        Rng rng(seed);
        SeqIds ids;
        ids.next = 1000000;   // well clear of the ids this test numbers its own regions with
        uint32_t nextOwnId = 1;
        ArrangementPtr arr = emptyArrangement();
        TapeModel model(kModelTracks, std::vector<Cell>(size_t(kWindow), Cell(0, 0)));

        for (int step = 0; step < 3000; ++step) {
            std::vector<ItemRef> regions;
            for (const ItemRef& r : allRegions(*arr)) regions.push_back(r);
            const int op = regions.empty() ? 0 : int(rng.range(0, 10));
            const int track = int(rng.range(0, kModelTracks - 1));
            const ItemRef target = regions.empty() ? ItemRef() : regions[size_t(rng.range(0, int64_t(regions.size()) - 1))];
            const Region old = regions.empty() ? Region() : *regionById(*arr, target.id).region;

            switch (op) {
            case 0:
            case 1:
            case 2: {   // insert
                Region r;
                r.id = nextOwnId++;
                r.take = TakeId(rng.range(1, 4));
                r.start = rng.range(0, kWindow - 1);
                r.length = rng.range(1, std::min<int64_t>(400, kWindow - r.start));
                r.offset = rng.range(0, 500);
                r.reversed = rng.chance(40);
                arr = insertRegion(*arr, track, r, ids);
                for (int64_t f = r.start; f < r.start + r.length; ++f) model[size_t(track)][size_t(f)] = Cell(r.take, takeFrameAt(r, f));
                break;
            }
            case 3: {   // remove
                arr = removeRegion(*arr, target.id);
                for (int64_t f = old.start; f < old.start + old.length; ++f) model[size_t(target.track)][size_t(f)] = Cell(0, 0);
                break;
            }
            case 4: {   // move
                const int64_t to = rng.range(0, kWindow - old.length);
                arr = moveRegion(*arr, target.id, track, to, ids);
                std::vector<Cell> lifted;
                for (int64_t f = old.start; f < old.start + old.length; ++f) {
                    lifted.push_back(model[size_t(target.track)][size_t(f)]);
                    model[size_t(target.track)][size_t(f)] = Cell(0, 0);
                }
                for (int64_t i = 0; i < old.length; ++i) model[size_t(track)][size_t(to + i)] = lifted[size_t(i)];
                break;
            }
            case 5: {   // split: the tape plays the same
                arr = splitRegion(*arr, target.id, old.start + rng.range(0, old.length), ids);
                break;
            }
            case 6: {   // resize, growing no further than the take allows
                const int64_t from = rng.range(std::max<int64_t>(0, old.start - 200), old.start + old.length - 1);
                const int64_t to = rng.range(from + 1, std::min(kWindow, old.start + old.length + 200));
                arr = resizeRegion(*arr, target.id, from, to - from, kModelTake, ids);
                // Where the whole take would lie on the tape.
                const int64_t first = old.reversed ? old.start + old.length + old.offset - kModelTake : old.start - old.offset;
                const int64_t last = first + kModelTake;
                const int64_t newFrom = std::max(from, first);
                const int64_t newTo = std::min(to, last);
                if (newFrom < newTo) {
                    for (int64_t f = old.start; f < old.start + old.length; ++f) model[size_t(target.track)][size_t(f)] = Cell(0, 0);
                    for (int64_t f = newFrom; f < newTo; ++f) {
                        const int64_t takeFrame = takeFrameAt(old, f);   // the same line, extended
                        REQUIRE(takeFrame >= 0);
                        REQUIRE(takeFrame < kModelTake);
                        model[size_t(target.track)][size_t(f)] = Cell(old.take, takeFrame);
                    }
                }
                break;
            }
            case 7: {   // erase a range
                const int64_t a = rng.range(0, kWindow - 1);
                const int64_t b = rng.range(a, kWindow);
                arr = eraseRange(*arr, track, rangeFromFrames(*arr, a, b), kRangeRegions, ids);
                for (int64_t f = a; f < b; ++f) model[size_t(track)][size_t(f)] = Cell(0, 0);
                break;
            }
            case 8: {   // lift a range and drop it somewhere
                const int64_t a = rng.range(0, kWindow - 1);
                const int64_t b = rng.range(a, std::min(kWindow, a + 800));
                const int toTrack = int(rng.range(0, kModelTracks - 1));
                const int64_t to = rng.range(0, kWindow - (b - a));
                Clipboard cb;
                arr = liftRange(*arr, track, rangeFromFrames(*arr, a, b), kRangeRegions, &cb, ids);
                NR_REQUIRE_VALID(arr);
                TapeRange at;
                at.frameStart = to;
                arr = dropClipboard(*arr, toTrack, at, cb, ids);
                std::vector<Cell> lifted;
                for (int64_t f = a; f < b; ++f) {
                    lifted.push_back(model[size_t(track)][size_t(f)]);
                    model[size_t(track)][size_t(f)] = Cell(0, 0);
                }
                for (int64_t i = 0; i < b - a; ++i) model[size_t(toTrack)][size_t(to + i)] = lifted[size_t(i)];
                break;
            }
            case 9: {   // play it the other way round
                arr = setRegionReversed(*arr, target.id, !old.reversed);
                Region flipped = old;
                flipped.reversed = !old.reversed;
                for (int64_t f = old.start; f < old.start + old.length; ++f) model[size_t(target.track)][size_t(f)] = Cell(old.take, takeFrameAt(flipped, f));
                break;
            }
            default: {   // gain: the tape plays the same frames
                arr = setRegionGain(*arr, target.id, float(rng.range(0, 400)) / 100.f);
                break;
            }
            }

            std::string why;
            if (!validate(*arr, &why)) FAIL("seed " << seed << " step " << step << " op " << op << ": " << why);
            const TapeModel actual = readTape(*arr);
            if (actual != model) {
                for (int t = 0; t < kModelTracks; ++t) {
                    for (int64_t f = 0; f < kWindow; ++f) {
                        if (actual[size_t(t)][size_t(f)] != model[size_t(t)][size_t(f)]) {
                            FAIL("seed " << seed << " step " << step << " op " << op << ": track " << t << " frame " << f
                                         << " plays take " << actual[size_t(t)][size_t(f)].first << " frame "
                                         << actual[size_t(t)][size_t(f)].second << ", expected take "
                                         << model[size_t(t)][size_t(f)].first << " frame " << model[size_t(t)][size_t(f)].second);
                        }
                    }
                }
            }
        }
    }
}

// ---------------------------------------------------------------------------------------
// 3. Clips against a model of covered ticks and note positions
// ---------------------------------------------------------------------------------------

namespace {

const int64_t kTickWindow = 4000;

struct ModelNote {
    int64_t start, end;   // on the tape
    int pitch;
    bool operator<(const ModelNote& o) const { return std::tie(start, end, pitch) < std::tie(o.start, o.end, o.pitch); }
    bool operator==(const ModelNote& o) const { return start == o.start && end == o.end && pitch == o.pitch; }
};

struct TrackModel {
    std::vector<char> covered = std::vector<char>(size_t(kTickWindow), 0);   // a clip lies over this tick
    std::vector<ModelNote> notes;

    // Clears [a, b): clips there are cut away, notes starting there go, and a note ringing
    // into the cut is shortened to end at it.
    void carve(int64_t a, int64_t b) {
        if (a >= b) return;   // an empty stretch cuts nothing
        for (int64_t t = a; t < b; ++t) covered[size_t(t)] = 0;
        std::vector<ModelNote> kept;
        for (ModelNote n : notes) {
            if (n.start >= a && n.start < b) continue;
            if (n.start < a && n.end > a) n.end = a;
            kept.push_back(n);
        }
        notes.swap(kept);
    }
    void cover(int64_t a, int64_t b) {
        for (int64_t t = a; t < b; ++t) covered[size_t(t)] = 1;
    }
    // Takes out the notes that start in [a, b) and returns them.
    std::vector<ModelNote> take(int64_t a, int64_t b) {
        std::vector<ModelNote> out, kept;
        for (const ModelNote& n : notes) (n.start >= a && n.start < b ? out : kept).push_back(n);
        notes.swap(kept);
        return out;
    }
};

std::vector<ModelNote> notesOnTape(const Clip& c) {
    std::vector<ModelNote> out;
    for (const Note& n : c.notes) out.push_back({c.start + n.start, c.start + n.start + n.length, n.pitch});
    return out;
}

}  // namespace

TEST_CASE("fuzz: clip edits keep every note where a model says it should be") {
    for (uint32_t seed : {11u, 90210u}) {
        Rng rng(seed);
        SeqIds ids;
        ids.next = 1000000;
        uint32_t nextOwnId = 1;
        ArrangementPtr arr = emptyArrangement();
        std::vector<TrackModel> model(kModelTracks);

        for (int step = 0; step < 3000; ++step) {
            const std::vector<ItemRef> clips = allClips(*arr);
            const int op = clips.empty() ? 0 : int(rng.range(0, 10));
            const int track = int(rng.range(0, kModelTracks - 1));
            const ItemRef target = clips.empty() ? ItemRef() : clips[size_t(rng.range(0, int64_t(clips.size()) - 1))];
            const Clip old = clips.empty() ? Clip() : *clipById(*arr, target.id).clip;
            const int64_t oldEnd = old.start + old.length;

            switch (op) {
            case 0:
            case 1:
            case 2: {   // insert a clip with some notes
                Clip c = makeClip(nextOwnId++, rng.range(0, kTickWindow - 1), 0);
                c.length = rng.range(1, std::min<int64_t>(600, kTickWindow - c.start));
                const int count = int(rng.range(0, 8));
                for (int i = 0; i < count; ++i) {
                    const int32_t at = int32_t(rng.range(0, c.length - 1));
                    const int32_t length = int32_t(rng.range(1, 300));
                    const int pitch = int(rng.range(20, 100));
                    c.notes.push_back(makeNote(at, length, pitch));
                }
                arr = insertClip(*arr, track, c, ids);
                TrackModel& m = model[size_t(track)];
                m.carve(c.start, c.start + c.length);
                m.cover(c.start, c.start + c.length);
                for (const Note& n : c.notes) {
                    m.notes.push_back({c.start + n.start, std::min(c.start + n.start + n.length, c.start + c.length), n.pitch});
                }
                break;
            }
            case 3: {   // remove
                arr = removeClip(*arr, target.id);
                TrackModel& m = model[size_t(target.track)];
                m.take(old.start, oldEnd);
                for (int64_t t = old.start; t < oldEnd; ++t) m.covered[size_t(t)] = 0;
                break;
            }
            case 4: {   // move, possibly to another track
                const int64_t to = rng.range(0, kTickWindow - old.length);
                arr = moveClip(*arr, target.id, track, to, ids);
                std::vector<ModelNote> moving = model[size_t(target.track)].take(old.start, oldEnd);
                for (int64_t t = old.start; t < oldEnd; ++t) model[size_t(target.track)].covered[size_t(t)] = 0;
                TrackModel& m = model[size_t(track)];
                m.carve(to, to + old.length);
                m.cover(to, to + old.length);
                for (ModelNote n : moving) {
                    n.start += to - old.start;
                    n.end += to - old.start;
                    m.notes.push_back(n);
                }
                break;
            }
            case 5: {   // resize: the edges move, the notes stay
                const int64_t from = rng.range(std::max<int64_t>(0, old.start - 200), oldEnd - 1);
                const int64_t to = rng.range(from + 1, std::min(kTickWindow, oldEnd + 200));
                arr = resizeClip(*arr, target.id, from, to - from, ids);
                TrackModel& m = model[size_t(target.track)];
                std::vector<ModelNote> own = m.take(old.start, oldEnd);
                for (int64_t t = old.start; t < oldEnd; ++t) m.covered[size_t(t)] = 0;
                m.carve(from, to);
                m.cover(from, to);
                for (ModelNote n : own) {
                    if (n.start < from || n.start >= to) continue;
                    n.end = std::min(n.end, to);
                    m.notes.push_back(n);
                }
                break;
            }
            case 6: {   // split: a note ringing across the cut is shortened
                const int64_t at = old.start + rng.range(0, old.length);
                arr = splitClip(*arr, target.id, at, ids);
                if (at > old.start && at < oldEnd) {
                    for (ModelNote& n : model[size_t(target.track)].notes) {
                        if (n.start >= old.start && n.start < at && n.end > at) n.end = at;
                    }
                }
                break;
            }
            case 7: {   // duplicate, possibly over its own source
                const int64_t to = rng.range(0, kTickWindow - old.length);
                arr = duplicateClip(*arr, target.id, track, to, ids);
                const std::vector<ModelNote> copy = notesOnTape(old);
                TrackModel& m = model[size_t(track)];
                m.carve(to, to + old.length);
                m.cover(to, to + old.length);
                for (ModelNote n : copy) {
                    n.start += to - old.start;
                    n.end += to - old.start;
                    m.notes.push_back(n);
                }
                break;
            }
            case 8: {   // erase a range
                const int64_t a = rng.range(0, kTickWindow - 1);
                const int64_t b = rng.range(a, kTickWindow);
                arr = eraseRange(*arr, track, rangeFromTicks(*arr, a, b), kRangeClips, ids);
                model[size_t(track)].carve(a, b);
                break;
            }
            case 9: {   // lift a range and drop it somewhere
                const int64_t a = rng.range(0, kTickWindow - 1);
                const int64_t b = rng.range(a, std::min(kTickWindow, a + 900));
                const int toTrack = int(rng.range(0, kModelTracks - 1));
                const int64_t to = rng.range(0, kTickWindow - (b - a));
                Clipboard cb;
                arr = liftRange(*arr, track, rangeFromTicks(*arr, a, b), kRangeClips, &cb, ids);
                NR_REQUIRE_VALID(arr);
                TapeRange at;
                at.tickStart = to;
                arr = dropClipboard(*arr, toTrack, at, cb, ids);

                TrackModel& from = model[size_t(track)];
                std::vector<ModelNote> lifted;
                for (ModelNote n : from.notes) {
                    if (n.start < a || n.start >= b) continue;
                    n.end = std::min(n.end, b);
                    lifted.push_back(n);
                }
                const std::vector<char> shape(from.covered.begin() + a, from.covered.begin() + b);
                from.carve(a, b);
                TrackModel& m = model[size_t(toTrack)];
                m.carve(to, to + (b - a));
                for (int64_t i = 0; i < b - a; ++i) m.covered[size_t(to + i)] = shape[size_t(i)];
                for (ModelNote n : lifted) {
                    n.start += to - a;
                    n.end += to - a;
                    m.notes.push_back(n);
                }
                break;
            }
            default: {   // add a note through addNote and replaceClip
                const int32_t at = int32_t(rng.range(0, old.length - 1));
                const int32_t length = int32_t(rng.range(1, 300));
                const int pitch = int(rng.range(20, 100));
                const Note n = makeNote(at, length, pitch);
                arr = replaceClip(*arr, target.id, addNote(old, n), ids);
                TrackModel& m = model[size_t(target.track)];
                // A note with the same start and pitch in this clip is replaced.
                std::vector<ModelNote> kept;
                for (const ModelNote& k : m.notes) {
                    if (k.start == old.start + n.start && k.pitch == n.pitch) continue;
                    kept.push_back(k);
                }
                m.notes.swap(kept);
                m.notes.push_back({old.start + n.start, std::min(old.start + n.start + n.length, oldEnd), n.pitch});
                break;
            }
            }

            std::string why;
            if (!validate(*arr, &why)) FAIL("seed " << seed << " step " << step << " op " << op << ": " << why);

            for (int t = 0; t < kModelTracks; ++t) {
                std::vector<char> covered(size_t(kTickWindow), 0);
                std::vector<ModelNote> notes;
                for (const auto& c : arr->tracks[size_t(t)]->clips) {
                    REQUIRE(c->start >= 0);
                    REQUIRE(c->start + c->length <= kTickWindow);
                    for (int64_t k = c->start; k < c->start + c->length; ++k) covered[size_t(k)] = 1;
                    for (const ModelNote& n : notesOnTape(*c)) notes.push_back(n);
                }
                std::vector<ModelNote> expected = model[size_t(t)].notes;
                std::sort(notes.begin(), notes.end());
                std::sort(expected.begin(), expected.end());
                if (covered != model[size_t(t)].covered) {
                    FAIL("seed " << seed << " step " << step << " op " << op << ": track " << t << " has clips over the wrong ticks");
                }
                if (!(notes == expected)) {
                    FAIL("seed " << seed << " step " << step << " op " << op << ": track " << t << " has " << notes.size()
                                 << " notes, the model " << expected.size() << ", or they differ");
                }
            }
        }
    }
}
