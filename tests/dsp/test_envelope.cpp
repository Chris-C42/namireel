// SPDX-License-Identifier: GPL-3.0-or-later
// ADSR, LFO, and smoothed values.
#include <cmath>
#include <cstdio>

#include "doctest.h"
#include "dsp/adsr.h"
#include "dsp/lfo.h"
#include "dsp/smooth.h"
#include "dsp_test_util.h"

using namespace nr;
using namespace nrtest;

namespace {

// Steps until the envelope leaves `stage`, giving up after `limit`.
int stepsWhile(Adsr& env, const AdsrShape& shape, Adsr::Stage stage, int limit = 10000000) {
    int n = 0;
    while (env.stage() == stage && n < limit) {
        env.next(shape);
        ++n;
    }
    return n;
}

}  // namespace

TEST_CASE("ADSR segments take the times they were given") {
    struct Case {
        float a, d, s, r;
    };
    const Case cases[] = {{0.010f, 0.100f, 0.5f, 0.200f}, {0.001f, 0.020f, 0.0f, 0.005f},
                          {0.250f, 1.000f, 0.8f, 2.000f}, {0.050f, 0.300f, 0.25f, 0.050f}};
    for (const Case& c : cases) {
        AdsrShape shape;
        shape.set(c.a, c.d, c.s, c.r, kSr);
        Adsr env;
        env.gateOn();
        const int attack = stepsWhile(env, shape, Adsr::Stage::Attack);
        CHECK(env.level() == 1.f);
        const int decay = stepsWhile(env, shape, Adsr::Stage::Decay);
        CHECK(env.level() == doctest::Approx(c.s).epsilon(0.01));
        for (int i = 0; i < 2000; ++i) env.next(shape);  // hold
        CHECK(env.stage() == Adsr::Stage::Sustain);
        CHECK(env.level() == doctest::Approx(c.s).epsilon(1e-4));
        env.gateOff();
        const int release = stepsWhile(env, shape, Adsr::Stage::Release);
        CHECK(env.level() == 0.f);
        CHECK_FALSE(env.active());

        std::printf("adsr a %.0f d %.0f r %.0f ms: measured %.2f / %.2f / %.2f ms\n", c.a * 1e3, c.d * 1e3, c.r * 1e3,
                    attack / 48.0, decay / 48.0, release / 48.0);
        CHECK(attack == doctest::Approx(c.a * kSr).epsilon(0.01));
        CHECK(std::abs(attack - (int)std::lround(c.a * kSr)) <= 2);
        CHECK(std::abs(decay - (int)std::lround(c.d * kSr)) <= 2 + (int)(c.d * kSr * 0.01f));
        if (c.s > 0.f) CHECK(std::abs(release - (int)std::lround(c.r * kSr)) <= 2 + (int)(c.r * kSr * 0.01f));
    }
}

TEST_CASE("ADSR release takes the release time from any level") {
    AdsrShape shape;
    shape.set(0.1f, 0.5f, 0.6f, 0.3f, kSr);
    for (int at : {100, 2000, 4799, 9000, 30000}) {  // early attack, late attack, decay, sustain
        Adsr env;
        env.gateOn();
        for (int i = 0; i < at; ++i) env.next(shape);
        const float from = env.level();
        CHECK(from > 0.f);
        env.gateOff();
        const int release = stepsWhile(env, shape, Adsr::Stage::Release);
        CAPTURE(at);
        CAPTURE(from);
        CHECK(std::abs(release - 14400) <= 150);
        CHECK(env.level() == 0.f);
    }
}

TEST_CASE("ADSR segments are curved and never step") {
    AdsrShape shape;
    shape.set(0.1f, 0.4f, 0.3f, 0.4f, kSr);
    Adsr env;
    env.gateOn();
    float prev = 0.f, biggestStep = 0.f;
    float atHalfAttack = 0.f, atHalfDecay = 0.f;
    for (int i = 0; i < 4800; ++i) {  // attack
        const float v = env.next(shape);
        CHECK(v >= prev);
        biggestStep = std::fmax(biggestStep, v - prev);
        prev = v;
        if (i == 2399) atHalfAttack = v;
    }
    // Convex: past the halfway point at half time, but not a snap to the top.
    CHECK(atHalfAttack > 0.55f);
    CHECK(atHalfAttack < 0.8f);
    for (int i = 0; i < 19200; ++i) {  // decay
        const float v = env.next(shape);
        CHECK(v <= prev);
        biggestStep = std::fmax(biggestStep, prev - v);
        prev = v;
        if (i == 9599) atHalfDecay = v;
    }
    // Exponential-ish: most of the fall (1 -> 0.3) is done by half time.
    CHECK(atHalfDecay < 0.3f + 0.7f * 0.25f);
    CHECK(atHalfDecay > 0.3f);
    env.gateOff();
    while (env.active()) {
        const float v = env.next(shape);
        CHECK(v <= prev);
        biggestStep = std::fmax(biggestStep, prev - v);
        prev = v;
    }
    CHECK(biggestStep < 0.002f);
}

