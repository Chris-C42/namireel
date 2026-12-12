// SPDX-License-Identifier: GPL-3.0-or-later
// nami.tide: what each control does to the sound, and what it publishes for its scene.
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "doctest.h"
#include "engine_test_util.h"
#include "engines/tide.h"

using namespace nr;
using namespace nrtest;

namespace {

double hzOf(int note) { return 440.0 * std::pow(2.0, (note - 69) / 12.0); }

float timeValue(const ParamInfo& p, double ms) { return (float)(std::log(ms / p.lo) / std::log(p.hi / p.lo)); }

// A Tide stripped to one clean oscillator through an open, unresonant filter, held at full
// level: the starting point most tests change one thing from.
void plain(Tide& t) {
    t.setParam(Tide::kShape, 1.f / 3.f);  // saw
    t.setParam(Tide::kCutoff, 1.f);
    t.setParam(Tide::kResonance, 0.f);
    t.setParam(Tide::kSweep, 0.f);
    t.setParam(Tide::kDetune, 0.f);
    t.setParam(Tide::kSub, 0.f);
    t.setParam(Tide::kDrive, 0.f);
    t.setParam(kAmpAttack, 0.f);
    t.setParam(kAmpSustain, 1.f);
    t.setParam(kAmpRelease, timeValue(kAmpPage.main[3], 20.0));
    t.setParam(kAmpVelocity, 0.f);
}

// One second of a held note; the second half is the steady part.
Stereo held(Tide& t, int note) {
    t.noteOn(note, 1.f);
    return render(t, 48000);
}

// Amplitude of harmonic `h` of `note` in the steady part.
double harmonic(const Stereo& s, int note, double h) { return toneAmplitude(s.l, 24000, 48000, hzOf(note) * h); }

}  // namespace

TEST_CASE("Tide: module info") {
    const ModuleInfo& info = Tide::moduleInfo();
    CHECK(std::string(info.id) == "nami.tide");
    CHECK(std::string(info.name) == "Tide");
    CHECK(info.kind == ModuleKind::Synth);
    CHECK(info.pageCount == 2);
    const char* ids[8] = {"shape", "cutoff", "resonance", "sweep", "detune", "sub", "contour", "drive"};
    for (int i = 0; i < 8; ++i) {
        REQUIRE(paramAt(info, i));
        CHECK(std::string(paramAt(info, i)->id) == ids[i]);
    }
    Tide t;
    CHECK(&t.info() == &info);
}

TEST_CASE("Tide: plays in tune") {
    for (int note : {33, 45, 57, 69}) {
        Tide t;
        plain(t);
        // Close the filter down to the fundamental so zero crossings are one per cycle.
        t.setParam(Tide::kCutoff, 0.12f);
        t.setParam(Tide::kShape, 0.f);  // triangle: almost all fundamental already
        Stereo out = held(t, note);
        const double hz = crossingHz(out.l, 12000, 48000);
        CAPTURE(note);
        CHECK(std::fabs(1200.0 * std::log2(hz / hzOf(note))) < 1.0);
    }
}

