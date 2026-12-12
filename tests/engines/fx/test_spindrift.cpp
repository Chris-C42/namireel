// SPDX-License-Identifier: GPL-3.0-or-later
// nami.spindrift: each interval lands on its pitch, the voices' latency, detune pulls the two
// voices apart, the tail's decay, shimmer climbs, levels, nothing runs away at any setting and
// silence stays silence, a golden render, the same output however the stream is cut, and what it
// publishes.
#include <cinttypes>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "doctest.h"
#include "dsp/denormal.h"
#include "engines/fx/spindrift.h"
#include "fx_test_util.h"

using namespace nr;
using namespace nrtest;

namespace {

float intervalValue(int semitones) {
    for (int k = 0; k < Spindrift::kIntervals; ++k)
        if (Spindrift::semitonesOf(k) == semitones) return (float)k / (float)(Spindrift::kIntervals - 1);
    return 0.f;
}

// The voices alone, wet only, no detune, no spread: the shifter as it is.
void voicesOnly(Spindrift& s, int semitones) {
    s.setParam(Spindrift::kInterval, intervalValue(semitones));
    s.setParam(Spindrift::kDetune, 0.f);
    s.setParam(Spindrift::kShimmer, 0.f);
    s.setParam(Spindrift::kMix, 1.f);
    s.setParam(Spindrift::kSpread, 0.f);
}

double db(double v) { return v > 1e-12 ? 20.0 * std::log10(v) : -240.0; }

uint64_t fnv(const std::vector<float>& v) {
    uint64_t h = 1469598103934665603ull;
    const unsigned char* p = reinterpret_cast<const unsigned char*>(v.data());
    for (size_t i = 0; i < v.size() * sizeof(float); ++i) {
        h ^= p[i];
        h *= 1099511628211ull;
    }
    return h;
}

// The strongest frequency between lo and hi Hz, from an averaged spectrum.
double strongestHz(const std::vector<float>& x, size_t from, size_t to, double lo, double hi) {
    const size_t n = 16384;
    const std::vector<double> p = averagedSpectrum(x, from, to, n);
    double best = 0.0, at = 0.0;
    for (size_t k = 1; k + 1 < p.size(); ++k) {
        const double hz = (double)k * kFs / (double)n;
        if (hz < lo || hz > hi) continue;
        if (p[k] > best) {
            best = p[k];
            // Parabolic interpolation between the neighbouring bins, in log power.
            const double a = std::log(p[k - 1] + 1e-30), b = std::log(p[k] + 1e-30), c = std::log(p[k + 1] + 1e-30);
            const double off = 0.5 * (a - c) / (a - 2.0 * b + c);
            at = ((double)k + off) * kFs / (double)n;
        }
    }
    return at;
}

}  // namespace

TEST_CASE("Spindrift: module info") {
    const ModuleInfo& info = Spindrift::moduleInfo();
    CHECK(std::string(info.id) == "nami.spindrift");
    CHECK(std::string(info.name) == "Spindrift");
    CHECK(info.kind == ModuleKind::Effect);
    const char* ids[8] = {"interval", "detune", "shimmer", "mix", "decay", "tone", "rise", "spread"};
    for (int i = 0; i < 8; ++i) {
        REQUIRE(paramAt(info, i));
        CHECK(std::string(paramAt(info, i)->id) == ids[i]);
    }
    for (int i = 8; i < kParamsPerModule; ++i) CHECK(paramAt(info, i) == nullptr);
    CHECK(paramAt(info, Spindrift::kInterval)->steps == Spindrift::kIntervals);
    CHECK(std::string(paramAt(info, Spindrift::kInterval)->labels[9]) == "+12 st");
    CHECK(stepOf(paramAt(info, Spindrift::kInterval)->def, Spindrift::kIntervals) == 9);   // an octave up
    CHECK(shownValue(*paramAt(info, Spindrift::kDecay), 0.f) == doctest::Approx(0.3));
    CHECK(shownValue(*paramAt(info, Spindrift::kDecay), 1.f) == doctest::Approx(20.0));
}

