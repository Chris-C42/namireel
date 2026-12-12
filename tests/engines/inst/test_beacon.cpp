// SPDX-License-Identifier: GPL-3.0-or-later
// nami.beacon: tuning, what each control does to the sound, the eight algorithms, a golden
// render, the same output however the stream is cut, and what it publishes for its scene.
//
// With NR_VOICING_WAVS set to a folder, "Beacon: voicings" also writes each voicing it plays
// as a 32-bit float WAV there, for listening or a spectrum.
#include <cinttypes>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "doctest.h"
#include "dsp/denormal.h"
#include "engines/inst/beacon.h"
#include "engines/registry.h"
#include "inst_test_util.h"

using namespace nr;
using namespace nrtest;

namespace {

const ModuleInfo& info() { return Beacon::moduleInfo(); }
const ParamInfo& paramOf(int index) { return *paramAt(info(), index); }

float ratioValue(float ratio) {
    for (int i = 0; i < Beacon::kRatios; ++i)
        if (std::fabs(Beacon::kRatioValues[i] - ratio) < 0.01f) return stepValue(i, Beacon::kRatios);
    FAIL("no such ratio");
    return 0.f;
}
float algorithmValue(const char* name) {
    for (int i = 0; i < Beacon::kAlgorithms; ++i)
        if (std::string(Beacon::kAlgorithmLabels[i]) == name) return stepValue(i, Beacon::kAlgorithms);
    FAIL("no such algorithm");
    return 0.f;
}

// A Beacon held at full level: the amp opens at once and stays, velocity does not touch the
// level, nothing fades, and nothing scales the index. Most tests change one thing from here.
void plain(Beacon& b) {
    b.setParam(kAmpAttack, 0.f);
    b.setParam(kAmpSustain, 1.f);
    b.setParam(kAmpRelease, valueFor(kAmpPage.main[3], 20.0));
    b.setParam(kAmpVelocity, 0.f);
    b.setParam(Beacon::kStrike, 0.f);
    b.setParam(Beacon::kDetune, 0.f);
    b.setParam(Beacon::kBlend, 0.f);
    b.setParam(Beacon::kTouch, 0.f);
    b.setParam(Beacon::kTaper, 0.f);
    b.setParam(Beacon::kFeedback, 0.f);
}

Stereo held(Beacon& b, int note, int frames = 48000, float velocity = 0.8f) {
    b.noteOn(note, velocity);
    return render(b, frames);
}

double harmonic(const Stereo& s, int note, double h, size_t from = 24000, size_t to = 48000) {
    return toneAmplitude(s.l, from, to, noteHz(note) * h);
}

uint64_t fnv(const std::vector<float>& v) {
    uint64_t h = 1469598103934665603ull;
    const unsigned char* p = reinterpret_cast<const unsigned char*>(v.data());
    for (size_t i = 0; i < v.size() * sizeof(float); ++i) {
        h ^= p[i];
        h *= 1099511628211ull;
    }
    return h;
}

void writeWav(const std::string& path, const Stereo& s) {
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return;
    const uint32_t frames = (uint32_t)s.frames(), bytes = frames * 8u;
    auto u32 = [&](uint32_t v) { std::fwrite(&v, 4, 1, f); };
    auto u16 = [&](uint16_t v) { std::fwrite(&v, 2, 1, f); };
    std::fwrite("RIFF", 1, 4, f);
    u32(36u + bytes);
    std::fwrite("WAVEfmt ", 1, 8, f);
    u32(16);
    u16(3);   // IEEE float
    u16(2);
    u32(48000);
    u32(48000u * 8u);
    u16(8);
    u16(32);
    std::fwrite("data", 1, 4, f);
    u32(bytes);
    for (uint32_t i = 0; i < frames; ++i) {
        std::fwrite(&s.l[i], 4, 1, f);
        std::fwrite(&s.r[i], 4, 1, f);
    }
    std::fclose(f);
}

}  // namespace