TEST_CASE("Tide: the shape control walks triangle, saw, square, narrow pulse") {
    const int note = 45;  // 110 Hz: many harmonics below the open filter
    struct At {
        float shape;
        double rms, h2, h3, bright;
    };
    std::vector<At> at;
    for (float shape : {0.f, 1.f / 6.f, 1.f / 3.f, 0.5f, 2.f / 3.f, 5.f / 6.f, 1.f}) {
        Tide t;
        plain(t);
        t.setParam(Tide::kShape, shape);
        Stereo out = held(t, note);
        CHECK(allFinite(out));
        const double h1 = harmonic(out, note, 1);
        at.push_back({shape, rms(out.l, 24000, 48000), harmonic(out, note, 2) / h1, harmonic(out, note, 3) / h1,
                      brightness(out.l, 24000, 48000, 1500.0)});
        std::printf("shape %.2f: rms %.3f, 2nd/1st %.3f, 3rd/1st %.3f, brightness %.3f\n", (double)shape, at.back().rms,
                    at.back().h2, at.back().h3, at.back().bright);
    }
    // Triangle: odd harmonics only, falling as 1/n^2 (the filter's clipper bends the third
    // a little even at the lowest drive, hence the loose tolerance).
    CHECK(at[0].h2 < 0.03);
    CHECK(at[0].h3 == doctest::Approx(1.0 / 9.0).epsilon(0.3));
    // Saw: every harmonic, falling as 1/n.
    CHECK(at[2].h2 == doctest::Approx(0.5).epsilon(0.1));
    CHECK(at[2].h3 == doctest::Approx(1.0 / 3.0).epsilon(0.1));
    // Square: odd harmonics only, falling as 1/n.
    CHECK(at[4].h2 < 0.03);
    CHECK(at[4].h3 == doctest::Approx(1.0 / 3.0).epsilon(0.1));
    // Narrow pulse: the low harmonics are nearly level.
    CHECK(at[6].h2 > 0.9);
    CHECK(at[6].h3 > 0.85);
    // In between it is in between: no dead spots, no jumps in level. Every position is
    // within 3 dB of the average, and neighbours within 2.5 dB of each other.
    double mean = 0.0;
    for (const At& a : at) mean += a.rms / (double)at.size();
    for (size_t i = 0; i < at.size(); ++i) {
        CAPTURE(at[i].shape);
        CHECK(at[i].rms > mean * 0.707);
        CHECK(at[i].rms < mean * 1.414);
        if (i > 0) CHECK(std::fabs(20.0 * std::log10(at[i].rms / at[i - 1].rms)) < 2.5);
    }
    // And it gets steadily brighter from the triangle to the pulse.
    CHECK(at[2].bright > at[0].bright * 3.0);
    CHECK(at[6].bright > at[2].bright);
}

TEST_CASE("Tide: cutoff and resonance") {
    const int note = 45;
    // Closing the filter removes highs, step by step.
    double last = 1.0;
    for (float cutoff : {1.f, 0.8f, 0.6f, 0.4f, 0.2f}) {
        Tide t;
        plain(t);
        t.setParam(Tide::kCutoff, cutoff);
        Stereo out = held(t, note);
        const double b = brightness(out.l, 24000, 48000, 800.0);
        CAPTURE(cutoff);
        CHECK(b < last);
        last = b;
    }
    // Resonance lifts what sits at the cutoff. Put the cutoff on the 8th harmonic
    // (key tracking is half: at note 45 the filter sits 5/8 of an octave below the control).
    const double target = hzOf(note) * 8.0 * std::pow(2.0, 0.5 * (60 - note) / 12.0);
    const float cutoff = (float)(std::log(target / 40.0) / std::log(450.0));
    double ratio[2];
    int k = 0;
    for (float res : {0.f, 0.85f}) {
        Tide t;
        plain(t);
        t.setParam(Tide::kCutoff, cutoff);
        t.setParam(Tide::kResonance, res);
        Stereo out = held(t, note);
        ratio[k++] = harmonic(out, note, 8) / harmonic(out, note, 1);
    }
    std::printf("8th harmonic relative to the 1st, cutoff on it: resonance 0 %.3f, resonance 0.85 %.3f\n", ratio[0], ratio[1]);
    CHECK(ratio[1] > 4.0 * ratio[0]);

    // At full resonance it rings but does not take off, and stops with the note.
    Tide t;
    plain(t);
    t.setParam(Tide::kResonance, 1.f);
    t.setParam(Tide::kCutoff, 0.5f);
    Stereo loud = held(t, 60);
    CHECK(allFinite(loud));
    CHECK(peak(loud) < 1.5f);
    t.noteOff(60);
    render(t, 4800);
    CHECK(peak(render(t, 4800)) == 0.f);
}

