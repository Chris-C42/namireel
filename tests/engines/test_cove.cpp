// SPDX-License-Identifier: GPL-3.0-or-later
// nami.cove: echo timing, feedback, the tape behaviours, and what it publishes.
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "doctest.h"
#include "dsp/denormal.h"
#include "engine_test_util.h"
#include "engines/cove.h"

using namespace nr;
using namespace nrtest;

namespace {

// The delay, in samples, that the time control gives at a setting (20 ms .. 1.5 s, exp).
double timeSamples(float v) { return 0.02 * std::pow(75.0, (double)v) * 48000.0; }

// A Cove with the tape behaviours switched off: wet only, no wobble, no spread, the loop
// filters as open as they go. Tests turn on the one thing they are about.
void clean(Cove& c) {
    c.setParam(Cove::kTime, 0.5f);  // 173.2 ms
    c.setParam(Cove::kFeedback, 0.5f);
    c.setParam(Cove::kAge, 0.f);
    c.setParam(Cove::kMix, 1.f);
    c.setParam(Cove::kSync, 0.f);
    c.setParam(Cove::kSpread, 0.f);
    c.setParam(Cove::kLowCut, 0.f);
    c.setParam(Cove::kHold, 0.f);
}

// Adds a Hann-shaped burst of a sine to both channels.
void addBurst(Stereo& s, int at, int length, double hz, float amp) {
    for (int i = 0; i < length && at + i < (int)s.frames(); ++i) {
        const double w = 0.5 - 0.5 * std::cos(2.0 * kTestPi * i / length);
        const float v = amp * (float)(w * std::sin(2.0 * kTestPi * hz * i / 48000.0));
        s.l[(size_t)(at + i)] += v;
        s.r[(size_t)(at + i)] += v;
    }
}

void addNoise(Stereo& s, int at, int length, float amp, uint32_t seed = 1) {
    Rng rng(seed);
    for (int i = 0; i < length && at + i < (int)s.frames(); ++i) {
        const float v = amp * rng.bipolar();
        s.l[(size_t)(at + i)] += v;
        s.r[(size_t)(at + i)] += v;
    }
}

void addSine(Stereo& s, double hz, float amp) {
    for (size_t i = 0; i < s.frames(); ++i) {
        const float v = amp * (float)std::sin(2.0 * kTestPi * hz * (double)i / 48000.0);
        s.l[i] += v;
        s.r[i] += v;
    }
}

// Where a single-sample click at frame 100 comes back for the first time.
int firstEcho(Cove& c, const HostClock& clock, int frames) {
    Stereo io = silence(frames);
    io.l[100] = io.r[100] = 0.5f;
    process(c, io, clock);
    int best = 0;
    for (int i = 0; i < frames; ++i)
        if (std::fabs(io.l[(size_t)i]) > std::fabs(io.l[(size_t)best])) best = i;
    return best - 100;
}

float biggestStep(const std::vector<float>& x, size_t from, size_t to) {
    float worst = 0.f;
    for (size_t i = from + 1; i < to && i < x.size(); ++i) worst = std::fmax(worst, std::fabs(x[i] - x[i - 1]));
    return worst;
}

}  // namespace

TEST_CASE("Cove: module info") {
    const ModuleInfo& info = Cove::moduleInfo();
    CHECK(std::string(info.id) == "nami.cove");
    CHECK(std::string(info.name) == "Cove");
    CHECK(info.kind == ModuleKind::Effect);
    CHECK(info.pageCount == 1);
    const char* ids[8] = {"time", "feedback", "age", "mix", "sync", "spread", "lowcut", "hold"};
    for (int i = 0; i < 8; ++i) {
        REQUIRE(paramAt(info, i));
        CHECK(std::string(paramAt(info, i)->id) == ids[i]);
    }
    CHECK(paramAt(info, Cove::kSync)->steps == 7);
    CHECK(paramAt(info, Cove::kHold)->steps == 2);
    Cove c;
    CHECK(&c.info() == &info);
}