TEST_CASE("ADSR retrigger rises from the current level") {
    AdsrShape shape;
    shape.set(0.05f, 0.2f, 0.5f, 0.5f, kSr);
    Adsr env;
    env.gateOn();
    for (int i = 0; i < 30000; ++i) env.next(shape);
    env.gateOff();
    for (int i = 0; i < 6000; ++i) env.next(shape);  // part-way down the release
    const float mid = env.level();
    CHECK(mid > 0.02f);
    CHECK(mid < 0.5f);

    env.gateOn();
    CHECK(env.stage() == Adsr::Stage::Attack);
    const float first = env.next(shape);
    CHECK(first >= mid);            // no drop to zero
    CHECK(first - mid < 0.002f);    // and no jump up
    // It gets to the top sooner than a full attack, having less far to go.
    const int rest = stepsWhile(env, shape, Adsr::Stage::Attack);
    CHECK(rest < 2400);
    CHECK(env.level() == 1.f);

    // Retrigger during the decay and during the sustain: also from where it is.
    for (int i = 0; i < 2000; ++i) env.next(shape);
    CHECK(env.stage() == Adsr::Stage::Decay);
    const float inDecay = env.level();
    env.gateOn();
    CHECK(env.next(shape) >= inDecay);
    for (int i = 0; i < 40000; ++i) env.next(shape);
    CHECK(env.stage() == Adsr::Stage::Sustain);
    env.gateOn();
    CHECK(env.stage() == Adsr::Stage::Attack);
    CHECK(env.next(shape) >= 0.5f);

    // reset() is the only thing that drops straight to silence.
    env.reset();
    CHECK(env.level() == 0.f);
    CHECK_FALSE(env.active());
    CHECK(env.next(shape) == 0.f);
}

TEST_CASE("ADSR legato leaves a held envelope alone and restarts a released one") {
    AdsrShape shape;
    shape.set(0.05f, 0.2f, 0.5f, 0.5f, kSr);

    // Held in each of the three held stages: nothing changes.
    for (int at : {1000, 5000, 40000}) {
        Adsr a, b;
        a.gateOn();
        b.gateOn();
        for (int i = 0; i < at; ++i) {
            a.next(shape);
            b.next(shape);
        }
        const Adsr::Stage before = a.stage();
        a.gateOn(true);
        CHECK(a.stage() == before);
        int different = 0;
        for (int i = 0; i < 20000; ++i)
            if (a.next(shape) != b.next(shape)) ++different;
        CHECK(different == 0);
    }

    // Releasing: legato has nothing to tie to, so it attacks, from the current level.
    Adsr env;
    env.gateOn();
    for (int i = 0; i < 40000; ++i) env.next(shape);
    env.gateOff();
    for (int i = 0; i < 3000; ++i) env.next(shape);
    const float mid = env.level();
    env.gateOn(true);
    CHECK(env.stage() == Adsr::Stage::Attack);
    CHECK(env.next(shape) >= mid);

    // Idle: a legato gate starts the note.
    Adsr idle;
    idle.gateOn(true);
    CHECK(idle.stage() == Adsr::Stage::Attack);

    // gateOff twice does not restart the release; gateOff when idle does nothing.
    Adsr twice;
    twice.gateOn();
    for (int i = 0; i < 40000; ++i) twice.next(shape);
    twice.gateOff();
    for (int i = 0; i < 12000; ++i) twice.next(shape);
    twice.gateOff();
    const int rest = stepsWhile(twice, shape, Adsr::Stage::Release);
    CHECK(std::abs(rest - 12000) <= 150);
    Adsr never;
    never.gateOff();
    CHECK_FALSE(never.active());
}