TEST_CASE("Tide: sweep and contour shape the filter envelope") {
    // A 110 Hz saw with the filter resting at 220 Hz. How open the filter is at any moment
    // shows in how much of the 10th harmonic gets through, relative to the fundamental.
    const int note = 45;
    auto openAt = [&](float sweep, float contour, size_t from, size_t to) {
        Tide t;
        plain(t);
        t.setParam(Tide::kCutoff, 0.35f);
        t.setParam(Tide::kSweep, sweep);
        t.setParam(Tide::kContour, contour);
        Stereo out = held(t, note);
        return toneAmplitude(out.l, from, to, hzOf(note) * 10.0) / toneAmplitude(out.l, from, to, hzOf(note));
    };
    const float mid = timeValue(Tide::moduleInfo().pages[0].alt[2], 300.0);
    const float quick = timeValue(Tide::moduleInfo().pages[0].alt[2], 40.0);
    // With sweep, the start of the note is far brighter than the rest of it...
    const double start = openAt(0.6f, mid, 240, 2640), later = openAt(0.6f, mid, 36000, 48000);
    // ...and than the start of the same note without sweep.
    const double flatStart = openAt(0.f, mid, 240, 2640), flatLater = openAt(0.f, mid, 36000, 48000);
    std::printf("10th harmonic / fundamental: sweep 0.6 start %.5f later %.5f; sweep 0 start %.5f later %.5f\n", start, later,
                flatStart, flatLater);
    CHECK(start > 20.0 * later);
    CHECK(start > 20.0 * flatStart);
    CHECK(later == doctest::Approx(flatLater).epsilon(0.1));  // the envelope ends where the cutoff is
    // More sweep opens further.
    CHECK(openAt(1.f, mid, 240, 2640) > 1.5 * openAt(0.3f, mid, 240, 2640));
    // A short contour closes sooner: 25 to 75 ms in, it is nearly shut while the other is open.
    CHECK(openAt(0.6f, quick, 1200, 3600) < 0.2 * openAt(0.6f, mid, 1200, 3600));
}

TEST_CASE("Tide: detune spreads, then reaches a fifth, then an octave") {
    const int note = 57;  // 220 Hz
    auto render1 = [&](float detune, float shape) {
        Tide t;
        plain(t);
        t.setParam(Tide::kShape, shape);
        t.setParam(Tide::kDetune, detune);
        return held(t, note);
    };
    // No detune: one pitch, steady level.
    Stereo unison = render1(0.f, 0.f);
    const double steady = rms(unison.l, 24000, 36000) / rms(unison.l, 36000, 48000);
    CHECK(steady == doctest::Approx(1.0).epsilon(0.02));
    CHECK(harmonic(unison, note, std::pow(2.0, 7.0 / 12.0)) < 0.01);

    // A little detune: the two oscillators beat, so the level moves over time, but the
    // pitch stays centred on the note.
    Stereo spread = render1(0.45f, 0.f);
    double lo = 1e9, hi = 0.0;
    for (size_t at = 4800; at + 2400 <= 48000; at += 2400) {
        const double r = rms(spread.l, at, at + 2400);
        lo = std::fmin(lo, r);
        hi = std::fmax(hi, r);
    }
    CHECK(hi > 1.3 * lo);

    // On the fifth's rest: a strong partial a fifth above the note.
    Stereo fifth = render1(0.83f, 0.f);
    const double f1 = harmonic(fifth, note, 1), f5 = harmonic(fifth, note, std::pow(2.0, 7.0 / 12.0));
    std::printf("detune 0.83: fundamental %.3f, fifth above %.3f\n", f1, f5);
    CHECK(f5 > 0.5 * f1);
    CHECK(f5 < 2.0 * f1);

    // At the top: an octave above. A triangle has no second harmonic of its own, so
    // anything at twice the note is the second oscillator.
    Stereo octave = render1(1.f, 0.f);
    const double o1 = harmonic(octave, note, 1), o2 = harmonic(octave, note, 2);
    CHECK(o2 > 0.5 * o1);
    CHECK(harmonic(octave, note, std::pow(2.0, 7.0 / 12.0)) < 0.05 * o1);
    CHECK(harmonic(unison, note, 2) < 0.05 * harmonic(unison, note, 1));
}

TEST_CASE("Tide: sub adds the octave below, drive thickens without getting louder") {
    const int note = 57;
    Tide a, b;
    plain(a);
    plain(b);
    b.setParam(Tide::kSub, 1.f);
    Stereo without = held(a, note), with = held(b, note);
    CHECK(harmonic(without, note, 0.5) < 0.005);
    CHECK(harmonic(with, note, 0.5) > 0.2);
    CHECK(harmonic(with, note, 1) == doctest::Approx(harmonic(without, note, 1)).epsilon(0.25));

    // Drive: a triangle picks up odd harmonics as it is pushed into the filter's clipper.
    double rmsAt[3], thirdAt[3];
    int k = 0;
    for (float drive : {0.f, 0.5f, 1.f}) {
        Tide t;
        plain(t);
        t.setParam(Tide::kShape, 0.f);
        t.setParam(Tide::kDrive, drive);
        Stereo out = held(t, note);
        rmsAt[k] = rms(out.l, 24000, 48000);
        thirdAt[k] = harmonic(out, note, 3) / harmonic(out, note, 1);
        std::printf("drive %.1f: rms %.3f, 3rd/1st %.3f\n", (double)drive, rmsAt[k], thirdAt[k]);
        ++k;
    }
    // (Part way up the third harmonic dips first: the clipper's own third is out of phase
    // with the triangle's and cancels some of it before taking over.)
    CHECK(thirdAt[2] > 1.5 * thirdAt[0]);
    // Level stays within 6 dB across the whole range.
    CHECK(rmsAt[2] < 2.0 * rmsAt[0]);
    CHECK(rmsAt[2] > 0.5 * rmsAt[0]);
    CHECK(rmsAt[1] < 2.0 * rmsAt[0]);
    CHECK(rmsAt[1] > 0.5 * rmsAt[0]);
}