TEST_CASE("Spindrift: every interval lands on its pitch") {
    enableFlushToZero();
    // A 330 Hz sine through the voices alone: the strongest frequency out is the interval's.
    for (int k = 0; k < Spindrift::kIntervals; ++k) {
        const int st = Spindrift::semitonesOf(k);
        Spindrift s;
        voicesOnly(s, st);
        Stereo io = silence(48000 * 2);
        addSine(io, 330.0, 0.4f);
        process(s, io);
        const double want = 330.0 * std::pow(2.0, st / 12.0);
        const double got = strongestHz(io.l, 24000, 96000, 40.0, 8000.0);
        const double cents = 1200.0 * std::log2(got / want);
        // How much of the output is at the new pitch (the rest is the splices' sidebands).
        const double share = toneAmplitude(io.l, 24000, 96000, want) / (std::sqrt(2.0) * rms(io.l, 24000, 96000) + 1e-30);
        std::printf("Spindrift %+3d st: %.1f Hz out (want %.1f, %+.1f cents), %.2f of the level on it\n", st, got, want, cents, share);
        CAPTURE(st);
        CHECK(std::fabs(cents) < 10.0);
        CHECK(share > (std::abs(st) > 19 ? 0.65 : 0.8));   // two octaves up splices most often
    }
}

TEST_CASE("Spindrift: the voices' latency") {
    enableFlushToZero();
    // A tone that starts after silence: through the voices (unison and an octave up) it is first
    // heard after the shortest tap, and its energy's centre lands about half a window later.
    for (int st : {0, 12}) {
        Spindrift s;
        voicesOnly(s, st);
        Stereo io = silence(48000);
        addSine(io, 500.0, 0.4f, 9600, 48000);
        process(s, io);
        const int64_t first = [&] {
            for (size_t i = 9600; i < io.frames(); ++i)
                if (std::fabs(io.l[i]) > 0.01f) return (int64_t)(i - 9600);
            return (int64_t)-1;
        }();
        // When the output's envelope reaches half its steady level.
        const double steady = rms(io.l, 24000, 48000);
        int64_t half = -1;
        for (size_t at = 9600; at + 96 < io.frames(); at += 16)
            if (rms(io.l, at, at + 96) > 0.5 * steady) {
                half = (int64_t)(at + 48 - 9600);
                break;
            }
        std::printf("Spindrift %+d st: first heard %lld samples after the input (%.1f ms), half level at %lld (%.1f ms); "
                    "the average delay is %.0f samples (%.1f ms)\n",
                    st, (long long)first, (double)first / 48.0, (long long)half, (double)half / 48.0,
                    (double)Spindrift::voiceLatency(), (double)Spindrift::voiceLatency() / 48.0);
        CAPTURE(st);
        CHECK(first >= 30);
        CHECK(half > 0);
        CHECK(half < 1400);   // within a window
    }
}

TEST_CASE("Spindrift: detune pulls the two voices apart, spread puts them left and right") {
    enableFlushToZero();
    Spindrift s;
    voicesOnly(s, 0);
    s.setParam(Spindrift::kDetune, 1.f);
    s.setParam(Spindrift::kSpread, 1.f);
    Stereo io = silence(48000 * 3);
    addSine(io, 440.0, 0.4f);
    process(s, io);
    const double l = strongestHz(io.l, 24000, 144000, 300.0, 600.0), r = strongestHz(io.r, 24000, 144000, 300.0, 600.0);
    std::printf("Spindrift detune 25 cents, spread full: left %.2f Hz (%+.1f cents), right %.2f Hz (%+.1f cents)\n", l,
                1200.0 * std::log2(l / 440.0), r, 1200.0 * std::log2(r / 440.0));
    CHECK(1200.0 * std::log2(l / 440.0) == doctest::Approx(25.0).epsilon(0.2));
    CHECK(1200.0 * std::log2(r / 440.0) == doctest::Approx(-25.0).epsilon(0.2));
    // With spread at zero both sides carry both voices: the same signal.
    Spindrift c;
    voicesOnly(c, 0);
    c.setParam(Spindrift::kDetune, 1.f);
    Stereo m = silence(48000);
    addSine(m, 440.0, 0.4f);
    process(c, m);
    CHECK(correlation(m.l, m.r, 24000, 48000) > 0.999);
}