TEST_CASE("Cove: the repeat comes back when the time control says") {
    for (float v : {0.f, 0.25f, 0.5f, 0.68f, 1.f}) {
        Cove c;
        clean(c);
        c.setParam(Cove::kTime, v);
        const int at = firstEcho(c, HostClock(), 96000);
        CAPTURE(v);
        CHECK(std::abs(at - (int)std::lround(timeSamples(v))) <= 3);  // the loop filters add a sample or two
    }
    // The published time is the control's own scale.
    Cove c;
    clean(c);
    c.setParam(Cove::kTime, 0.3f);
    Stereo io = silence(640);
    process(c, io);
    LiveState live;
    c.publish(live);
    CHECK(live.v[Cove::kLiveTime] == doctest::Approx(0.3f).epsilon(0.002));
}

TEST_CASE("Cove: feedback sets how fast the repeats die away") {
    const int delay = (int)std::lround(timeSamples(0.5f));
    auto echoes = [&](float feedback, double* out, int count) {
        Cove c;
        clean(c);
        c.setParam(Cove::kFeedback, feedback);
        Stereo io = silence(delay * (count + 1));
        addBurst(io, 0, 240, 1000.0, 0.2f);
        process(c, io);
        for (int k = 0; k < count; ++k)
            out[k] = toneAmplitude(io.l, (size_t)((k + 1) * delay), (size_t)((k + 1) * delay + 240), 1000.0);
    };
    double half[4], none[4];
    echoes(0.5f, half, 4);
    echoes(0.f, none, 4);
    std::printf("echo levels at feedback 0.5: %.4f %.4f %.4f %.4f\n", half[0], half[1], half[2], half[3]);
    // The first repeat is the burst itself, near enough (wet only, low level). A Hann burst
    // of 0.2 reads as 0.15 under the measurement's own Hann window.
    CHECK(half[0] == doctest::Approx(0.15).epsilon(0.03));
    // Each later one is the loop gain down: 1.08 * 0.5.
    for (int k = 1; k < 4; ++k) CHECK(half[k] / half[k - 1] == doctest::Approx(0.54).epsilon(0.04));
    // No feedback: one repeat and no more.
    CHECK(none[0] == doctest::Approx(half[0]).epsilon(0.01));
    CHECK(none[1] < 1e-6);
    CHECK(none[2] < 1e-6);
}

TEST_CASE("Cove: full feedback sings on its own but stays bounded") {
    enableFlushToZero();
    for (float age : {0.f, 0.5f, 1.f}) {
        Cove c;
        clean(c);
        c.setParam(Cove::kFeedback, 1.f);
        c.setParam(Cove::kAge, age);
        c.setParam(Cove::kTime, 0.3f);
        Stereo io = silence(48000 * 40);
        addNoise(io, 0, 4800, 0.5f);
        process(c, io);
        const float early = peak(io, 48000, 96000), late = peak(io, 48000 * 39, 48000 * 40);
        std::printf("age %.1f, feedback at the top: level after 1 s %.3f, after 39 s %.3f\n", (double)age, (double)early, (double)late);
        CAPTURE(age);
        CHECK(allFinite(io));
        CHECK(late > 0.05f);       // it has not died away...
        CHECK(peak(io) < 1.6f);    // ...nor run off
        LiveState live;
        c.publish(live);
        CHECK(live.v[Cove::kLiveLoop] > 0.05f);
        CHECK(live.v[Cove::kLiveLoop] <= 1.f);
    }
    // Just under unity it does die away.
    Cove c;
    clean(c);
    c.setParam(Cove::kFeedback, 0.85f);  // loop gain 0.92
    c.setParam(Cove::kTime, 0.1f);
    Stereo io = silence(48000 * 20);
    addNoise(io, 0, 4800, 0.5f);
    process(c, io);
    CHECK(peak(io, 48000 * 19, 48000 * 20) < 1e-4f);
}

