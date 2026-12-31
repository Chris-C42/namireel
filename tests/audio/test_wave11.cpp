// SPDX-License-Identifier: GPL-3.0-or-later
// Wave 11's grains (nami.silt) and stick motion (nami.tiller) in the renderer, as a tape plays
// them: the same output at any callback size and thread count, live or offline, from the start or
// from the middle, with nothing allocated; and a gesture recorded over and over does not disturb it.
#include <cmath>
#include <memory>
#include <vector>

#include "doctest.h"

#include "audio/engine.h"
#include "audio/tape_render.h"
#include "engines/inst/sample_library.h"
#include "engines/inst/silt.h"
#include "engines/mod/tiller.h"
#include "fakes.h"

using namespace nr;
using namespace nrtest;

namespace {

const ModuleRegistry& real() {
    static ModuleRegistry r;
    static bool made = false;
    if (!made) {
        registerBuiltinModules(r);
        made = true;
    }
    return r;
}

constexpr int64_t kFramesPerTick = 25;   // 120 bpm
constexpr int64_t kBar = 4 * kPPQ;
const char* const kSampleName = "wave 11 test";

void haveSample() {
    if (sampleLibrary().find(kSampleName) >= 0) return;
    SampleData s;
    s.name = kSampleName;
    for (int i = 0; i < 72000; ++i) {
        const double t = i / 48000.0;
        s.frames.push_back(0.6f * (float)(std::sin(1643.8 * t + 3.0 * std::sin(2.0 * t)) * (0.6 + 0.4 * std::sin(9.0 * t))));
    }
    REQUIRE(sampleLibrary().add(std::move(s)) >= 0);
}

MotionPtr gesture(bool live = false, float hand = 0.f) {
    std::shared_ptr<MotionState> m = std::make_shared<MotionState>();
    for (int i = 0; i < 256; ++i) {
        m->x.push_back(0);
        m->y.push_back((int16_t)std::lround(1000.0 * std::sin(6.283185307 * i / 256.0)));
    }
    m->live = live;
    m->handY = hand;
    return m;
}

// Track 0: Silt, chords and repeated notes over two bars, its place steered by a Tiller, its
// other source a Tiller on the first's smoothing. Track 1: Silt again, plain.
Project project(MotionPtr motion, float depth = 0.5f) {
    haveSample();
    Project p = emptyProject();
    for (int t = 0; t < 2; ++t) {
        ModuleState& m = p.sounds[(size_t)t].instrument;
        m.id = "nami.silt";
        defaultParams(Silt::moduleInfo(), m.params.data());
        m.sample = kSampleName;
        m.params[Silt::kPosition] = 0.4f;
        m.params[Silt::kReverse] = 0.3f;
        m.params[Silt::kDensity] = 0.9f;
        m.params[Silt::kScan] = 0.6f;
        Clip& c = addClip(p, t, 0, 2 * kBar);
        c.notes = {note(0, 900, 48), note(0, 900, 55), note(0, 900, 64), note(960, 300, 60), note(1440, 300, 60),
                   note(1920, 900, 52), note(3840, 3000, 57), note(3900, 3000, 64)};
    }
    p.sounds[0].instrument.depth[Silt::kPosition] = depth;
    p.sounds[0].instrument.depth[Silt::kTone] = -0.4f;
    p.sounds[0].mod.id = "nami.tiller";
    defaultParams(Tiller::moduleInfo(), p.sounds[0].mod.params.data());
    p.sounds[0].mod.motion = motion;
    p.sounds[0].mod.depthB[Tiller::kSmooth] = 0.5f;
    p.sounds[0].modB = p.sounds[0].mod;
    p.sounds[0].modB.motion = gesture();
    return p;
}

std::vector<float> perform(const Project& p, int64_t frames, int callback, int threads = 1) {
    TakeStore takes;
    AudioEngine e(real());
    e.setThreads(threads, ThreadUse::Always);
    e.setSnapshot(makeSnapshot(p, takes));
    e.play();
    return runEngine(e, frames, callback);
}

double difference(const std::vector<float>& a, const std::vector<float>& b) {
    double d = 0.0;
    for (size_t i = 0; i < a.size() && i < b.size(); ++i) d += std::fabs((double)a[i] - b[i]);
    return d;
}

}  // namespace

TEST_CASE("wave 11: grains steered by a gesture are the same however they are rendered") {
    const int64_t frames = 2 * kBar * kFramesPerTick;
    const Project p = project(gesture());
    const long allocs = gAudioAllocs.load(), frees = gAudioFrees.load();
    const std::vector<float> base = perform(p, frames, 64);
    CHECK(gAudioAllocs.load() == allocs);
    CHECK(gAudioFrees.load() == frees);
    CHECK(peakOf(base, 0, frames) > 0.05f);
    for (int cb : {100, 1, 37, 480}) {
        CAPTURE(cb);
        CHECK(perform(p, frames, cb) == base);
    }
    CHECK(perform(p, frames, 256, 3) == base);
    TakeStore takes;
    std::vector<float> offline;
    renderMix(p, takes, real(), 0, frames, offline);
    CHECK(offline == base);
    // The gesture is heard; with no gesture the depth does nothing.
    const std::vector<float> still = perform(project(nullptr), frames, 64);
    CHECK(difference(still, base) > 1.0);
    CHECK(perform(project(nullptr, 0.f), frames, 64) == perform(project(nullptr, 0.9f), frames, 64));
}

TEST_CASE("wave 11: a passage has the same grains wherever the tape was started") {
    // The second bar, from the top and by itself: the notes that start in it have the same clouds.
    // (The first bar's tails are only in the one; the last stretch is past them.)
    const int64_t bar = kBar * kFramesPerTick;
    const Project p = project(gesture());
    TakeStore takes;
    std::vector<float> all, second;
    renderMix(p, takes, real(), 0, 2 * bar, all);
    renderMix(p, takes, real(), bar, 2 * bar, second);
    REQUIRE(second.size() == (size_t)(2 * bar));
    double worst = 0.0, loud = 0.0;
    for (int64_t i = bar * 3 / 4; i < bar; ++i) {
        worst = std::fmax(worst, std::fabs((double)all[(size_t)((bar + i) * 2)] - second[(size_t)(i * 2)]));
        loud = std::fmax(loud, std::fabs((double)second[(size_t)(i * 2)]));
    }
    CHECK(loud > 0.02);
    CHECK(worst < 0.02 * loud);
}

TEST_CASE("wave 11: recording a gesture hands the engine a new one each frame, and it follows the hand") {
    TakeStore takes;
    AudioEngine e(real());
    e.setSnapshot(makeSnapshot(project(gesture()), takes));
    e.play();
    (void)runEngine(e, 4800, 256);
    std::vector<float> out;
    for (int k = 0; k < 60; ++k) {
        e.setSnapshot(makeSnapshot(project(gesture(true, k < 30 ? 0.8f : -0.6f)), takes));
        const std::vector<float> part = runEngine(e, 800, 256);
        out.insert(out.end(), part.begin(), part.end());
        LiveView v;
        e.readLive(v);
        if (k == 29) CHECK(v.modValue[0] == doctest::Approx(0.8).epsilon(0.02));
        if (k == 59) CHECK(v.modValue[0] == doctest::Approx(-0.6).epsilon(0.02));
    }
    for (float x : out) REQUIRE(std::isfinite(x));
}