TEST_CASE("Beacon: module info") {
    CHECK(std::string(info().id) == "nami.beacon");
    CHECK(std::string(info().name) == "Beacon");
    CHECK(info().kind == ModuleKind::Synth);
    CHECK(info().pageCount == 3);
    const char* ids[8] = {"ratio", "depth", "strike", "fade", "algorithm", "feedback", "detune", "blend"};
    for (int i = 0; i < 8; ++i) {
        REQUIRE(paramAt(info(), i));
        CHECK(std::string(paramAt(info(), i)->id) == ids[i]);
    }
    const char* tone[4] = {"touch", "taper", "swell", "fine"};
    CHECK(std::string(info().pages[2].name) == "tone");
    for (int i = 0; i < 4; ++i) {
        REQUIRE(paramAt(info(), 16 + i));
        CHECK(std::string(paramAt(info(), 16 + i)->id) == tone[i]);
        CHECK(paramAt(info(), 20 + i) == nullptr);   // the tone page has one row
    }
    CHECK(paramOf(Beacon::kRatio).curve == ParamCurve::Stepped);
    CHECK(paramOf(Beacon::kAlgorithm).curve == ParamCurve::Stepped);
    char buf[32];
    formatParam(paramOf(Beacon::kRatio), ratioValue(1.41421356f), buf, sizeof buf);
    CHECK(std::string(buf) == "1.41");
    formatParam(paramOf(Beacon::kFine), 0.f, buf, sizeof buf);
    CHECK(std::string(buf) == "-50 ct");
    // The ratios run upwards.
    for (int i = 1; i < Beacon::kRatios; ++i) CHECK(Beacon::kRatioValues[i] > Beacon::kRatioValues[i - 1]);
    Beacon b;
    CHECK(&b.info() == &info());
}

TEST_CASE("Beacon: plays in tune, and a sine with no depth") {
    for (int note : {33, 45, 57, 69, 81}) {
        Beacon b;
        plain(b);
        b.setParam(Beacon::kDepth, 0.f);
        Stereo out = held(b, note);
        CAPTURE(note);
        CHECK(std::fabs(cents(crossingHz(out.l, 12000, 48000), noteHz(note))) < 1.0);
        // Nothing but the fundamental.
        const double h1 = harmonic(out, note, 1);
        CHECK(harmonic(out, note, 2) < 0.002 * h1);
        CHECK(harmonic(out, note, 3) < 0.002 * h1);
    }
}

TEST_CASE("Beacon: depth brightens, and ratio sets which partials") {
    const int note = 45;
    double last = 0.0;
    for (float depth : {0.2f, 0.4f, 0.6f, 0.8f}) {
        Beacon b;
        plain(b);
        b.setParam(Beacon::kDepth, depth);
        const Stereo out = held(b, note);
        const double c = centroid(out.l, 24000, 33600);
        std::printf("beacon depth %.1f: centroid %.0f Hz\n", (double)depth, c);
        CAPTURE(depth);
        CHECK(c > last * 1.1);
        last = c;
    }
    // Ratio 1: every harmonic. Ratio 2: odd harmonics only (a carrier and a modulator an
    // octave up: sidebands at 1, 3, 5...). Ratio 1.41: partials that are not harmonics.
    auto run = [&](float ratio) {
        Beacon b;
        plain(b);
        b.setParam(Beacon::kDepth, 0.5f);
        b.setParam(Beacon::kRatio, ratioValue(ratio));
        return held(b, note);
    };
    const Stereo one = run(1.f), two = run(2.f), bell = run(1.41421356f);
    CHECK(harmonic(one, note, 2) > 0.2 * harmonic(one, note, 1));
    CHECK(harmonic(two, note, 2) < 0.01 * harmonic(two, note, 1));
    CHECK(harmonic(two, note, 3) > 0.2 * harmonic(two, note, 1));
    // With 1.41 there are partials at 1 +- 1.41 k: 0.41, 2.41...
    CHECK(harmonic(bell, note, 2.41421356) > 0.1 * harmonic(bell, note, 1));
    CHECK(harmonic(bell, note, 2) < 0.02 * harmonic(bell, note, 1));
}