TEST_CASE("Cove: mix") {
    // Fully dry: the input, bit for bit.
    Cove dry;
    clean(dry);
    dry.setParam(Cove::kMix, 0.f);
    Stereo io = silence(48000);
    addNoise(io, 0, 48000, 0.9f, 5);
    const Stereo in = io;
    process(dry, io);
    CHECK(io.sameAs(in));

    // Fully wet: nothing until the first repeat.
    Cove wet;
    clean(wet);
    const int delay = (int)std::lround(timeSamples(0.5f));
    Stereo w = silence(48000);
    addNoise(w, 0, 2400, 0.5f, 6);
    process(wet, w);
    CHECK(peak(w, 0, (size_t)delay - 8) == 0.f);
    CHECK(peak(w, (size_t)delay, (size_t)delay + 2400) > 0.2f);

    // Half way: equal power, both present.
    Cove half;
    clean(half);
    half.setParam(Cove::kMix, 0.5f);
    Stereo h = silence(48000);
    addBurst(h, 0, 2400, 1000.0, 0.2f);
    process(half, h);
    const double d = toneAmplitude(h.l, 0, 2400, 1000.0), e = toneAmplitude(h.l, (size_t)delay, (size_t)delay + 2400, 1000.0);
    CHECK(d == doctest::Approx(0.15 * std::sqrt(0.5)).epsilon(0.03));
    CHECK(e == doctest::Approx(0.15 * std::sqrt(0.5)).epsilon(0.05));

    // Moving the mix while sound passes is a ramp, not a step.
    Cove moving;
    clean(moving);
    moving.setParam(Cove::kTime, 0.9f);  // nearly a second: no repeat arrives during this test
    moving.setParam(Cove::kMix, 0.f);
    Stereo s = silence(9600);
    addSine(s, 220.0, 0.5f);
    Stereo first = s;
    first.l.resize(4800);
    first.r.resize(4800);
    process(moving, first);
    const float normal = biggestStep(first.l, 0, 4800);
    moving.setParam(Cove::kMix, 1.f);
    Stereo second = silence(4800);
    for (size_t i = 0; i < 4800; ++i) second.l[i] = second.r[i] = s.l[4800 + i];
    process(moving, second);
    CHECK(biggestStep(second.l, 0, 4800) < 1.3f * normal);
    CHECK(std::fabs(second.l[0] - first.l.back()) < 1.3f * normal);
    CHECK(peak(second, 4000, 4800) < 0.03f);  // dry is all but gone, and the echo is not due yet
}

TEST_CASE("Cove: changing the time bends the pitch and never clicks") {
    Cove c;
    clean(c);
    c.setParam(Cove::kFeedback, 0.f);
    Stereo io = silence(48000 * 9);
    addSine(io, 440.0, 0.5f);
    const float normal = (float)(2.0 * kTestPi * 440.0 / 48000.0 * 0.5);
    LiveState live;
    // Let it settle, then lengthen the delay (173 ms -> 411 ms), then shorten it (-> 73 ms).
    Stereo a = silence(48000), b = silence(48000 * 4), d = silence(48000 * 4);
    for (size_t i = 0; i < a.frames(); ++i) a.l[i] = a.r[i] = io.l[i];
    for (size_t i = 0; i < b.frames(); ++i) b.l[i] = b.r[i] = io.l[48000 + i];
    for (size_t i = 0; i < d.frames(); ++i) d.l[i] = d.r[i] = io.l[48000 * 5 + i];
    process(c, a);
    CHECK(crossingHz(a.l, 24000, 48000) == doctest::Approx(440.0).epsilon(0.0002));

    c.setParam(Cove::kTime, 0.7f);
    process(c, b);
    // The head backs away from the tape: the pitch drops a long way, then comes back.
    const double during = crossingHz(b.l, 2400, 7200);
    std::printf("lengthening the delay: %.0f Hz during the move (440 Hz in)\n", during);
    CHECK(during < 220.0);
    CHECK(during > 20.0);
    CHECK(crossingHz(b.l, 48000 * 3, 48000 * 4) == doctest::Approx(440.0).epsilon(0.0002));
    CHECK(biggestStep(b.l, 0, b.frames()) < 1.2f * normal);  // slower than normal, so smaller steps
    CHECK(std::fabs(b.l[0] - a.l.back()) < 1.2f * normal);
    c.publish(live);
    CHECK(live.v[Cove::kLiveTime] == doctest::Approx(0.7f).epsilon(0.002));
    // It arrives at exactly the new time: a click sent now comes back when it should.
    {
        Cove probe;
        clean(probe);
        probe.setParam(Cove::kTime, 0.7f);
        CHECK(std::abs(firstEcho(probe, HostClock(), 48000) - (int)std::lround(timeSamples(0.7f))) <= 3);
    }

    c.setParam(Cove::kTime, 0.3f);
    process(c, d);
    // The head runs to catch up: up to three times speed.
    const double up = crossingHz(d.l, 480, 2400);
    std::printf("shortening the delay: %.0f Hz during the move\n", up);
    CHECK(up > 660.0);
    CHECK(up < 1400.0);
    CHECK(crossingHz(d.l, 48000 * 3, 48000 * 4) == doctest::Approx(440.0).epsilon(0.0002));
    CHECK(biggestStep(d.l, 0, d.frames()) < 3.3f * normal);  // three times speed, three times the slope
    CHECK(std::fabs(d.l[0] - b.l.back()) < 3.3f * normal);
    c.publish(live);
    CHECK(live.v[Cove::kLiveTime] == doctest::Approx(0.3f).epsilon(0.002));
}