TEST_CASE("Spindrift: the tail decays in the time set") {
    enableFlushToZero();
    for (float seconds : {1.f, 4.f}) {
        Spindrift s;
        s.setParam(Spindrift::kInterval, intervalValue(0));
        s.setParam(Spindrift::kDetune, 0.f);
        s.setParam(Spindrift::kShimmer, 1.f);
        s.setParam(Spindrift::kMix, 1.f);
        s.setParam(Spindrift::kRise, 0.f);
        s.setParam(Spindrift::kTone, 1.f);
        s.setParam(Spindrift::kDecay, std::log(seconds / 0.3f) / std::log(20.f / 0.3f));
        Stereo io = silence(48000 * 12);
        addNoise(io, 0, 4800, 0.5f, 3, true);
        process(s, io);
        const double t = decayTime(io, 4800, (size_t)(48000.0 * (1.0 + 1.2 * seconds)));
        std::printf("Spindrift decay set to %.1f s: measured %.2f s\n", (double)seconds, t);
        CAPTURE(seconds);
        CHECK(t == doctest::Approx(seconds).epsilon(0.3));
    }
}

TEST_CASE("Spindrift: shimmer climbs") {
    enableFlushToZero();
    // A 220 Hz tone held for half a second into the tail alone, an octave a pass, with and
    // without rise: with it, the tail's octaves above (440, 880 Hz) stand far higher against
    // its 220 a second and a half later.
    double up[2], base[2];
    for (int k = 0; k < 2; ++k) {
        Spindrift s;
        s.setParam(Spindrift::kInterval, intervalValue(12));
        s.setParam(Spindrift::kDetune, 0.f);
        s.setParam(Spindrift::kShimmer, 1.f);
        s.setParam(Spindrift::kMix, 1.f);
        s.setParam(Spindrift::kRise, k ? 1.f : 0.f);
        s.setParam(Spindrift::kDecay, 0.7f);
        Stereo io = silence(48000 * 3);
        addSine(io, 220.0, 0.4f, 0, 24000);
        process(s, io);
        base[k] = toneAmplitude(io.l, 72000, 96000, 220.0);
        up[k] = toneAmplitude(io.l, 72000, 96000, 440.0) + toneAmplitude(io.l, 72000, 96000, 880.0);
        std::printf("Spindrift rise %d: 1.5 s on, 220 Hz %.4f, its octaves above %.4f\n", k, base[k], up[k]);
    }
    CHECK(up[1] / (base[1] + 1e-9) > 4.0 * up[0] / (base[0] + 1e-9));
    CHECK(up[1] > 0.005);
}

TEST_CASE("Spindrift: the voices and the tail come out near the input's level") {
    enableFlushToZero();
    for (float shimmer : {0.f, 1.f}) {
        Spindrift s;
        s.setParam(Spindrift::kShimmer, shimmer);
        s.setParam(Spindrift::kMix, 1.f);
        s.setParam(Spindrift::kRise, 0.f);
        Stereo io = silence(48000 * 4);
        addNoise(io, 0, io.frames(), 0.3f, 7, false);   // mono, as most instruments are
        const double in = rms(io.l, 96000, 192000);
        process(s, io);
        const double out = std::sqrt(0.5 * (rms(io.l, 96000, 192000) * rms(io.l, 96000, 192000) +
                                            rms(io.r, 96000, 192000) * rms(io.r, 96000, 192000)));
        std::printf("Spindrift shimmer %.0f: steady noise comes out at %+.1f dB\n", (double)shimmer, db(out / in));
        CAPTURE(shimmer);
        CHECK(std::fabs(db(out / in)) < 6.0);
    }
}