TEST_CASE("Tide: modulation opens the filter and adds vibrato") {
    const int note = 57;
    auto run = [&](float mod) {
        Tide t;
        plain(t);
        t.setParam(Tide::kShape, 0.f);
        t.setParam(Tide::kCutoff, 0.3f);
        t.setMod(mod);
        return held(t, note);
    };
    Stereo still = run(0.f), moved = run(1.f);
    // Vibrato: the pitch, read in 20 ms windows, wanders by a few percent.
    auto wander = [&](const Stereo& s) {
        double lo = 1e9, hi = 0.0;
        for (size_t at = 24000; at + 960 <= 48000; at += 960) {
            const double hz = crossingHz(s.l, at, at + 960);
            lo = std::fmin(lo, hz);
            hi = std::fmax(hi, hz);
        }
        return hi / lo;
    };
    std::printf("pitch wander: mod 0 %.4f, mod 1 %.4f\n", wander(still), wander(moved));
    CHECK(wander(still) < 1.01);
    CHECK(wander(moved) > 1.02);
    CHECK(wander(moved) < 1.06);
    // The centre of the vibrato is still the note.
    CHECK(crossingHz(moved.l, 24000, 48000) == doctest::Approx(220.0).epsilon(0.005));

    // The filter is further open: with a saw, far more of the second harmonic gets through.
    // (A 50 ms window, wide enough in frequency to take in the vibrato.)
    auto second = [&](float mod) {
        Tide t;
        plain(t);
        t.setParam(Tide::kCutoff, 0.3f);
        t.setMod(mod);
        Stereo out = held(t, note);
        return toneAmplitude(out.l, 24000, 26400, hzOf(note) * 2.0) / toneAmplitude(out.l, 24000, 26400, hzOf(note));
    };
    const double closed = second(0.f), opened = second(1.f);
    std::printf("2nd harmonic / fundamental: mod 0 %.4f, mod 1 %.4f\n", closed, opened);
    CHECK(opened > 3.0 * closed);
    // Half way is in between.
    const double halfway = second(0.5f);
    CHECK(halfway > closed);
    CHECK(halfway < opened);
}

TEST_CASE("Tide: retriggering and stealing do not click") {
    // Close the filter so the wave is smooth and a click would stand out.
    Tide t;
    plain(t);
    t.setParam(Tide::kShape, 0.f);
    t.setParam(Tide::kCutoff, 0.25f);
    t.setParam(kAmpMode, 0.5f);  // mono: every note retriggers the one voice
    t.noteOn(57, 1.f);
    Stereo a = render(t, 24000);
    float normal = 0.f;
    for (size_t i = 12001; i < 24000; ++i) normal = std::fmax(normal, std::fabs(a.l[i] - a.l[i - 1]));
    t.noteOn(57, 1.f);  // same note again
    Stereo b = render(t, 4800);
    t.noteOn(64, 1.f);  // a new pitch on the sounding voice
    Stereo c = render(t, 4800);
    float worst = 0.f;
    for (size_t i = 1; i < 4800; ++i) {
        worst = std::fmax(worst, std::fabs(b.l[i] - b.l[i - 1]));
        worst = std::fmax(worst, std::fabs(c.l[i] - c.l[i - 1]));
    }
    worst = std::fmax(worst, std::fabs(b.l[0] - a.l.back()));
    worst = std::fmax(worst, std::fabs(c.l[0] - b.l.back()));
    std::printf("largest sample step: steady %.4f, across retriggers %.4f\n", (double)normal, (double)worst);
    CHECK(worst < 3.f * normal);  // a higher note moves faster; a click would be 20 times this
}