TEST_CASE("ADSR follows a moved sustain control without a step") {
    AdsrShape shape;
    shape.set(0.01f, 0.5f, 0.2f, 0.3f, kSr);
    Adsr env;
    env.gateOn();
    for (int i = 0; i < 6000; ++i) env.next(shape);  // mid-decay, level above 0.2
    CHECK(env.stage() == Adsr::Stage::Decay);
    float prev = env.level();
    shape.set(0.01f, 0.5f, 0.9f, 0.3f, kSr);  // sustain raised past the envelope
    float biggestStep = 0.f;
    for (int i = 0; i < 4800; ++i) {
        const float v = env.next(shape);
        biggestStep = std::fmax(biggestStep, std::fabs(v - prev));
        prev = v;
    }
    CHECK(biggestStep < 0.01f);
    CHECK(env.level() == doctest::Approx(0.9f).epsilon(1e-3));
    shape.set(0.01f, 0.5f, 0.4f, 0.3f, kSr);  // and lowered while held
    for (int i = 0; i < 4800; ++i) {
        const float v = env.next(shape);
        biggestStep = std::fmax(biggestStep, std::fabs(v - prev));
        prev = v;
    }
    CHECK(biggestStep < 0.01f);
    CHECK(env.level() == doctest::Approx(0.4f).epsilon(1e-3));
}

TEST_CASE("ADSR at a control rate keeps its times") {
    // The same envelope stepped once every 16 samples.
    AdsrShape shape;
    shape.set(0.1f, 0.3f, 0.5f, 0.2f, kSr / 16.f);
    Adsr env;
    env.gateOn();
    CHECK(stepsWhile(env, shape, Adsr::Stage::Attack) == doctest::Approx(300).epsilon(0.02));
    CHECK(stepsWhile(env, shape, Adsr::Stage::Decay) == doctest::Approx(900).epsilon(0.02));
    env.gateOff();
    CHECK(stepsWhile(env, shape, Adsr::Stage::Release) == doctest::Approx(600).epsilon(0.02));
    // A time shorter than one step is one step.
    shape.set(0.f, 0.f, 0.5f, 0.f, kSr);
    Adsr quick;
    quick.gateOn();
    CHECK(quick.next(shape) == 1.f);
    quick.next(shape);
    quick.next(shape);
    quick.gateOff();
    CHECK(quick.next(shape) == 0.f);
}

TEST_CASE("LFO shapes, rate, and phase") {
    Lfo lfo;
    for (LfoShape shape : {LfoShape::Sine, LfoShape::Triangle, LfoShape::Saw, LfoShape::Square, LfoShape::SampleHold}) {
        lfo.reset();
        lfo.setShape(shape);
        lfo.setRate(5.f, kSr);
        float lo = 1.f, hi = -1.f;
        double sum = 0.0;
        int wraps = 0;
        float lastPhase = 0.f;
        for (int i = 0; i < 480000; ++i) {
            const float v = lfo.next();
            lo = std::fmin(lo, v);
            hi = std::fmax(hi, v);
            sum += (double)v;
            if (lfo.phase() < lastPhase) ++wraps;
            lastPhase = lfo.phase();
        }
        CAPTURE((int)shape);
        // The sine polynomial can land one float step outside +-1.
        CHECK(lo >= -1.000001f);
        CHECK(hi <= 1.000001f);
        CHECK(wraps == doctest::Approx(50).epsilon(0.021));
        if (shape != LfoShape::SampleHold) {
            CHECK(lo < -0.99f);
            CHECK(hi > 0.99f);
            CHECK(std::fabs(sum / 480000.0) < 0.01);
        }
    }

    // Starting points.
    lfo.reset();
    lfo.setShape(LfoShape::Sine);
    CHECK(lfo.value() == doctest::Approx(0.f).epsilon(1e-6));
    lfo.setShape(LfoShape::Triangle);
    CHECK(lfo.value() == doctest::Approx(0.f).epsilon(1e-6));
    lfo.setShape(LfoShape::Saw);
    CHECK(lfo.value() == -1.f);
    lfo.setShape(LfoShape::Square);
    CHECK(lfo.value() == 1.f);
    lfo.setPhase(0.25f);
    lfo.setShape(LfoShape::Sine);
    CHECK(lfo.value() == doctest::Approx(1.f).epsilon(1e-5));
    lfo.setShape(LfoShape::Triangle);
    CHECK(lfo.value() == doctest::Approx(1.f).epsilon(1e-5));
    lfo.setPhase(7.75f);
    CHECK(lfo.phase() == doctest::Approx(0.75f));
    CHECK(lfo.value() == doctest::Approx(-1.f).epsilon(1e-5));
}