TEST_CASE("Cove: sync takes the time from the tempo") {
    struct Case {
        int sync;
        double bpm;
        int expect;  // samples
    };
    const Case cases[] = {
        {1, 120.0, 6000},   // 1/16
        {2, 120.0, 12000},  // 1/8
        {3, 120.0, 18000},  // 1/8 dotted
        {4, 120.0, 24000},  // 1/4
        {5, 120.0, 36000},  // 1/4 dotted
        {6, 120.0, 48000},  // 1/2
        {4, 90.0, 32000},
        {2, 97.0, 14845},
        {6, 40.0, 72000},   // 3 s does not fit: halved to 1.5 s
        {6, 50.0, 115200},  // 2.4 s fits
    };
    for (const Case& k : cases) {
        Cove c;
        clean(c);
        c.setParam(Cove::kSync, (float)k.sync / 6.f);
        c.setParam(Cove::kTime, 0.f);  // ignored while synced
        HostClock clock;
        clock.bpm = k.bpm;
        CAPTURE(k.sync);
        CAPTURE(k.bpm);
        CHECK(std::abs(firstEcho(c, clock, 48000 * 3) - k.expect) <= 3);
    }
    // Back to free: the control is in charge again.
    Cove c;
    clean(c);
    c.setParam(Cove::kSync, 0.f);
    c.setParam(Cove::kTime, 0.2f);
    HostClock clock;
    clock.bpm = 200.0;
    CHECK(std::abs(firstEcho(c, clock, 48000) - (int)std::lround(timeSamples(0.2f))) <= 3);
    // A silly tempo does no harm.
    Cove odd;
    clean(odd);
    odd.setParam(Cove::kSync, 1.f);
    clock.bpm = 0.0;
    Stereo io = silence(4800);
    addNoise(io, 0, 4800, 0.5f);
    process(odd, io, clock);
    clock.bpm = std::nan("");
    process(odd, io, clock);
    clock.bpm = 1e9;
    process(odd, io, clock);
    CHECK(allFinite(io));
}