TEST_CASE("Beacon: strike starts the note brighter, and fade sets how long that lasts") {
    const int note = 45;
    auto brightAt = [&](float strike, double fadeMs, size_t from, size_t to) {
        Beacon b;
        plain(b);
        b.setParam(Beacon::kDepth, 0.25f);
        b.setParam(Beacon::kStrike, strike);
        b.setParam(Beacon::kFade, valueFor(paramOf(Beacon::kFade), fadeMs));
        const Stereo out = held(b, note);
        return centroid(out.l, from, to);
    };
    const double early = brightAt(0.6f, 300.0, 480, 2880), late = brightAt(0.6f, 300.0, 38400, 48000);
    const double flat = brightAt(0.f, 300.0, 480, 2880);
    std::printf("beacon strike 0.6, fade 300 ms: centroid %.0f Hz early, %.0f Hz after 0.8 s; no strike %.0f Hz\n", early,
                late, flat);
    CHECK(early > 1.5 * late);
    CHECK(early > 1.5 * flat);
    CHECK(late == doctest::Approx(flat).epsilon(0.1));
    // A short fade is mellow sooner: 100 to 200 ms in.
    CHECK(brightAt(0.6f, 40.0, 4800, 9600) < 0.8 * brightAt(0.6f, 2000.0, 4800, 9600));
    // Swell: the brightness rises instead of starting at once.
    Beacon s;
    plain(s);
    s.setParam(Beacon::kDepth, 0.1f);
    s.setParam(Beacon::kStrike, 0.7f);
    s.setParam(Beacon::kFade, 1.f);
    s.setParam(Beacon::kSwell, valueFor(paramOf(Beacon::kSwell), 600.0));
    const Stereo swelled = held(s, note);
    const double first = centroid(swelled.l, 240, 2640), later = centroid(swelled.l, 28800, 33600);
    std::printf("beacon swell 600 ms: centroid %.0f Hz at the start, %.0f Hz at 0.6 s\n", first, later);
    CHECK(later > 1.5 * first);
}

TEST_CASE("Beacon: feedback adds harmonics, touch and taper scale the brightness") {
    const int note = 45;
    double c[3];
    int k = 0;
    for (float fb : {0.f, 0.5f, 1.f}) {
        Beacon b;
        plain(b);
        b.setParam(Beacon::kDepth, 0.3f);
        b.setParam(Beacon::kFeedback, fb);
        const Stereo out = held(b, note);
        CHECK(allFinite(out));
        c[k++] = centroid(out.l, 24000, 33600);
    }
    std::printf("beacon feedback 0, 0.5, 1: centroid %.0f, %.0f, %.0f Hz\n", c[0], c[1], c[2]);
    CHECK(c[1] > 1.1 * c[0]);
    CHECK(c[2] > 1.1 * c[1]);

    // Touch: soft notes are darker than hard ones; without touch they are the same.
    auto byVelocity = [&](float touch, float velocity) {
        Beacon b;
        plain(b);
        b.setParam(Beacon::kDepth, 0.45f);
        b.setParam(Beacon::kTouch, touch);
        return centroid(held(b, note, 48000, velocity).l, 24000, 33600);
    };
    CHECK(byVelocity(1.f, 0.3f) < 0.8 * byVelocity(1.f, 1.f));
    CHECK(byVelocity(0.f, 0.3f) == doctest::Approx(byVelocity(0.f, 1.f)).epsilon(0.01));

    // Taper: two octaves up, the share of the sound above the fundamental falls with taper.
    auto overtones = [&](float taper, int n) {
        Beacon b;
        plain(b);
        b.setParam(Beacon::kDepth, 0.45f);
        b.setParam(Beacon::kTaper, taper);
        const Stereo out = held(b, n);
        const double h1 = harmonic(out, n, 1);
        return (harmonic(out, n, 2) + harmonic(out, n, 3)) / h1;
    };
    std::printf("beacon taper: overtones at C3 %.3f / %.3f, at C6 %.3f / %.3f (taper 0 / 1)\n", overtones(0.f, 48),
                overtones(1.f, 48), overtones(0.f, 84), overtones(1.f, 84));
    CHECK(overtones(1.f, 48) == doctest::Approx(overtones(0.f, 48)).epsilon(0.01));   // nothing below C3
    CHECK(overtones(1.f, 84) < 0.5 * overtones(0.f, 84));
}