TEST_CASE("Spindrift: nothing runs away, and silence stays silence, at every setting") {
    enableFlushToZero();
    // Every interval with the longest decay, the brightest tone, full rise and shimmer: noise in
    // for half a second, then the tail falls second by second and stays bounded.
    for (int k = 0; k < Spindrift::kIntervals; ++k) {
        Spindrift s;
        s.setParam(Spindrift::kInterval, (float)k / (float)(Spindrift::kIntervals - 1));
        s.setParam(Spindrift::kDetune, 1.f);
        s.setParam(Spindrift::kShimmer, 1.f);
        s.setParam(Spindrift::kMix, 1.f);
        s.setParam(Spindrift::kDecay, 1.f);
        s.setParam(Spindrift::kTone, 1.f);
        s.setParam(Spindrift::kRise, 1.f);
        Stereo q = silence(9600);
        process(s, q);
        Stereo io = silence(48000 * 12);
        addNoise(io, 0, 24000, 1.f, 11, true);
        process(s, io);
        const double early = rms(io.l, 48000, 96000), late = rms(io.l, 48000 * 10, 48000 * 12);
        std::printf("Spindrift %+3d st, everything up: peak %.3f, tail %.1f dB at 1-2 s, %.1f dB at 10-12 s\n",
                    Spindrift::semitonesOf(k), (double)peak(io), db(early), db(late));
        CAPTURE(k);
        CHECK(peak(q) == 0.f);
        CHECK(allFinite(io));
        CHECK(peak(io) < 4.f);
        CHECK(late < 0.5 * early);
    }
    // At an ordinary decay with full rise, a tail dies to exact silence.
    for (int st : {-24, -12, 7, 12, 24}) {
        Spindrift s;
        s.setParam(Spindrift::kInterval, intervalValue(st));
        s.setParam(Spindrift::kShimmer, 1.f);
        s.setParam(Spindrift::kRise, 1.f);
        s.setParam(Spindrift::kDecay, 0.4f);   // 1.6 s
        s.setParam(Spindrift::kTone, 1.f);
        Stereo io = silence(48000 * 14);
        addNoise(io, 0, 24000, 1.f, 12, true);
        process(s, io);
        CAPTURE(st);
        CHECK(peak(io, 48000 * 13, 48000 * 14) == 0.f);
    }
}

TEST_CASE("Spindrift: golden render") {
    // Each of six intervals plays a short phrase (a chord, a run, silence for the tail) at
    // settings that differ. Statistics everywhere; the hash only on the Linux x86-64 build.
    enableFlushToZero();
    Stereo all;
    const int intervals[6] = {-12, -5, 0, 7, 12, 19};
    for (int v = 0; v < 6; ++v) {
        Spindrift s;
        s.setParam(Spindrift::kInterval, intervalValue(intervals[v]));
        s.setParam(Spindrift::kDetune, 0.15f * (float)v);
        s.setParam(Spindrift::kShimmer, 0.2f * (float)(v % 5));
        s.setParam(Spindrift::kMix, 0.5f + 0.1f * (float)(v % 3));
        s.setParam(Spindrift::kDecay, 0.3f + 0.1f * (float)v);
        s.setParam(Spindrift::kTone, 0.2f + 0.15f * (float)v);
        s.setParam(Spindrift::kRise, 0.18f * (float)v);
        s.setParam(Spindrift::kSpread, 0.2f * (float)(v % 4));
        Stereo io = silence(28800);
        addSine(io, 261.6, 0.15f, 0, 9600);
        addSine(io, 392.0, 0.15f, 0, 9600);
        for (int k = 0; k < 4; ++k) addSine(io, 440.0 * std::pow(2.0, k / 6.0), 0.2f, 9600 + 2400 * (size_t)k, 9600 + 2400 * (size_t)k + 2000);
        process(s, io);
        all.append(io);
    }
    const uint64_t h = fnv(all.l) ^ (fnv(all.r) * 31u);
    const double r = rms(all.l, 0, all.frames());
    std::printf("[golden] spindrift: %zu frames, peak %.4f, rms %.4f, hash %016" PRIx64 "\n", all.frames(), (double)peak(all), r,
                h);
    CHECK(allFinite(all));
    CHECK(peak(all) > 0.1f);
    CHECK(peak(all) < 2.f);
    CHECK(r > 0.02);
#if defined(__x86_64__) && defined(__linux__)
    CHECK(h == 0x6c1640e9af5185f8ull);
#endif
}