TEST_CASE("Cove: age dulls, wobbles, and squashes") {
    const int delay = (int)std::lround(timeSamples(0.68f));
    // Dulls: the same noise burst comes back with far less top.
    double bright[2];
    int k = 0;
    for (float age : {0.f, 1.f}) {
        Cove c;
        clean(c);
        c.setParam(Cove::kTime, 0.68f);
        c.setParam(Cove::kAge, age);
        Stereo io = silence(48000);
        addNoise(io, 0, 4800, 0.3f, 9);
        process(c, io);
        bright[k++] = brightness(io.l, (size_t)delay, (size_t)delay + 4800, 4000.0);
    }
    std::printf("first repeat of a noise burst, share of energy above 4 kHz: age 0 %.3f, age 1 %.3f\n", bright[0], bright[1]);
    CHECK(bright[1] < 0.5 * bright[0]);

    // Squashes: a loud low tone comes back much lower from a worn tape, a quiet one about
    // the same. (200 Hz is well under the loop's low-pass at any age.)
    auto comesBack = [&](float age, float amp) {
        Cove c;
        clean(c);
        c.setParam(Cove::kTime, 0.68f);
        c.setParam(Cove::kAge, age);
        Stereo io = silence(48000);
        addBurst(io, 0, 4800, 200.0, amp);
        process(c, io);
        return toneAmplitude(io.l, (size_t)delay, (size_t)delay + 4800, 200.0) / (0.75 * (double)amp);
    };
    const double loudFresh = comesBack(0.f, 0.9f), loudWorn = comesBack(1.f, 0.9f);
    const double softFresh = comesBack(0.f, 0.03f), softWorn = comesBack(1.f, 0.03f);
    std::printf("gain of the first repeat: loud tone %.2f fresh, %.2f worn; quiet tone %.2f fresh, %.2f worn\n", loudFresh, loudWorn,
                softFresh, softWorn);
    CHECK(softFresh == doctest::Approx(1.0).epsilon(0.03));
    CHECK(softWorn == doctest::Approx(1.0).epsilon(0.1));
    CHECK(loudFresh > 0.8);
    CHECK(loudWorn < 0.7 * loudFresh);

    // Wobbles: a steady tone comes back with its pitch wandering.
    auto wander = [&](float age) {
        Cove c;
        clean(c);
        c.setParam(Cove::kTime, 0.68f);
        c.setParam(Cove::kAge, age);
        c.setParam(Cove::kFeedback, 0.f);
        Stereo io = silence(48000 * 6);
        addSine(io, 1000.0, 0.3f);
        process(c, io);
        double lo = 1e9, hi = 0.0;
        for (size_t at = 48000; at + 2400 <= io.frames(); at += 2400) {
            const double hz = crossingHz(io.l, at, at + 2400);
            lo = std::fmin(lo, hz);
            hi = std::fmax(hi, hz);
        }
        return hi / lo;
    };
    const double steady = wander(0.f), worn = wander(1.f), part = wander(0.5f);
    std::printf("pitch wander of a 1 kHz tone through the echo: age 0 %.5f, age 0.5 %.5f, age 1 %.5f\n", steady, part, worn);
    CHECK(steady < 1.0002);
    CHECK(worn > 1.008);
    CHECK(worn < 1.05);
    CHECK(part > steady);
    CHECK(part < worn);
}

TEST_CASE("Cove: low cut thins the repeats") {
    const int delay = (int)std::lround(timeSamples(0.5f));
    double low[2], mid[2];
    int k = 0;
    for (float cut : {0.f, 1.f}) {
        Cove c;
        clean(c);
        c.setParam(Cove::kLowCut, cut);
        Stereo io = silence(48000);
        addBurst(io, 0, 4800, 80.0, 0.2f);
        addBurst(io, 0, 4800, 4000.0, 0.2f);
        process(c, io);
        low[k] = toneAmplitude(io.l, (size_t)delay, (size_t)delay + 4800, 80.0);
        mid[k] = toneAmplitude(io.l, (size_t)delay, (size_t)delay + 4800, 4000.0);
        ++k;
    }
    CHECK(low[1] < 0.15 * low[0]);   // 80 Hz against a 1 kHz high-pass
    CHECK(mid[1] > 0.9 * mid[0]);    // 4 kHz hardly notices
    CHECK(low[0] > 0.09);            // and with the cut at 20 Hz the bass comes back whole
}

