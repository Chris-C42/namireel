// SPDX-License-Identifier: GPL-3.0-or-later
// nami.sluice: where the filter's peak sits, what resonance and drive do, the follower and
// the wobble, and what it publishes.
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "doctest.h"
#include "dsp/denormal.h"
#include "engines/fx/sluice.h"
#include "fx_test_util.h"

using namespace nr;
using namespace nrtest;

namespace {

// Low-pass, wet only, clean, nothing moving the cutoff.
void clean(Sluice& s) {
    s.setParam(Sluice::kCutoff, 0.5f);
    s.setParam(Sluice::kResonance, 0.f);
    s.setParam(Sluice::kFollow, 0.5f);
    s.setParam(Sluice::kDrive, 0.f);
    s.setParam(Sluice::kKind, 0.f);
    s.setParam(Sluice::kSpeed, 0.4f);
    s.setParam(Sluice::kWobble, 0.f);
    s.setParam(Sluice::kMix, 1.f);
}

double knobHz(float v) { return 40.0 * std::pow(450.0, (double)v); }

// The filter's magnitude response from a small click: power spectrum of 1.36 s of output.
std::vector<double> response(Sluice& s, int& n) {
    n = 65536;
    Stereo io = silence(n);
    io.l[0] = io.r[0] = 0.01f;  // small, so the saturators stay out of it
    process(s, io);
    return powerSpectrum(io.l, 0, (size_t)n, false);  // an impulse response: no window
}

double peakHz(const std::vector<double>& p, int n, double* peakPow = nullptr) {
    size_t best = 2;
    for (size_t k = 2; k < p.size(); ++k)
        if (p[k] > p[best]) best = k;
    if (peakPow) *peakPow = p[best];
    return (double)best * kFs / n;
}

}  // namespace

TEST_CASE("Sluice: module info") {
    const ModuleInfo& info = Sluice::moduleInfo();
    CHECK(std::string(info.id) == "nami.sluice");
    CHECK(std::string(info.name) == "Sluice");
    const char* ids[8] = {"cutoff", "resonance", "follow", "drive", "kind", "speed", "wobble", "mix"};
    for (int i = 0; i < 8; ++i) {
        REQUIRE(paramAt(info, i));
        CHECK(std::string(paramAt(info, i)->id) == ids[i]);
    }
    CHECK(paramAt(info, Sluice::kKind)->steps == 4);
    CHECK(paramAt(info, Sluice::kFollow)->bipolar);
    CHECK(shownValue(*paramAt(info, Sluice::kCutoff), 0.f) == doctest::Approx(40.0));
    CHECK(shownValue(*paramAt(info, Sluice::kCutoff), 1.f) == doctest::Approx(18000.0));
}

TEST_CASE("Sluice: the resonant peak sits on the cutoff") {
    enableFlushToZero();
    for (float v : {0.15f, 0.35f, 0.5f, 0.65f, 0.85f}) {
        Sluice s;
        clean(s);
        s.setParam(Sluice::kCutoff, v);
        s.setParam(Sluice::kResonance, 0.8f);
        int n = 0;
        const std::vector<double> p = response(s, n);
        const double at = peakHz(p, n), want = knobHz(v);
        std::printf("Sluice cutoff %.2f (shows %.0f Hz): peak at %.1f Hz\n", (double)v, want, at);
        CAPTURE(v);
        CHECK(at == doctest::Approx(want).epsilon(0.05));
        CHECK(s.cutoffHz() == doctest::Approx((float)want).epsilon(0.002));
    }
}

TEST_CASE("Sluice: resonance raises the peak; the pass band is evened out") {
    enableFlushToZero();
    double lastPeak = 0.0;
    double noiseRms[5];
    int k = 0;
    for (float r : {0.f, 0.25f, 0.5f, 0.75f, 1.f}) {
        Sluice s;
        clean(s);
        s.setParam(Sluice::kResonance, r);
        int n = 0;
        const std::vector<double> p = response(s, n);
        double pow = 0.0;
        peakHz(p, n, &pow);
        const double peakDb = 10.0 * std::log10(pow / p[(size_t)(100.0 * n / kFs)]);  // against 100 Hz
        // Loudness of noise through it.
        Sluice t;
        clean(t);
        t.setParam(Sluice::kResonance, r);
        Stereo io = silence(48000);
        addNoise(io, 0, 48000, 0.3f, 6, true);
        process(t, io);
        noiseRms[k++] = rms(io.l, 9600, 48000);
        std::printf("Sluice resonance %.2f (Q %.1f): peak %.1f dB above the pass band, noise rms %.4f\n", (double)r, (double)s.q(),
                    peakDb, noiseRms[k - 1]);
        CHECK(pow > lastPeak);
        lastPeak = pow;
    }
    // Level-compensated: white noise through any resonance stays within 4 dB of the open filter.
    for (int i = 1; i < 5; ++i) CHECK(std::fabs(20.0 * std::log10(noiseRms[i] / noiseRms[0])) < 4.0);
}

