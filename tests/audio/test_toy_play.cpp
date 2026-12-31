// SPDX-License-Identifier: GPL-3.0-or-later
// Toy clips in the snapshot and the renderer (audio/toy_play.h): they play the notes the model
// says, the same as those notes written out, and an edit elsewhere works nothing out again.
#include <algorithm>
#include <chrono>
#include <ostream>   // doctest prints the shared pointers the checks compare
#include <vector>

#include "doctest.h"

#include "audio/engine.h"
#include "audio/toy_play.h"
#include "engines/registry.h"
#include "fakes.h"
#include "model/automation.h"
#include "model/compare.h"
#include "model/toy_clip.h"

using namespace nr;
using namespace nrtest;

namespace {

constexpr int32_t kBar = 4 * kPPQ;
constexpr int64_t kFramesPerTick = 25;   // at 120 BPM
const ToyKind kKinds[kToyKinds] = {ToyKind::Ring, ToyKind::Buoys, ToyKind::Pool};

struct Ids : IdSource {
    uint32_t next = 100;
    uint32_t newId() override { return next++; }
};

const ModuleRegistry& builtins() {
    static const ModuleRegistry r = [] {
        ModuleRegistry m;
        registerBuiltinModules(m);
        return m;
    }();
    return r;
}

Project toyTape(const char* instrument, ToyKind kind, int64_t length, bool vary, bool chords) {
    Ids ids;
    Project p;
    p.arrangement = emptyArrangement();
    p.sounds[1].instrument.id = instrument;
    if (const ModuleInfo* info = builtins().find(instrument)) defaultParams(*info, p.sounds[1].instrument.params.data());
    if (chords) {
        ChordEvent e;
        e.length = kBar;
        p.arrangement = insertChordEvent(*p.arrangement, e);
        e.start = kBar;
        e.chord.degree = 5;
        p.arrangement = insertChordEvent(*p.arrangement, e);
    }
    Toy t = newToy(kind, 11);
    t.vary = vary;
    uint32_t id = 0;
    p.arrangement = addToy(*p.arrangement, 1, 0, t, kBar, length, ids, &id);
    REQUIRE(id != 0);
    return p;
}

std::vector<float> mix(const Project& p, int64_t frames) {
    TakeStore none;
    std::vector<float> out;
    renderMix(p, none, builtins(), 0, frames, out);
    return out;
}

}  // namespace

TEST_CASE("toy play: a toy sounds the same as the notes it turns into, bit for bit") {
    Ids ids;
    for (ToyKind kind : kKinds) {
        for (const char* inst : {"nami.tide", "nami.shingle"}) {
            Project p = toyTape(inst, kind, 2 * kBar, true, true);
            // Swing and a move, so everything that acts on a clip's notes is in it.
            p.arrangement = setSwing(*p.arrangement, 0.5f);
            Clip c = *p.arrangement->tracks[1]->clips[0];
            AutoLane move = newCurve(0, 0, false, inst);
            move.points = {{0, 0.2f}, {kPPQ, 0.8f}, {kBar, 0.3f}};
            c.lanes.push_back(move);
            p.arrangement = replaceClip(*p.arrangement, c.id, c, ids);
            const int64_t frames = (2 * kBar + kPPQ) * kFramesPerTick;
            const std::vector<float> toy = mix(p, frames);
            float peak = 0.f;
            for (float v : toy) peak = std::max(peak, std::fabs(v));
            CHECK(peak > 0.02f);
            p.arrangement = toyToNotes(*p.arrangement, c.id, playsPads(p.sounds[1]), ids);
            CHECK(p.arrangement->tracks[1]->clips[0]->toy == nullptr);
            CHECK(mix(p, frames) == toy);
        }
    }
}