TEST_CASE("Cove: spread widens, and at the top the repeats bounce from side to side") {
    const int delay = (int)std::lround(timeSamples(0.5f));
    // No spread: a centred sound stays centred, whatever else is on.
    Cove mono;
    clean(mono);
    mono.setParam(Cove::kAge, 0.8f);
    mono.setParam(Cove::kMix, 0.5f);
    Stereo m = silence(96000);
    addNoise(m, 0, 9600, 0.5f, 3);
    process(mono, m);
    CHECK(m.l == m.r);

    // Full spread.
    Cove pp;
    clean(pp);
    pp.setParam(Cove::kSpread, 1.f);
    pp.setParam(Cove::kFeedback, 0.7f);
    Stereo io = silence(48000);
    addBurst(io, 0, 480, 1000.0, 0.3f);
    process(pp, io);
    const int rightDelay = (int)std::lround(timeSamples(0.5f) * 1.012);
    const size_t e1 = (size_t)delay, e2 = (size_t)(delay + rightDelay), e3 = (size_t)(2 * delay + rightDelay);
    const double l1 = rms(io.l, e1, e1 + 480), r1 = rms(io.r, e1, e1 + 480);
    const double l2 = rms(io.l, e2, e2 + 480), r2 = rms(io.r, e2, e2 + 480);
    const double l3 = rms(io.l, e3, e3 + 480), r3 = rms(io.r, e3, e3 + 480);
    std::printf("ping-pong, L/R level of repeats 1-3: %.4f/%.4f  %.4f/%.4f  %.4f/%.4f\n", l1, r1, l2, r2, l3, r3);
    CHECK(l1 > 0.05);
    CHECK(r1 < 0.01 * l1);
    CHECK(r2 > 0.03);
    CHECK(l2 < 0.01 * r2);
    CHECK(l3 > 0.02);
    CHECK(r3 < 0.01 * l3);

    // Part way: both sides sound, but no longer alike.
    Cove part;
    clean(part);
    part.setParam(Cove::kSpread, 0.5f);
    Stereo p = silence(96000);
    addNoise(p, 0, 9600, 0.5f, 3);
    process(part, p);
    CHECK(p.l != p.r);
    CHECK(rms(p.l, 9600, 96000) > 0.01);
    CHECK(rms(p.r, 9600, 96000) > 0.01);
}

TEST_CASE("Cove: hold freezes the loop") {
    enableFlushToZero();
    const int loop = (int)std::lround(timeSamples(0.5f));  // 8314 samples
    const int total = 48000 * 12;
    Stereo runs[2];
    for (int k = 0; k < 2; ++k) {
        Cove c;
        clean(c);
        c.setParam(Cove::kFeedback, 0.3f);
        Stereo io = silence(total);
        addNoise(io, 0, 7200, 0.5f, 11);
        // The second run also plays into the effect while it is held.
        if (k == 1) addNoise(io, 48000 * 3, 48000, 0.9f, 12);
        Stereo head = io, tail = io;
        head.l.resize(24000);
        head.r.resize(24000);
        tail.l.erase(tail.l.begin(), tail.l.begin() + 24000);
        tail.r.erase(tail.r.begin(), tail.r.begin() + 24000);
        process(c, head);
        c.setParam(Cove::kHold, 1.f);  // half a second in
        process(c, tail);
        runs[k] = head;
        runs[k].append(tail);

        if (k == 0) {
            // It goes round and round without wearing: the same level after ten seconds...
            const double early = rms(runs[0].l, 48000, 48000 + (size_t)loop);
            const double late = rms(runs[0].l, 48000 * 11, 48000 * 11 + (size_t)loop);
            std::printf("held loop: rms %.5f after 1 s, %.5f after 11 s\n", early, late);
            CHECK(early > 0.01);
            CHECK(late == doctest::Approx(early).epsilon(1e-4));
            // ...and the same samples, one loop length apart.
            float worst = 0.f;
            for (size_t i = 96000; i < 144000; ++i)
                worst = std::fmax(worst, std::fabs(runs[0].l[i] - runs[0].l[i + (size_t)loop]));
            CHECK(worst < 1e-5f);

            // Let go: the loop decays again at the feedback setting.
            c.setParam(Cove::kHold, 0.f);
            Stereo after = silence(48000 * 4);
            process(c, after);
            CHECK(rms(after.l, 0, (size_t)loop) > 0.5 * late);                  // no gap, no jump
            CHECK(rms(after.l, 48000 * 3, 48000 * 4) < 1e-4 * late);            // then gone
        }
    }
    // Nothing played while held gets onto the tape: with only the wet signal heard, the two
    // runs are the same from the moment the hold has closed.
    bool same = true;
    for (size_t i = 24000 + 512; i < (size_t)total; ++i)
        if (runs[0].l[i] != runs[1].l[i] || runs[0].r[i] != runs[1].r[i]) same = false;
    CHECK(same);

    // Held from the start, there is nothing to repeat.
    Cove c;
    clean(c);
    c.setParam(Cove::kHold, 1.f);
    Stereo io = silence(96000);
    addNoise(io, 4800, 48000, 0.5f);
    process(c, io);
    CHECK(peak(io, 4800 + 600, 96000) < 1e-6f);
}

