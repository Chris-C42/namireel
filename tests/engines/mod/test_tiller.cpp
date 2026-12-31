// SPDX-License-Identifier: GPL-3.0-or-later
// nami.tiller, the stick motion source: the gesture read back in time with the tape, its length,
// smoothing, start, steps, axis, way, polarity, and triggers; the hand while it records.
#include <cmath>
#include <vector>

#include "doctest.h"
#include "engines/mod/tiller.h"

using namespace nr;

namespace {

constexpr double kBlockSec = double(kBlock) / double(kSampleRate);
float stepValue(int step, int steps) { return float(step) / float(steps - 1); }

// Up and down: a ramp from -1 to 1 over the loop. Left and right: 0.5 for its first half, 0 after.
TillerData ramp(int points = 256) {
    std::vector<float> x, y;
    for (int i = 0; i < points; ++i) {
        y.push_back(-1.f + 2.f * float(i) / float(points));
        x.push_back(i < points / 2 ? 0.5f : 0.f);
    }
    TillerData d;
    d.set(x.data(), y.data(), points);
    return d;
}

ModInput tape(double beat, double bpm = 120.0) {
    ModInput in;
    in.clock.bpm = bpm;
    in.clock.beat = beat;
    in.clock.playing = true;
    return in;
}

struct Rig {
    Tiller t;
    explicit Rig(const TillerData& d, int length = 2) {   // 1 bar
        t.setData(&d);
        t.setParam(Tiller::kLength, stepValue(length, Tiller::kLengths));
        t.setParam(Tiller::kSmooth, 0.f);
    }
};

}  // namespace

TEST_CASE("tiller: no gesture gives nothing; a gesture follows the tape's place, from wherever it starts") {
    Tiller none;
    for (int i = 0; i < 100; ++i) CHECK(none.tick(tape(i * 0.1)) == 0.f);
    const TillerData d = ramp();
    Rig r(d);
    CHECK(r.t.tick(tape(0.0)) == doctest::Approx(-1.0));
    CHECK(r.t.tick(tape(1.0)) == doctest::Approx(-0.5));
    CHECK(r.t.tick(tape(2.0)) == doctest::Approx(0.0));
    CHECK(r.t.tick(tape(3.0)) == doctest::Approx(0.5));
    CHECK(r.t.tick(tape(401.0)) == doctest::Approx(-0.5));   // round and round
    Rig fresh(d);
    CHECK(fresh.t.tick(tape(401.0)) == r.t.tick(tape(401.0)));
    // Twice the length: half the speed.
    r.t.setParam(Tiller::kLength, stepValue(3, Tiller::kLengths));
    CHECK(r.t.tick(tape(2.0)) == doctest::Approx(-0.5));
}

TEST_CASE("tiller: on a still tape it goes round at the tempo") {
    const TillerData d = ramp();
    Rig r(d);
    ModInput in;
    in.clock.bpm = 120.0;   // a bar is two seconds
    std::vector<float> v;
    for (int i = 0; i < 1500 * 3; ++i) v.push_back(r.t.tick(in));
    CHECK(v[375] == doctest::Approx(-0.5).epsilon(0.01));
    CHECK(v[1125] == doctest::Approx(0.5).epsilon(0.01));
    CHECK(v[1500 + 375] == doctest::Approx(-0.5).epsilon(0.01));
    CHECK(v[3000 + 1125] == doctest::Approx(0.5).epsilon(0.01));
}

TEST_CASE("tiller: start, steps, way, axis, and polarity") {
    const TillerData d = ramp();
    {
        Rig r(d);
        r.t.setParam(Tiller::kStart, 0.25f);
        CHECK(r.t.tick(tape(0.0)) == doctest::Approx(-0.5));
        CHECK(r.t.tick(tape(3.5)) == doctest::Approx(-0.75));   // past the end, from the beginning
    }
    {
        Rig r(d);
        r.t.setParam(Tiller::kSteps, stepValue(3, Tiller::kStepChoices));   // 4 a loop
        const float a = r.t.tick(tape(0.01)), b = r.t.tick(tape(0.99)), c = r.t.tick(tape(1.01));
        CHECK(a == b);
        CHECK(a == doctest::Approx(-0.75));
        CHECK(c == doctest::Approx(-0.25));
    }
    {
        Rig r(d);
        r.t.setParam(Tiller::kWay, 0.5f);   // backward
        CHECK(r.t.tick(tape(1.0)) == doctest::Approx(0.5));
        r.t.setParam(Tiller::kWay, 1.f);    // there and back
        CHECK(r.t.tick(tape(1.0)) == doctest::Approx(-0.5));
        CHECK(r.t.tick(tape(7.0)) == doctest::Approx(-0.5));
        CHECK(r.t.tick(tape(5.0)) == doctest::Approx(0.5));
        CHECK(r.t.tick(tape(9.0)) == doctest::Approx(-0.5));
    }
    {
        Rig r(d);
        r.t.setParam(Tiller::kAxis, 0.5f);   // left and right
        CHECK(r.t.tick(tape(1.0)) == doctest::Approx(0.5));
        CHECK(r.t.tick(tape(3.0)) == doctest::Approx(0.0));
        r.t.setParam(Tiller::kAxis, 1.f);    // reach
        CHECK(r.t.tick(tape(1.0)) == doctest::Approx(std::sqrt(0.5)).epsilon(0.001));
        CHECK(r.t.tick(tape(3.0)) == doctest::Approx(0.5));
    }
    {
        Rig r(d);
        r.t.setParam(Tiller::kPolarity, 1.f);
        CHECK(r.t.tick(tape(1.0)) == doctest::Approx(0.5));    // down counts as much as up
        CHECK(r.t.tick(tape(2.0)) == doctest::Approx(0.0));
        float params[kParamsPerModule];
        for (float& p : params) p = 0.f;
        params[Tiller::kPolarity] = 1.f;
        CHECK(modUnipolar(Tiller::moduleInfo(), params));
    }
}