TEST_CASE("Beacon: high notes stay clean: no folded-back partials") {
    // A high note at a high ratio and full depth: the modulator's sidebands would pass
    // Nyquist many times over without the limit. What is left between the harmonics shows
    // what folded back.
    Beacon b;
    plain(b);
    b.setParam(Beacon::kDepth, 1.f);
    b.setParam(Beacon::kRatio, ratioValue(3.f));
    const int note = 96;   // C7, 2093 Hz
    const Stereo out = held(b, note);
    CHECK(allFinite(out));
    const double f0 = noteHz(note);
    double onHarm = 0.0, between = 0.0;
    for (int h = 1; h * f0 < 23000.0; ++h) {
        onHarm += harmonic(out, note, h);
        between += harmonic(out, note, h + 0.5);
    }
    std::printf("beacon C7 at ratio 3 and full depth: between the harmonics %.5f of what is on them\n", between / onHarm);
    CHECK(between < 0.02 * onHarm);
}

TEST_CASE("Beacon: every algorithm sounds, near the same loudness, and blend brings in its second voice") {
    const int note = 57;
    double level[Beacon::kAlgorithms];
    for (int a = 0; a < Beacon::kAlgorithms; ++a) {
        CAPTURE(Beacon::kAlgorithmLabels[a]);
        double withBlend = 0.0, without = 0.0;
        for (float blend : {0.f, 1.f}) {
            Beacon b;
            plain(b);
            b.setParam(Beacon::kAlgorithm, stepValue(a, Beacon::kAlgorithms));
            b.setParam(Beacon::kDepth, 0.4f);
            b.setParam(Beacon::kBlend, blend);
            const Stereo out = held(b, note);
            CHECK(allFinite(out));
            const double r = rms(out.l, 24000, 48000);
            if (blend > 0.f) withBlend = r;
            else without = r;
            if (blend == 0.f) level[a] = r;
        }
        // Blend changes the sound: compare spectra rather than levels (the mix is held steady).
        Beacon x, y;
        plain(x);
        plain(y);
        for (Beacon* b : {&x, &y}) {
            b->setParam(Beacon::kAlgorithm, stepValue(a, Beacon::kAlgorithms));
            b->setParam(Beacon::kDepth, 0.4f);
        }
        y.setParam(Beacon::kBlend, 1.f);
        const Stereo sx = held(x, note), sy = held(y, note);
        double diff = 0.0, sum = 0.0;
        for (size_t i = 24000; i < 48000; ++i) {
            diff += (double)(sx.l[i] - sy.l[i]) * (sx.l[i] - sy.l[i]);
            sum += (double)sx.l[i] * sx.l[i];
        }
        std::printf("beacon %-6s rms %.3f (blend 1: %.3f), blend changes %.0f%% of it\n", Beacon::kAlgorithmLabels[a], without,
                    withBlend, 100.0 * std::sqrt(diff / sum));
        CHECK(std::sqrt(diff / sum) > 0.2);
        CHECK(withBlend > 0.5 * without);
        CHECK(withBlend < 2.0 * without);
    }
    double mean = 0.0;
    for (double l : level) mean += l / Beacon::kAlgorithms;
    for (int a = 0; a < Beacon::kAlgorithms; ++a) {
        CAPTURE(Beacon::kAlgorithmLabels[a]);
        CHECK(level[a] > 0.7 * mean);
        CHECK(level[a] < 1.4 * mean);
    }
}