TEST_CASE("Cove: sleeps through silence and wakes on the first sample") {
    enableFlushToZero();
    Cove c;
    clean(c);
    c.setParam(Cove::kFeedback, 0.3f);
    const int delay = (int)std::lround(timeSamples(0.5f));

    Stereo io = silence(48000 * 12);
    addBurst(io, 0, 480, 1000.0, 0.3f);
    process(c, io);
    CHECK(peak(io, (size_t)delay, (size_t)delay + 480) > 0.1f);
    // Long after the last audible repeat the output is exactly nothing.
    CHECK(peak(io, 48000 * 10, 48000 * 12) == 0.f);

    // A control moved while asleep is in force at once (and the scene can show it).
    c.setParam(Cove::kTime, 0.6f);
    Stereo gap = silence(640);
    process(c, gap);
    LiveState live;
    c.publish(live);
    CHECK(live.v[Cove::kLiveTime] == doctest::Approx(0.6f).epsilon(0.002));
    CHECK(live.v[Cove::kLiveLoop] == 0.f);
    CHECK(live.level == 0.f);

    // Then a click: it comes back on time, exactly as from a new instance.
    Cove fresh;
    clean(fresh);
    fresh.setParam(Cove::kFeedback, 0.3f);
    fresh.setParam(Cove::kTime, 0.6f);
    Stereo gap2 = silence(640);
    process(fresh, gap2);
    Stereo a = silence(96000), b = silence(96000);
    addBurst(a, 37, 480, 1000.0, 0.3f);  // not on any grid
    addBurst(b, 37, 480, 1000.0, 0.3f);
    process(c, a);
    process(fresh, b);
    const size_t at = (size_t)std::lround(timeSamples(0.6f)) + 37;
    CHECK(peak(a, at, at + 480) > 0.1f);
    float worst = 0.f;
    for (size_t i = 0; i < a.frames(); ++i) worst = std::fmax(worst, std::fabs(a.l[i] - b.l[i]));
    CHECK(worst < 1e-5f);
}

TEST_CASE("Cove: publishes what its scene needs") {
    Cove c;
    c.setParam(Cove::kFeedback, 0.62f);
    c.setParam(Cove::kAge, 0.5f);
    LiveState live;
    c.publish(live);  // before anything has run
    CHECK(live.v[Cove::kLiveLoop] == 0.f);
    CHECK(live.level == 0.f);

    Stereo io = silence(48000);
    addSine(io, 330.0, 0.5f);
    float lastWow = -1.f;
    int wowMoved = 0;
    bool inRange = true, scopeAlive = false;
    float loopSeen = 0.f;
    for (int at = 0; at < 48000; at += kBlock) {
        c.process(&io.l[(size_t)at], &io.r[(size_t)at], kBlock, HostClock());
        c.publish(live);
        const float wow = live.v[Cove::kLiveWow];
        if (!(wow >= 0.f && wow < 1.f)) inRange = false;
        if (wow != lastWow) ++wowMoved;
        lastWow = wow;
        loopSeen = std::fmax(loopSeen, live.v[Cove::kLiveLoop]);
        for (float s : live.scope) {
            if (!(s >= -1.f && s <= 1.f)) inRange = false;
            if (std::fabs(s) > 0.05f) scopeAlive = true;
        }
        if (!(live.level >= 0.f && live.level <= 1.f)) inRange = false;
        if (!(live.v[Cove::kLiveTime] >= 0.f && live.v[Cove::kLiveTime] <= 1.f)) inRange = false;
    }
    CHECK(inRange);
    CHECK(wowMoved > 700);  // it turns with every block
    CHECK(scopeAlive);
    CHECK(loopSeen > 0.2f);
    CHECK(loopSeen <= 1.f);
    CHECK(live.v[Cove::kLiveFeedback] == doctest::Approx(0.62f));
    CHECK(live.v[Cove::kLiveTime] == doctest::Approx(Cove::moduleInfo().pages[0].main[0].def).epsilon(0.002));
    CHECK(live.level > 0.2f);
    // The scope's newest point is the newest output.
    CHECK(live.scope[127] == doctest::Approx(0.5f * (io.l[48000 - 16 - 1] + io.r[48000 - 16 - 1])).epsilon(0.01));
}