TEST_CASE("Tide: publishes what its scene needs") {
    Tide t;
    plain(t);
    t.setParam(Tide::kShape, 0.f);
    t.setParam(Tide::kCutoff, 0.4f);
    t.setParam(Tide::kResonance, 0.3f);
    t.setParam(Tide::kSweep, 0.5f);
    t.setParam(Tide::kContour, timeValue(Tide::moduleInfo().pages[0].alt[2], 200.0));

    LiveState live;
    render(t, 640);
    t.publish(live);
    // Idle: the controls as set, a flat scope, nothing sounding.
    CHECK(live.voices == 0);
    CHECK(live.level == 0.f);
    CHECK(live.v[Tide::kLiveCutoff] == doctest::Approx(0.4f));
    CHECK(live.v[Tide::kLiveResonance] == doctest::Approx(0.3f));
    CHECK(live.v[Tide::kLiveFilterEnv] == 0.f);
    CHECK(live.v[Tide::kLiveShape] == 0.f);
    for (float s : live.scope) CHECK(s == 0.f);

    t.noteOn(60, 1.f);  // middle C: key tracking adds nothing here
    render(t, 960);     // 20 ms in: the filter envelope is near its top
    t.publish(live);
    CHECK(live.voices == 1);
    CHECK(live.lastNote == 60);
    CHECK(live.level > 0.05f);
    const float envEarly = live.v[Tide::kLiveFilterEnv], cutEarly = live.v[Tide::kLiveCutoff];
    CHECK(envEarly > 0.5f);
    CHECK(envEarly <= 1.f);
    // Effective cutoff = control + sweep * envelope, on the control's own scale:
    // 0.4 + 0.5 * 6.5 octaves * env / 8.81 octaves.
    CHECK(cutEarly == doctest::Approx(0.4f + 0.5f * 6.5f * envEarly / 8.813781f).epsilon(0.01));
    render(t, 48000);
    t.publish(live);
    CHECK(live.v[Tide::kLiveFilterEnv] == 0.f);
    CHECK(live.v[Tide::kLiveCutoff] == doctest::Approx(0.4f).epsilon(0.001));

    // The scope: one cycle, within +-1, the same picture each time it is read.
    int rises = 0;
    float lo = 0.f, hi = 0.f;
    for (int i = 0; i < 128; ++i) {
        lo = std::fmin(lo, live.scope[i]);
        hi = std::fmax(hi, live.scope[i]);
        if (live.scope[i] >= 0.f && live.scope[(i + 127) % 128] < 0.f) ++rises;
    }
    CHECK(rises == 1);  // wraps round as a single cycle
    CHECK(hi > 0.2f);
    CHECK(lo < -0.2f);
    CHECK(hi <= 1.f);
    CHECK(lo >= -1.f);
    LiveState again;
    render(t, 64 * 37);  // some other moment
    t.publish(again);
    float drift = 0.f;
    for (int i = 0; i < 128; ++i) drift = std::fmax(drift, std::fabs(again.scope[i] - live.scope[i]));
    CHECK(drift < 0.05f * (hi - lo));

    // Still steady with the sub mixed in, whose cycle is two of the note's.
    t.setParam(Tide::kSub, 1.f);
    render(t, 9600);
    LiveState s1, s2;
    t.publish(s1);
    render(t, 64 * 41);
    t.publish(s2);
    drift = 0.f;
    for (int i = 0; i < 128; ++i) drift = std::fmax(drift, std::fabs(s2.scope[i] - s1.scope[i]));
    CHECK(drift < 0.05f * (hi - lo));

    // Modulation and key tracking show in the published cutoff.
    t.setMod(1.f);
    render(t, 9600);
    t.publish(live);
    CHECK(live.v[Tide::kLiveCutoff] == doctest::Approx(0.4f + 1.5f / 8.813781f).epsilon(0.005));
    t.setMod(0.f);
    t.noteOn(84, 1.f);  // two octaves up: one octave of tracking
    render(t, 48000);
    t.publish(live);
    CHECK(live.voices == 2);
    CHECK(live.lastNote == 84);
    CHECK(live.v[Tide::kLiveCutoff] == doctest::Approx(0.4f + 1.f / 8.813781f).epsilon(0.005));

    // The scope fades with the note and is flat again afterwards.
    t.allNotesOff();
    render(t, 4800);
    t.publish(live);
    CHECK(live.voices == 0);
    for (float s : live.scope) CHECK(s == 0.f);
}