TEST_CASE("Beacon: detune makes the sound move; fine moves the free ratio") {
    const int note = 57;
    auto swing = [&](float detune, const char* algo) {
        Beacon b;
        plain(b);
        b.setParam(Beacon::kAlgorithm, algorithmValue(algo));
        b.setParam(Beacon::kDepth, 0.3f);
        b.setParam(Beacon::kBlend, 1.f);
        b.setParam(Beacon::kDetune, detune);
        const Stereo out = held(b, note, 96000);
        double lo = 1e9, hi = 0.0;
        for (size_t at = 4800; at + 2400 <= 96000; at += 2400) {
            const double r = rms(out.l, at, at + 2400);
            lo = std::fmin(lo, r);
            hi = std::fmax(hi, r);
        }
        return hi / lo;
    };
    std::printf("beacon twin: level swing %.3f without detune, %.3f with\n", swing(0.f, "twin"), swing(0.8f, "twin"));
    CHECK(swing(0.f, "twin") < 1.02);
    CHECK(swing(0.8f, "twin") > 1.3);
    // Fine: the first sideband below the carrier moves with the free ratio.
    Beacon b;
    plain(b);
    b.setParam(Beacon::kDepth, 0.4f);
    b.setParam(Beacon::kRatio, ratioValue(2.f));
    b.setParam(Beacon::kFine, 1.f);   // +50 cents: 2.059
    const Stereo out = held(b, note);
    const double moved = 2.f * std::pow(2.0, 50.0 / 1200.0);
    CHECK(harmonic(out, note, 1.0 + moved) > 4.0 * harmonic(out, note, 3.0));
}

TEST_CASE("Beacon: modulation adds vibrato and brightness") {
    const int note = 57;
    auto run = [&](float mod) {
        Beacon b;
        plain(b);
        b.setParam(Beacon::kDepth, 0.3f);
        b.setMod(mod);
        return held(b, note);
    };
    const Stereo still = run(0.f), moved = run(1.f);
    CHECK(centroid(moved.l, 24000, 33600) > 1.1 * centroid(still.l, 24000, 33600));
    auto wander = [&](const Stereo& s) {
        double lo = 1e9, hi = 0.0;
        for (size_t at = 24000; at + 960 <= 48000; at += 960) {
            const double hz = crossingHz(s.l, at, at + 960);
            lo = std::fmin(lo, hz);
            hi = std::fmax(hi, hz);
        }
        return hi / lo;
    };
    CHECK(wander(still) < 1.01);
    CHECK(wander(moved) > 1.015);
}

TEST_CASE("Beacon: retriggering and stealing do not click") {
    Beacon b;
    plain(b);
    b.setParam(Beacon::kDepth, 0.2f);
    b.setParam(kAmpMode, 0.5f);   // mono: every note retriggers the one voice
    b.noteOn(57, 1.f);
    Stereo a = render(b, 24000);
    const float normal = maxStep(a.l, 12000, 24000);
    b.noteOn(57, 1.f);
    Stereo c = render(b, 4800);
    b.noteOn(64, 1.f);
    Stereo d = render(b, 4800);
    float worst = std::fmax(maxStep(c.l, 0, 4800), maxStep(d.l, 0, 4800));
    worst = std::fmax(worst, std::fabs(c.l[0] - a.l.back()));
    worst = std::fmax(worst, std::fabs(d.l[0] - c.l.back()));
    std::printf("beacon: largest sample step %.4f steady, %.4f across retriggers\n", (double)normal, (double)worst);
    CHECK(worst < 2.f * normal);
}