TEST_CASE("Sluice: the four kinds") {
    enableFlushToZero();
    double at[4][3];  // response at 80 Hz, at the cutoff (849 Hz), at 10 kHz
    for (int kind = 0; kind < 4; ++kind) {
        Sluice s;
        clean(s);
        s.setParam(Sluice::kKind, (float)kind / 3.f);
        s.setParam(Sluice::kResonance, 0.3f);
        int n = 0;
        const std::vector<double> p = response(s, n);
        const double fc = knobHz(0.5f);
        at[kind][0] = 10.0 * std::log10(p[(size_t)(80.0 * n / kFs)]);
        at[kind][1] = 10.0 * std::log10(p[(size_t)(fc * n / kFs)]);
        at[kind][2] = 10.0 * std::log10(p[(size_t)(10000.0 * n / kFs)]);
        std::printf("Sluice kind %d: %.1f dB at 80 Hz, %.1f at the cutoff, %.1f at 10 kHz\n", kind, at[kind][0], at[kind][1],
                    at[kind][2]);
    }
    CHECK(at[0][0] > at[0][2] + 30.0);  // low-pass
    CHECK(at[2][2] > at[2][0] + 30.0);  // high-pass
    CHECK(at[1][1] > at[1][0] + 10.0);  // band-pass
    CHECK(at[1][1] > at[1][2] + 10.0);
    CHECK(at[3][1] < at[3][0] - 20.0);  // notch
    CHECK(at[3][1] < at[3][2] - 20.0);
}

TEST_CASE("Sluice: follow moves the cutoff with the input's level") {
    enableFlushToZero();
    auto cutoffFor = [](float follow, float level) {
        Sluice s;
        clean(s);
        s.setParam(Sluice::kCutoff, 0.4f);
        s.setParam(Sluice::kFollow, follow);
        Stereo io = silence(24000);
        addNoise(io, 0, 24000, level, 7, true);
        process(s, io);
        LiveState live;
        s.publish(live);
        return std::make_pair((double)s.cutoffHz(), (double)live.v[Sluice::kLiveEnvelope]);
    };
    const auto quietUp = cutoffFor(1.f, 0.01f), loudUp = cutoffFor(1.f, 0.6f);
    const auto quietDown = cutoffFor(0.f, 0.01f), loudDown = cutoffFor(0.f, 0.6f);
    const auto none = cutoffFor(0.5f, 0.6f);
    std::printf("Sluice follow: up %.0f -> %.0f Hz, down %.0f -> %.0f Hz (quiet -> loud), none %.0f Hz; envelope %.2f / %.2f\n",
                quietUp.first, loudUp.first, quietDown.first, loudDown.first, none.first, quietUp.second, loudUp.second);
    CHECK(loudUp.first > 4.0 * quietUp.first);
    CHECK(loudDown.first < 0.25 * quietDown.first);
    CHECK(none.first == doctest::Approx(knobHz(0.4f)).epsilon(0.002));
    CHECK(loudUp.second > quietUp.second + 0.4);
    CHECK(loudUp.second <= 1.0);
}

TEST_CASE("Sluice: drive adds harmonics, not level") {
    enableFlushToZero();
    for (float amp : {0.05f, 0.25f, 0.7f}) {
        double lastH = -1.0, level0 = 0.0;
        for (float d : {0.f, 0.25f, 0.5f, 0.75f, 1.f}) {
            Sluice s;
            clean(s);
            s.setParam(Sluice::kCutoff, 1.f);
            s.setParam(Sluice::kDrive, d);
            Stereo io = silence(48000);
            addSine(io, 220.0, amp);
            process(s, io);
            const double h = harmonicRatio(io.l, 24000, 48000, 220.0), level = rms(io.l, 24000, 48000);
            if (d == 0.f) level0 = level;
            const double db = 20.0 * std::log10(level / level0);
            std::printf("Sluice, sine at %.2f, drive %.2f: harmonics %.3f of the fundamental, level %+.2f dB\n", (double)amp,
                        (double)d, h, db);
            CAPTURE(amp);
            CAPTURE(d);
            CHECK(h > lastH);
            CHECK(std::fabs(db) < 3.0);
            lastH = h;
        }
        CHECK(lastH > 0.2);  // wrecked
    }
}