TEST_CASE("Spindrift: the same output however the stream is cut") {
    enableFlushToZero();
    // Controls moving at odd frames (the interval too), cut into calls of 1..64 frames: bit for
    // bit the same as whole blocks.
    Stereo outs[3];
    for (int pass = 0; pass < 3; ++pass) {
        Spindrift s;
        s.setParam(Spindrift::kRise, 0.7f);
        Rng events(23), cuts(700u + (uint32_t)pass);
        const int total = 48000 * 2;
        outs[pass] = silence(total);
        addSine(outs[pass], 196.0, 0.3f, 0, 30000);
        addNoise(outs[pass], 40000, 20000, 0.3f, 6, true);
        int at = 0, next = 0;
        while (at < total) {
            if (at == next) {
                s.setParam(events.below(8), events.unit());
                next = at + 300 + events.below(4000);
            }
            int n = pass == 0 ? kBlock : 1 + cuts.below(kBlock);
            if (n > next - at) n = next - at;
            if (n > total - at) n = total - at;
            s.process(&outs[pass].l[(size_t)at], &outs[pass].r[(size_t)at], n, HostClock());
            at += n;
        }
    }
    CHECK(allFinite(outs[0]));
    CHECK(outs[0].sameAs(outs[1]));
    CHECK(outs[0].sameAs(outs[2]));
}

TEST_CASE("Spindrift: publishes what its scene needs") {
    enableFlushToZero();
    Spindrift s;
    s.setParam(Spindrift::kInterval, intervalValue(7));
    s.setParam(Spindrift::kShimmer, 0.5f);
    s.setParam(Spindrift::kRise, 0.6f);
    Stereo io = silence(48000);
    addSine(io, 220.0, 0.4f);
    process(s, io);
    LiveState live;
    s.publish(live);
    std::printf("Spindrift publish: interval %.3f, tail %.2f, voices %.2f, rise %.2f, climb %.2f\n",
                (double)live.v[Spindrift::kLiveInterval], (double)live.v[Spindrift::kLiveTail],
                (double)live.v[Spindrift::kLiveVoices], (double)live.v[Spindrift::kLiveRise], (double)live.v[Spindrift::kLiveClimb]);
    CHECK(live.v[Spindrift::kLiveInterval] == doctest::Approx(31.f / 48.f));
    CHECK(live.v[Spindrift::kLiveShimmer] == doctest::Approx(0.5f));
    CHECK(live.v[Spindrift::kLiveRise] == doctest::Approx(0.6f));
    CHECK(live.v[Spindrift::kLiveTail] > 0.3f);
    CHECK(live.v[Spindrift::kLiveVoices] > 0.3f);
    CHECK(live.v[Spindrift::kLiveClimb] > 0.1f);
    CHECK(live.level > 0.2f);
    CHECK(live.scope[127] == doctest::Approx(0.5f * (io.l[47998] + io.r[47998])));
    for (float v : live.v) CHECK((v >= 0.f && v <= 1.f));
    // At unison the climbing loop is off, whatever rise is set to.
    Spindrift u;
    u.setParam(Spindrift::kInterval, intervalValue(0));
    u.setParam(Spindrift::kRise, 1.f);
    Stereo q = silence(4800);
    addSine(q, 220.0, 0.4f);
    process(u, q);
    u.publish(live);
    CHECK(live.v[Spindrift::kLiveRise] == 0.f);
}