TEST_CASE("Beacon: publishes what its scene needs") {
    Beacon b;
    plain(b);
    b.setParam(Beacon::kDepth, 0.5f);
    b.setParam(Beacon::kStrike, 0.5f);
    LiveState live;
    render(b, 640);
    b.publish(live);
    CHECK(live.voices == 0);
    CHECK(live.v[Beacon::kLiveEnv] == 0.f);
    CHECK(live.v[Beacon::kLiveBright] == doctest::Approx(7.f * 0.25f / 12.f));
    CHECK(live.v[Beacon::kLiveRatio] == doctest::Approx(1.f));
    for (float s : live.scope) CHECK(s == 0.f);

    b.noteOn(60, 1.f);
    render(b, 960);
    b.publish(live);
    CHECK(live.voices == 1);
    CHECK(live.lastNote == 60);
    CHECK(live.v[Beacon::kLiveEnv] > 0.5f);
    CHECK(live.v[Beacon::kLiveVelocity] == doctest::Approx(1.f));
    CHECK(live.v[Beacon::kLiveNotes] == 1.f);
    const float earlyBright = live.v[Beacon::kLiveBright];
    CHECK(earlyBright > 7.f * 0.25f / 12.f);
    render(b, 96000);
    b.publish(live);
    CHECK(live.v[Beacon::kLiveBright] < earlyBright);
    CHECK(live.v[Beacon::kLiveOp0 + 0] > 0.f);   // the carrier
    CHECK(live.v[Beacon::kLiveOp0 + 1] > 0.f);   // its modulator
    // The scope: one cycle that holds still.
    int rises = 0;
    float lo = 0.f, hi = 0.f;
    for (int i = 0; i < 128; ++i) {
        lo = std::fmin(lo, live.scope[i]);
        hi = std::fmax(hi, live.scope[i]);
        if (live.scope[i] >= 0.f && live.scope[(i + 127) % 128] < 0.f) ++rises;
    }
    CHECK(rises >= 1);
    CHECK(hi > 0.2f);
    CHECK(lo < -0.2f);
    LiveState again;
    render(b, 64 * 37);
    b.publish(again);
    float drift = 0.f;
    for (int i = 0; i < 128; ++i) drift = std::fmax(drift, std::fabs(again.scope[i] - live.scope[i]));
    CHECK(drift < 0.05f * (hi - lo));
    // An operator an octave down (bass) still gives a still picture.
    b.setParam(Beacon::kAlgorithm, algorithmValue("bass"));
    b.setParam(Beacon::kBlend, 1.f);
    render(b, 9600);
    LiveState s1, s2;
    b.publish(s1);
    render(b, 64 * 41);
    b.publish(s2);
    drift = 0.f;
    for (int i = 0; i < 128; ++i) drift = std::fmax(drift, std::fabs(s2.scope[i] - s1.scope[i]));
    CHECK(drift < 0.05f * (hi - lo));
    b.allNotesOff();
    render(b, 4800);
    b.publish(live);
    CHECK(live.voices == 0);
    for (float s : live.scope) CHECK(s == 0.f);
}