TEST_CASE("LFO sample-and-hold holds for a cycle, then moves, repeatably") {
    Lfo a, b;
    a.reset(0.f, 42);
    b.reset(0.f, 42);
    a.setShape(LfoShape::SampleHold);
    b.setShape(LfoShape::SampleHold);
    a.setRate(10.f, 1000.f);  // 100 steps per cycle
    b.setRate(10.f, 1000.f);
    int changes = 0, mismatches = 0;
    float prev = a.value();
    for (int i = 0; i < 10000; ++i) {
        const float v = a.next();
        if (v != b.next()) ++mismatches;
        if (v != prev) ++changes;
        prev = v;
    }
    CHECK(mismatches == 0);
    CHECK(changes >= 97);
    CHECK(changes <= 101);
}

TEST_CASE("tempo sync helpers") {
    CHECK(beatsToSeconds(1.0, 120.0) == doctest::Approx(0.5));
    CHECK(beatsToSeconds(0.75, 90.0) == doctest::Approx(0.5));
    CHECK(tempoSyncHz(120.0, 1.0) == doctest::Approx(2.f));
    CHECK(tempoSyncHz(120.0, 4.0) == doctest::Approx(0.5f));
    CHECK(tempoSyncHz(90.0, 0.25) == doctest::Approx(6.f));
    CHECK(beatPhase(0.0, 4.0) == 0.f);
    CHECK(beatPhase(1.0, 4.0) == doctest::Approx(0.25f));
    CHECK(beatPhase(9.0, 4.0) == doctest::Approx(0.25f));
    CHECK(beatPhase(-1.0, 4.0) == doctest::Approx(0.75f));

    // An LFO at the synced rate, started on the beat, stays near the beat. Its float phase
    // drifts by up to a few hundredths of a cycle over 20 seconds at so slow a rate, which
    // is why a tape-locked LFO takes its phase from beatPhase() every block.
    Lfo lfo;
    lfo.reset();
    lfo.setShape(LfoShape::Saw);
    const double bpm = 97.0;
    lfo.setRate(tempoSyncHz(bpm, 2.0), kSr);
    const int frames = 48000 * 20;
    for (int i = 0; i < frames; ++i) lfo.next();
    const double beat = (double)frames / 48000.0 * bpm / 60.0;
    float diff = std::fabs(lfo.phase() - beatPhase(beat, 2.0));
    if (diff > 0.5f) diff = 1.f - diff;
    CHECK(diff < 0.05f);
    lfo.setPhase(beatPhase(beat, 2.0));
    CHECK(lfo.phase() == doctest::Approx(beatPhase(beat, 2.0)));
}

TEST_CASE("one-pole smoother and linear ramp") {
    OnePoleSmoother s;
    s.setTime(0.01f, kSr);
    s.snap(0.f);
    s.setTarget(1.f);
    for (int i = 0; i < 480; ++i) s.next();  // one time constant
    CHECK(s.value() == doctest::Approx(1.0 - std::exp(-1.0)).epsilon(0.005));
    CHECK_FALSE(s.settled());
    for (int i = 0; i < 48000; ++i) s.next();
    CHECK(s.settled());
    CHECK(s.value() == doctest::Approx(1.f).epsilon(1e-5));
    s.snap(0.25f);
    CHECK(s.value() == 0.25f);
    CHECK(s.target() == 0.25f);
    CHECK(s.next() == 0.25f);
    s.setTime(0.f, kSr);  // no smoothing
    s.setTarget(0.9f);
    CHECK(s.next() == 0.9f);

    LinearRamp r;
    r.snap(0.2f);
    CHECK(r.next() == 0.2f);
    CHECK_FALSE(r.moving());
    r.setTarget(1.f, 64);
    CHECK(r.moving());
    float prev = 0.2f;
    for (int i = 0; i < 63; ++i) {
        const float v = r.next();
        CHECK(v - prev == doctest::Approx(0.8f / 64.f).epsilon(1e-3));
        prev = v;
    }
    CHECK(r.next() == 1.f);  // lands exactly
    CHECK_FALSE(r.moving());
    CHECK(r.next() == 1.f);
    r.setTarget(0.5f, 0);  // no steps: jump
    CHECK(r.value() == 0.5f);
}