TEST_CASE("Sluice: wobble's synced steps follow the tempo") {
    enableFlushToZero();
    struct Case {
        float knob;
        double bpm, hz;
    };
    const Case cases[] = {{0.62f, 120.0, 1.0}, {0.70f, 120.0, 2.0}, {0.70f, 90.0, 1.5}, {0.78f, 120.0, 4.0}};
    for (const Case& c : cases) {
        Sluice s;
        clean(s);
        s.setParam(Sluice::kWobble, c.knob);
        HostClock clock;
        clock.bpm = c.bpm;
        // Count the LFO's rising zero crossings over 4 s, through what is published.
        Stereo io = silence(kBlock);
        LiveState live;
        float last = 0.f;
        int ups = 0;
        for (int b = 0; b < 4 * 48000 / kBlock; ++b) {
            addNoise(io, 0, kBlock, 0.1f, (uint32_t)b + 1u, true);
            s.process(io.l.data(), io.r.data(), kBlock, clock);
            s.publish(live);
            const float v = live.v[Sluice::kLiveWobble];
            if (b > 10 && last < 0.f && v >= 0.f) ++ups;
            last = v;
        }
        std::printf("Sluice wobble %.2f at %.0f bpm: %d cycles in 4 s (expect %.0f)\n", (double)c.knob, c.bpm, ups, 4.0 * c.hz);
        CAPTURE(c.knob);
        CHECK(std::abs(ups - (int)std::lround(4.0 * c.hz)) <= 1);
    }
    // Locked to the tape: with the tape playing, the phase is the tape's beat.
    Sluice s;
    clean(s);
    s.setParam(Sluice::kWobble, 0.70f);  // a quarter note
    Stereo io = silence(kBlock);
    LiveState live;
    double beat = 17.3;
    for (int b = 0; b < 2000; ++b) {
        HostClock clock;
        clock.bpm = 120.0;
        clock.playing = true;
        clock.beat = beat;
        addNoise(io, 0, kBlock, 0.1f, 3, true);
        s.process(io.l.data(), io.r.data(), kBlock, clock);
        beat += 2.0 * kBlock / 48000.0;
    }
    s.publish(live);
    double want = beat - 16.0 / 48000.0 * 2.0;  // the last tick was up to a period before the end
    want -= std::floor(want);
    const double err = std::fabs(fx::wrapHalf(live.v[Sluice::kLiveWobblePhase] - (float)want));
    CHECK(err < 0.02);
}

TEST_CASE("Sluice: publishes what its scene needs") {
    enableFlushToZero();
    Sluice s;
    clean(s);
    s.setParam(Sluice::kResonance, 0.7f);
    s.setParam(Sluice::kDrive, 0.4f);
    Stereo io = silence(24000);
    addNoise(io, 0, 24000, 0.3f, 2, true);
    process(s, io);
    LiveState live;
    s.publish(live);
    CHECK(live.v[Sluice::kLiveCutoff] == doctest::Approx(0.5f).epsilon(0.01));
    CHECK(live.v[Sluice::kLiveResonance] == doctest::Approx(0.7f));
    CHECK(live.v[Sluice::kLiveDrive] == doctest::Approx(0.4f));
    CHECK(live.v[Sluice::kLiveEnvelope] > 0.5f);
    CHECK(live.v[Sluice::kLiveKind] == 0.f);
    CHECK(live.level > 0.05f);
    // The scope is the low-pass response: flat well below the cutoff (a few dB under 0 dB,
    // which reads 0.75, at this resonance), peaking near it (1.4 kHz, near point 69), falling
    // far above it.
    int top = 0;
    for (int k = 0; k < 128; ++k)
        if (live.scope[k] > live.scope[top]) top = k;
    const double topHz = 20.0 * std::pow(1000.0, top / 127.0);
    std::printf("Sluice scope: %.2f at 20 Hz, top %.2f at %.0f Hz, %.2f at 20 kHz\n", (double)live.scope[0],
                (double)live.scope[top], topHz, (double)live.scope[127]);
    CHECK(topHz == doctest::Approx(knobHz(0.5f)).epsilon(0.08));
    CHECK(live.scope[top] > 0.8f);
    CHECK(live.scope[10] > 0.5f);
    CHECK(live.scope[10] < 0.78f);
    CHECK(live.scope[127] < 0.2f);
    for (float v : live.scope) {
        CHECK(v >= 0.f);
        CHECK(v <= 1.f);
    }
}