TEST_CASE("Beacon: deterministic, and the same however the stream is cut") {
    auto perform = [](Beacon& b, int frame) {
        if (frame % 2000 == 0) b.noteOn(40 + (frame / 2000) * 7 % 40, 0.4f + 0.1f * (float)((frame / 2000) % 6));
        if (frame % 2000 == 1300) b.noteOff(40 + ((frame - 1300) / 2000) * 7 % 40);
        if (frame % 3000 == 0) {
            static const int kIndices[14] = {0, 1, 2, 3, 4, 5, 6, 7, 16, 17, 18, 19, kAmpDecay, kAmpSustain};
            b.setParam(kIndices[(frame / 3000) % 14], 0.1f + 0.8f * (float)((frame / 3000) % 5) / 4.f);
        }
        if (frame % 3500 == 0) b.setPitchBend(-2.f + (float)((frame / 3500) % 5));
        if (frame % 4500 == 0) b.setTranspose(-5.f + 2.f * (float)((frame / 4500) % 5));
        if (frame % 5000 == 0) b.setMod((float)((frame / 5000) % 3) * 0.5f);
        if (frame == 40000) b.setParam(kAmpMode, 0.5f);
    };
    Stereo outs[3];
    for (int pass = 0; pass < 3; ++pass) {
        Beacon b;
        b.setParam(Beacon::kFeedback, 0.4f);
        b.setParam(Beacon::kDetune, 0.5f);
        Rng cuts(91u + (uint32_t)pass);
        outs[pass] = silence(72000);
        int at = 0;
        while (at < 72000) {
            if (at % 100 == 0) perform(b, at);
            int n = pass == 0 ? 100 - at % 100 : 1 + cuts.below(pass == 1 ? 7 : 64);
            if (n > 100 - at % 100) n = 100 - at % 100;
            b.render(&outs[pass].l[(size_t)at], &outs[pass].r[(size_t)at], n, HostClock());
            at += n;
        }
    }
    CHECK(peak(outs[0]) > 0.05f);
    CHECK(allFinite(outs[0]));
    CHECK(outs[0].sameAs(outs[1]));
    CHECK(outs[0].sameAs(outs[2]));
}

TEST_CASE("Beacon: golden render") {
    // Every algorithm in turn plays a short phrase with its defaults otherwise: a chord, a run,
    // and a held note under a bend. The statistics are checked everywhere; the hash, which any
    // change to a single sample changes, only on the Linux x86-64 build the tests run on (another
    // C library may round differently).
    enableFlushToZero();
    Stereo all;
    for (int a = 0; a < Beacon::kAlgorithms; ++a) {
        Beacon b;
        b.setParam(Beacon::kAlgorithm, stepValue(a, Beacon::kAlgorithms));
        b.setParam(Beacon::kRatio, stepValue((a * 5) % Beacon::kRatios, Beacon::kRatios));
        b.setParam(Beacon::kFeedback, 0.15f * (float)(a % 3));
        for (int n : {48, 55, 64}) b.noteOn(n, 0.7f);
        all.append(render(b, 9600));
        for (int n : {48, 55, 64}) b.noteOff(n);
        for (int k = 0; k < 6; ++k) {
            b.noteOn(60 + 2 * k, 0.5f + 0.08f * (float)k);
            all.append(render(b, 2400));
            b.noteOff(60 + 2 * k);
        }
        b.noteOn(72, 1.f);
        all.append(render(b, 4800));
        b.setPitchBend(2.f);
        all.append(render(b, 4800));
        b.noteOff(72);
        all.append(render(b, 9600));
    }
    const uint64_t h = fnv(all.l) ^ (fnv(all.r) * 31u);
    const double r = rms(all.l, 0, all.frames());
    std::printf("[golden] beacon: %zu frames, peak %.4f, rms %.4f, hash %016" PRIx64 "\n", all.frames(), (double)peak(all), r,
                h);
    CHECK(allFinite(all));
    CHECK(peak(all) > 0.2f);
    CHECK(peak(all) < 1.41f);   // chords of three: never more than 3 dB past full scale, as the starter patches
    CHECK(r > 0.02);
#if defined(__x86_64__) && defined(__linux__)
    CHECK(h == 0xd06208b7f1b1c628ull);
#endif
}