TEST_CASE("tiller: smooth is an average round each moment, over the seam too, and not late") {
    // A single spike in the middle.
    const int n = 200;
    std::vector<float> x((size_t)n, 0.f), y((size_t)n, 0.f);
    for (int i = 95; i <= 105; ++i) y[(size_t)i] = 1.f;
    TillerData d;
    d.set(x.data(), y.data(), n);
    for (double w : {0.02, 0.1, 0.5}) {
        CAPTURE(w);
        CHECK(d.at(TillerData::kUpDown, 0.5 - 0.03, w) == doctest::Approx(d.at(TillerData::kUpDown, 0.5 + 0.03, w)).epsilon(0.001));
        double sum = 0.0;
        for (int i = 0; i < 1000; ++i) sum += (double)d.at(TillerData::kUpDown, i / 1000.0, w);
        CHECK(sum / 1000.0 == doctest::Approx(11.0 / 200.0).epsilon(0.01));   // nothing lost, nothing made
    }
    // The seam of a ramp is a jump; smoothed, it is crossed gradually, the same from both sides.
    const TillerData r = ramp();
    CHECK(std::fabs(r.at(TillerData::kUpDown, 0.0, 0.2)) < 0.02f);
    float most = 0.f;
    for (int i = 0; i < 1000; ++i)
        most = std::fmax(most, std::fabs(r.at(TillerData::kUpDown, (i + 1) / 1000.0, 0.2) - r.at(TillerData::kUpDown, i / 1000.0, 0.2)));
    CHECK(most < 0.02f);
}

TEST_CASE("tiller: key starts the loop at each note; once stays at the end") {
    const TillerData d = ramp();
    for (int trigger : {1, 2}) {
        Rig r(d);
        r.t.setParam(Tiller::kTrigger, stepValue(trigger, Tiller::kTriggers));
        ModInput in = tape(2.7);   // the tape's place does not matter
        for (int i = 0; i < 300; ++i) (void)r.t.tick(in);
        in.keys = 1;
        CHECK(r.t.tick(in) == doctest::Approx(-1.0).epsilon(0.01));
        in.keys = 0;
        float v = 0.f;
        for (int i = 0; i < 750; ++i) v = r.t.tick(in);   // a second: half the bar
        CHECK(v == doctest::Approx(0.0).epsilon(0.02));
        for (int i = 0; i < 1125; ++i) v = r.t.tick(in);  // a second and a half more
        if (trigger == 1) CHECK(v == doctest::Approx(-0.5).epsilon(0.02));
        else CHECK(v > 0.95f);
    }
}

TEST_CASE("tiller: while it records, the hand itself; its scene's curve is what it plays") {
    TillerData d = ramp();
    d.setLive(0.3f, -0.8f);
    Rig r(d);
    float v = 0.f;
    for (int i = 0; i < 200; ++i) v = r.t.tick(tape(1.0 + i * 0.01));
    CHECK(v == doctest::Approx(-0.8).epsilon(0.001));
    LiveState live;
    r.t.publish(live);
    CHECK(live.v[Tiller::kLiveHand] == 1.f);
    CHECK(live.v[Tiller::kLiveLoaded] == 1.f);
    CHECK(live.scope[32] == doctest::Approx(-1.0 + 2.0 * 32.5 / 128.0).epsilon(0.01));
    // Another module's data is not taken for a gesture.
    struct Other : ModuleData {
        Other() : ModuleData("nami.other") {}
    } other;
    r.t.setData(&other);
    CHECK(r.t.tick(tape(1.0)) == 0.f);
    (void)kBlockSec;
}