TEST_CASE("toy play: pads on a drum module, voices on anything else") {
    Sound s;
    CHECK_FALSE(playsPads(s));
    s.instrument.id = "nami.tide";
    CHECK_FALSE(playsPads(s));
    s.instrument.id = "nami.shingle";
    CHECK(playsPads(s));
    s.instrument.id = "nami.flotsam";
    CHECK(playsPads(s));
    s.instrument.id = "nobody.knows";
    CHECK_FALSE(playsPads(s));

    // A change of instrument changes what the toy plays with no edit to the clip.
    TakeStore none;
    Project p = toyTape("nami.shingle", ToyKind::Ring, 2 * kBar, false, false);
    const std::vector<Note> pads = makeSnapshot(p, none)->tracks[1].lane->clips[0]->notes;
    REQUIRE_FALSE(pads.empty());
    for (const Note& n : pads) CHECK((n.pitch >= 36 && n.pitch < 52));
    p.sounds[1].instrument.id = "nami.tide";
    const std::vector<Note> keys = makeSnapshot(p, none)->tracks[1].lane->clips[0]->notes;
    CHECK(keys[0].pitch == 60);
}

TEST_CASE("toy play: a toy is worked out once, and again only when something it plays from changes") {
    Ids ids;
    ids.next = 500;   // clear of the toy's own
    TakeStore none;
    Project p = toyTape("nami.tide", ToyKind::Pool, 4 * kBar, true, true);
    const uint64_t before = toysWorkedOut();
    const SnapshotPtr first = makeSnapshot(p, none);
    CHECK(toysWorkedOut() == before + 1);
    // The very clip again: after an edit on another track, a knob, a tempo, chords past its end.
    p.arrangement = insertClip(*p.arrangement, 0, [] { Clip c; c.length = kBar; return c; }(), ids);
    p.sounds[1].instrument.params[0] = 0.9f;
    p.arrangement = setTempo(*p.arrangement, 93.0);
    ChordEvent far;
    far.start = 8 * kBar;
    far.length = kBar;
    p.arrangement = insertChordEvent(*p.arrangement, far);
    const SnapshotPtr second = makeSnapshot(p, none);
    CHECK(toysWorkedOut() == before + 1);
    CHECK(second->tracks[1].lane->clips[0] == first->tracks[1].lane->clips[0]);
    CHECK(second->tracks[0].lane == p.arrangement->tracks[0]);   // a lane without a toy is the arrangement's own

    // What it depends on: a chord over it, the key, the instrument's kind, the toy.
    far.start = 2 * kBar;
    p.arrangement = insertChordEvent(*p.arrangement, far);
    makeSnapshot(p, none);
    CHECK(toysWorkedOut() == before + 2);
    p.arrangement = setKey(*p.arrangement, 3, 1);
    makeSnapshot(p, none);
    CHECK(toysWorkedOut() == before + 3);
    p.sounds[1].instrument.id = "nami.shingle";
    makeSnapshot(p, none);
    CHECK(toysWorkedOut() == before + 4);
    p.arrangement = rerollToy(*p.arrangement, p.arrangement->tracks[1]->clips[0]->id, ids);
    makeSnapshot(p, none);
    CHECK(toysWorkedOut() == before + 5);
    makeSnapshot(p, none);
    CHECK(toysWorkedOut() == before + 5);
}

TEST_CASE("toy play: what a tape full of toys costs to work out") {
    // Eight tracks of the dearest kind for the whole twelve minutes, every pass its own.
    Ids ids;
    for (ToyKind kind : kKinds) {
        Project p;
        p.arrangement = emptyArrangement();
        Toy t = newToy(kind, 3);
        t.vary = true;
        if (kind == ToyKind::Pool) t = withToyValue(t, kPoolPebbles, kMaxPebbles);
        for (int track = 0; track < kTracks; ++track)
            p.arrangement = addToy(*p.arrangement, track, 0, t, 4 * kBar, tapeLengthTicks(120.0), ids);
        TakeStore none;
        const auto began = std::chrono::steady_clock::now();
        const SnapshotPtr s = makeSnapshot(p, none);
        const auto mid = std::chrono::steady_clock::now();
        makeSnapshot(p, none);
        const auto end = std::chrono::steady_clock::now();
        size_t notes = 0;
        for (const TrackSnap& ts : s->tracks) notes += ts.lane->clips[0]->notes.size();
        const double first = std::chrono::duration<double, std::milli>(mid - began).count();
        const double again = std::chrono::duration<double, std::milli>(end - mid).count();
        MESSAGE(std::string(toyKindName(kind)) << ": " << notes << " notes, " << first << " ms, again " << again << " ms");
        CHECK(first < 5000.0);
    }
}