TEST_CASE("Beacon: voicings") {
    // The six sounds FM is known for, as starting points to check by ear and by spectrum.
    struct Voicing {
        const char* name;
        const char* algo;
        float ratio, depth, strike, fadeMs, feedback, detune, blend, touch, taper, swellMs;
        float attackMs, decayMs, sustain, releaseMs;
        int note;
    };
    const Voicing voicings[] = {
        {"piano", "keys", 14.f, 0.35f, 0.45f, 900.f, 0.f, 0.3f, 0.45f, 0.6f, 0.5f, 1.f, 1.f, 1800.f, 0.25f, 400.f, 60},
        {"bell", "bell", 3.5f, 0.3f, 0.55f, 3000.f, 0.f, 0.15f, 0.5f, 0.5f, 0.4f, 1.f, 1.f, 5000.f, 0.f, 3000.f, 72},
        {"glass", "glass", 7.f, 0.22f, 0.25f, 4000.f, 0.f, 0.5f, 0.6f, 0.3f, 0.5f, 1500.f, 700.f, 3000.f, 0.9f, 1500.f, 60},
        {"bass", "bass", 2.f, 0.45f, 0.6f, 160.f, 0.45f, 0.1f, 0.5f, 0.5f, 0.f, 1.f, 1.f, 500.f, 0.6f, 120.f, 36},
        {"mallet", "pair", 4.f, 0.2f, 0.6f, 70.f, 0.f, 0.f, 0.f, 0.6f, 0.5f, 1.f, 1.f, 450.f, 0.f, 300.f, 72},
        {"organ", "organ", 3.f, 0.f, 0.35f, 40.f, 0.2f, 0.25f, 0.6f, 0.f, 0.f, 1.f, 4.f, 100.f, 1.f, 80.f, 60},
    };
    const char* dir = std::getenv("NR_VOICING_WAVS");
    for (const Voicing& v : voicings) {
        Beacon b;
        b.setParam(Beacon::kAlgorithm, algorithmValue(v.algo));
        b.setParam(Beacon::kRatio, ratioValue(v.ratio));
        b.setParam(Beacon::kDepth, v.depth);
        b.setParam(Beacon::kStrike, v.strike);
        b.setParam(Beacon::kFade, valueFor(paramOf(Beacon::kFade), v.fadeMs));
        b.setParam(Beacon::kFeedback, v.feedback);
        b.setParam(Beacon::kDetune, v.detune);
        b.setParam(Beacon::kBlend, v.blend);
        b.setParam(Beacon::kTouch, v.touch);
        b.setParam(Beacon::kTaper, v.taper);
        b.setParam(Beacon::kSwell, valueFor(paramOf(Beacon::kSwell), v.swellMs));
        b.setParam(kAmpAttack, valueFor(kAmpPage.main[0], v.attackMs));
        b.setParam(kAmpDecay, valueFor(kAmpPage.main[1], v.decayMs));
        b.setParam(kAmpSustain, v.sustain);
        b.setParam(kAmpRelease, valueFor(kAmpPage.main[3], v.releaseMs));
        // One note held for a second, then the scale's 1 3 5 8 and a chord.
        Stereo out;
        b.noteOn(v.note, 0.8f);
        out.append(render(b, 48000));
        b.noteOff(v.note);
        out.append(render(b, 24000));
        const int up[4] = {0, 4, 7, 12};
        for (int k = 0; k < 4; ++k) {
            b.noteOn(v.note + up[k], 0.5f + 0.15f * (float)k);
            out.append(render(b, 12000));
            b.noteOff(v.note + up[k]);
        }
        for (int k = 0; k < 3; ++k) b.noteOn(v.note + up[k], 0.8f);
        out.append(render(b, 48000));
        for (int k = 0; k < 3; ++k) b.noteOff(v.note + up[k]);
        out.append(render(b, 48000));
        CAPTURE(v.name);
        CHECK(allFinite(out));
        CHECK(peak(out) > 0.1f);
        CHECK(peak(out) < 1.41f);
        // The held note's first partials, early and late, against its fundamental.
        std::printf("[voicing] %-7s peak %.3f rms %.3f; centroid %5.0f Hz early, %5.0f Hz at 0.7 s\n", v.name,
                    (double)peak(out), rms(out.l, 0, 48000), centroid(out.l, 480, 4800), centroid(out.l, 33600, 38400));
        if (dir) writeWav(std::string(dir) + "/beacon-" + v.name + ".wav", out);
    }
}
