// SPDX-License-Identifier: GPL-3.0-or-later
// nami.arcade: tuning, the waves, the clean-to-raw dial, the arpeggio, the slide, the delayed
// vibrato, the stepped volume, a golden render, the same output however the stream is cut,
// and what it publishes for its scene.
//
// With NR_VOICING_WAVS set to a folder, "Arcade: voicings" also writes each voicing it plays
// as a 32-bit float WAV there.
#include <algorithm>
#include <cinttypes>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <set>
#include <string>
#include <vector>

#include "doctest.h"
#include "dsp/denormal.h"
#include "engines/inst/arcade.h"
#include "engines/registry.h"
#include "inst_test_util.h"

using namespace nr;
using namespace nrtest;

namespace {

const ModuleInfo& info() { return Arcade::moduleInfo(); }
const ParamInfo& paramOf(int index) { return *paramAt(info(), index); }

float waveValue(int wave) { return stepValue(wave, Arcade::kWaves); }
float arpValue(int mode) { return stepValue(mode, Arcade::kArpModes); }

// An Arcade held at full level, clean, with nothing moving the pitch: most tests change one
// thing from here.
void plain(Arcade& a) {
    a.setParam(kAmpAttack, 0.f);
    a.setParam(kAmpSustain, 1.f);
    a.setParam(kAmpRelease, valueFor(kAmpPage.main[3], 20.0));
    a.setParam(kAmpVelocity, 0.f);
    a.setParam(Arcade::kRaw, 0.f);
    a.setParam(Arcade::kSlide, 0.5f);
    a.setParam(Arcade::kVibrato, 0.f);
}

Stereo held(Arcade& a, int note, int frames = 48000, float velocity = 0.8f) {
    a.noteOn(note, velocity);
    return render(a, frames);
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
    u16(3);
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

// The pitch of each 800-frame stretch (a 60 Hz frame), by zero crossings.
std::vector<double> framePitches(const std::vector<float>& x, size_t from, int frames) {
    std::vector<double> out;
    for (int k = 0; k < frames; ++k) out.push_back(crossingHz(x, from + (size_t)k * 800 + 40, from + (size_t)(k + 1) * 800 - 40));
    return out;
}

}  // namespace

TEST_CASE("Arcade: module info") {
    CHECK(std::string(info().id) == "nami.arcade");
    CHECK(std::string(info().name) == "Arcade");
    CHECK(info().kind == ModuleKind::Synth);
    CHECK(info().pageCount == 3);
    const char* ids[8] = {"wave", "arp", "slide", "raw", "sweep", "speed", "time", "detune"};
    for (int i = 0; i < 8; ++i) {
        REQUIRE(paramAt(info(), i));
        CHECK(std::string(paramAt(info(), i)->id) == ids[i]);
    }
    const char* more[4] = {"vibrato", "delay", "rate", "frame"};
    CHECK(std::string(info().pages[2].name) == "vibrato");
    for (int i = 0; i < 4; ++i) {
        REQUIRE(paramAt(info(), 16 + i));
        CHECK(std::string(paramAt(info(), 16 + i)->id) == more[i]);
    }
    char buf[32];
    formatParam(paramOf(Arcade::kWave), waveValue(Arcade::kMetal), buf, sizeof buf);
    CHECK(std::string(buf) == "metal");
    formatParam(paramOf(Arcade::kSlide), 1.f, buf, sizeof buf);
    CHECK(std::string(buf) == "48 st");
    Arcade a;
    CHECK(&a.info() == &info());
}

TEST_CASE("Arcade: the pitched waves play in tune, clean and raw") {
    for (int wave : {(int)Arcade::kPulse12, (int)Arcade::kSquare, (int)Arcade::kTriangle, (int)Arcade::kSaw}) {
        for (float raw : {0.f, 1.f}) {
            for (int note : {36, 57, 81}) {
                // (Raw, a high note's folded partials land near its fundamental and pull the
                // measurement; the oscillator runs at the same rate either way.)
                if (raw > 0.f && note > 70) continue;
                Arcade a;
                plain(a);
                a.setParam(Arcade::kWave, waveValue(wave));
                a.setParam(Arcade::kRaw, raw);
                const Stereo out = held(a, note);
                CAPTURE(wave);
                CAPTURE(raw);
                CAPTURE(note);
                // Low-passed to the fundamental first, so the edges do not pull the estimate.
                const double f0 = noteHz(note);
                const std::vector<float> fund = lowpass(lowpass(out.l, 1.3 * f0), 1.3 * f0);
                CHECK(std::fabs(cents(periodHz(fund, 12000, 48000, f0), f0)) < 2.0);
                CHECK(harmonic(out, note, 1) > 0.05);
            }
        }
    }
}

TEST_CASE("Arcade: pulse widths, the stepped triangle and saw, and the two noises") {
    const int note = 45;   // 110 Hz
    auto wave = [&](int w, float raw) {
        Arcade a;
        plain(a);
        a.setParam(Arcade::kWave, waveValue(w));
        a.setParam(Arcade::kRaw, raw);
        return held(a, note);
    };
    // A pulse of width 1/n has no nth harmonic: square no 2nd, 25 % no 4th, 12.5 % no 8th.
    const Stereo sq = wave(Arcade::kSquare, 0.f), p25 = wave(Arcade::kPulse25, 0.f), p12 = wave(Arcade::kPulse12, 0.f);
    CHECK(harmonic(sq, note, 2) < 0.01 * harmonic(sq, note, 1));
    CHECK(harmonic(p25, note, 4) < 0.02 * harmonic(p25, note, 1));
    CHECK(harmonic(p25, note, 2) > 0.5 * harmonic(p25, note, 1));
    CHECK(harmonic(p12, note, 8) < 0.02 * harmonic(p12, note, 1));
    CHECK(harmonic(p12, note, 4) > 0.5 * harmonic(p12, note, 1));

    // Raw: the triangle and the saw are staircases of sixteen levels. (Volume steps too, but it
    // is held through the sustain, so the levels seen are the wave's.)
    for (int w : {(int)Arcade::kTriangle, (int)Arcade::kSaw}) {
        const Stereo raw = wave(w, 1.f), clean = wave(w, 0.f);
        std::set<float> levels, cleanLevels;
        for (size_t i = 24000; i < 48000; ++i) {
            levels.insert(raw.l[i]);
            cleanLevels.insert(clean.l[i]);
        }
        CAPTURE(w);
        CHECK(levels.size() <= 16);
        CHECK(levels.size() >= 15);
        CHECK(cleanLevels.size() > 200);
    }

    // Long noise has no pitch: no lag repeats it. Metal is a loop of 31 clock steps, so it
    // repeats every two cycles of the note (it sounds an octave down).
    auto repeatAt = [](const std::vector<float>& x, size_t lag) {
        double s = 0, e = 0;
        for (size_t i = 24000; i < 40000; ++i) {
            s += (double)x[i] * x[i + lag];
            e += (double)x[i] * x[i];
        }
        return s / e;
    };
    const Stereo noise = wave(Arcade::kNoise, 1.f), metal = wave(Arcade::kMetal, 1.f);
    const size_t twoCycles = (size_t)std::lround(2.0 * 48000.0 / noteHz(note));
    double best = -1.0;
    for (size_t lag = twoCycles - 3; lag <= twoCycles + 3; ++lag) best = std::max(best, repeatAt(metal.l, lag));
    std::printf("arcade: metal repeats every two cycles with correlation %.3f; long noise %.3f\n", best,
                repeatAt(noise.l, twoCycles));
    CHECK(best > 0.8);
    CHECK(std::fabs(repeatAt(noise.l, twoCycles)) < 0.2);
    // Noise follows the key: higher notes are brighter.
    Arcade lo, hi;
    plain(lo);
    plain(hi);
    lo.setParam(Arcade::kWave, waveValue(Arcade::kNoise));
    hi.setParam(Arcade::kWave, waveValue(Arcade::kNoise));
    CHECK(centroid(held(lo, 40).l, 24000, 33600) < 0.7 * centroid(held(hi, 76).l, 24000, 33600));
}

TEST_CASE("Arcade: clean is band-limited, raw folds back") {
    // A high square: at clean what lies between the harmonics is small; raw has much more.
    const int note = 93;   // 1760 Hz
    // The share of the energy that is not at a harmonic: what folded back.
    auto between = [&](float raw) {
        Arcade a;
        plain(a);
        a.setParam(Arcade::kRaw, raw);
        const Stereo out = held(a, note);
        const double total = rms(out.l, 24000, 48000) * rms(out.l, 24000, 48000);
        double on = 0.0;
        for (int h = 1; h * noteHz(note) < 24000.0; ++h) {
            const double amp = harmonic(out, note, h);
            on += 0.5 * amp * amp;
        }
        return std::fmax(0.0, total - on) / total;
    };
    const double clean = between(0.f), raw = between(1.f);
    std::printf("arcade: a 1760 Hz square, what lies between the harmonics: clean %.4f, raw %.4f\n", clean, raw);
    CHECK(clean < 0.01);
    CHECK(raw > 0.02);
    CHECK(raw > 4.0 * clean);
}

TEST_CASE("Arcade: the arpeggio turns a chord into one voice stepping through it on the frame clock") {
    Arcade a;
    plain(a);
    a.setParam(Arcade::kWave, waveValue(Arcade::kTriangle));
    a.setParam(Arcade::kArp, arpValue(Arcade::kArpUp));
    a.setParam(Arcade::kSpeed, stepValue(0, Arcade::kSpeeds));   // a step every frame, 60 Hz
    for (int n : {64, 57, 60}) a.noteOn(n, 0.8f);               // A3 C4 E4, pressed out of order
    const Stereo out = render(a, 9600);
    LiveState live;
    a.publish(live);
    CHECK(live.voices == 1);
    CHECK(live.v[Arcade::kLiveHeld] == 3.f);
    CHECK(live.v[Arcade::kLiveHeld0] == 57.f);
    CHECK(live.v[Arcade::kLiveHeld0 + 2] == 64.f);
    // Each 800-frame stretch is one note of the pattern, lowest first, round and round.
    const std::vector<double> got = framePitches(out.l, 0, 9);
    const int want[9] = {57, 60, 64, 57, 60, 64, 57, 60, 64};
    for (int k = 0; k < 9; ++k) {
        CAPTURE(k);
        CHECK(std::fabs(cents(got[(size_t)k], noteHz(want[k]))) < 15.0);
    }
    // Let go of the first key: the others go on. Let go of them all: it stops.
    a.noteOff(64);
    render(a, 4800);
    a.publish(live);
    CHECK(live.voices == 1);
    CHECK(live.v[Arcade::kLiveHeld] == 2.f);
    a.noteOff(57);
    a.noteOff(60);
    render(a, 4800);
    CHECK(peak(render(a, 4800)) == 0.f);

    // Down, and two frames a step at 50 Hz: 1920 frames a note.
    Arcade d;
    plain(d);
    d.setParam(Arcade::kWave, waveValue(Arcade::kTriangle));
    d.setParam(Arcade::kArp, arpValue(Arcade::kArpDown));
    d.setParam(Arcade::kSpeed, stepValue(1, Arcade::kSpeeds));
    d.setParam(Arcade::kFrame, 1.f);
    for (int n : {57, 60, 64}) d.noteOn(n, 0.8f);
    const Stereo down = render(d, 1920 * 4);
    const int order[4] = {64, 60, 57, 64};
    for (int k = 0; k < 4; ++k) {
        CAPTURE(k);
        CHECK(std::fabs(cents(crossingHz(down.l, (size_t)k * 1920 + 100, (size_t)(k + 1) * 1920 - 100), noteHz(order[k]))) < 15.0);
    }

    // Off: a voice each.
    Arcade p;
    plain(p);
    for (int n : {57, 60, 64}) p.noteOn(n, 0.8f);
    render(p, 960);
    p.publish(live);
    CHECK(live.voices == 3);
    // Turned on with keys down: everything is let go rather than left hanging.
    p.setParam(Arcade::kArp, arpValue(Arcade::kArpUp));
    render(p, 4800);
    CHECK(peak(render(p, 4800)) == 0.f);
}

TEST_CASE("Arcade: the slide brings each note home; the vibrato waits for its delay") {
    // Slide +12: the note starts an octave up and falls to the key over the slide time.
    Arcade a;
    plain(a);
    a.setParam(Arcade::kWave, waveValue(Arcade::kTriangle));
    a.setParam(Arcade::kSlide, 0.5f + 0.5f * 12.f / 48.f);
    a.setParam(Arcade::kSlideTime, valueFor(paramOf(Arcade::kSlideTime), 200.0));
    const Stereo out = held(a, 57);
    const double start = crossingHz(out.l, 0, 960), end = crossingHz(out.l, 19200, 28800);
    std::printf("arcade: slide +12 over 200 ms: %.1f Hz at the start, %.1f Hz after 0.4 s\n", start, end);
    CHECK(start > 1.7 * noteHz(57));
    CHECK(std::fabs(cents(end, noteHz(57))) < 5.0);

    // Vibrato with a 300 ms delay: steady before, moving after.
    Arcade v;
    plain(v);
    v.setParam(Arcade::kWave, waveValue(Arcade::kTriangle));
    v.setParam(Arcade::kVibrato, 1.f);
    v.setParam(Arcade::kDelay, 0.15f);   // 300 ms
    const Stereo vib = held(v, 57, 72000);
    auto wander = [&](size_t from, size_t to) {
        double lo = 1e9, hi = 0.0;
        for (size_t at = from; at + 960 <= to; at += 960) {
            const double hz = crossingHz(vib.l, at, at + 960);
            lo = std::fmin(lo, hz);
            hi = std::fmax(hi, hz);
        }
        return hi / lo;
    };
    std::printf("arcade: vibrato pitch wander before the delay %.4f, after %.4f\n", wander(0, 13440), wander(33600, 72000));
    CHECK(wander(0, 13440) < 1.005);
    CHECK(wander(33600, 72000) > 1.06);
}

TEST_CASE("Arcade: raw steps the volume on the frame clock") {
    // A slow decay, raw: the level changes only every 800 frames, through a few levels.
    Arcade a;
    plain(a);
    a.setParam(Arcade::kWave, waveValue(Arcade::kSquare));
    a.setParam(Arcade::kRaw, 1.f);
    a.setParam(kAmpSustain, 0.f);
    a.setParam(kAmpDecay, valueFor(kAmpPage.main[1], 600.0));
    const Stereo out = held(a, 45, 48000);
    // A square at raw is two levels times the volume, so its peaks in each frame are the volume.
    std::vector<float> perFrame;
    for (size_t f = 0; f + 800 <= 48000; f += 800) perFrame.push_back(peak(out.l, f + 20, f + 780));
    int changesInside = 0;
    for (size_t f = 0; f + 800 <= 48000; f += 800)
        changesInside += peak(out.l, f + 20, f + 400) != peak(out.l, f + 400, f + 780) ? 1 : 0;
    std::set<float> levels(perFrame.begin(), perFrame.end());
    std::printf("arcade: raw decay over 600 ms: %zu levels, %d frames change inside themselves\n", levels.size(), changesInside);
    CHECK(changesInside == 0);
    CHECK(levels.size() >= 5);
    CHECK(levels.size() <= 16);
    // Clean: the volume is smooth.
    Arcade c;
    plain(c);
    c.setParam(kAmpSustain, 0.f);
    c.setParam(kAmpDecay, valueFor(kAmpPage.main[1], 600.0));
    const Stereo smooth = held(c, 45, 48000);
    CHECK(peak(smooth.l, 4800 + 20, 4800 + 400) > 1.01f * peak(smooth.l, 4800 + 400, 4800 + 780));
}

TEST_CASE("Arcade: the duty sweep and detune move the sound") {
    const int note = 45;
    auto spread = [&](float sweep, float detune, float raw) {
        Arcade a;
        plain(a);
        a.setParam(Arcade::kWave, waveValue(Arcade::kPulse12));
        a.setParam(Arcade::kSweep, sweep);
        a.setParam(Arcade::kDetune, detune);
        a.setParam(Arcade::kRaw, raw);
        const Stereo out = held(a, note, 96000);
        // How much the second harmonic's share changes from one 50 ms stretch to the next.
        double lo = 1e9, hi = 0.0;
        for (size_t at = 4800; at + 2400 <= 96000; at += 2400) {
            const double r = toneAmplitude(out.l, at, at + 2400, noteHz(note) * 2) / toneAmplitude(out.l, at, at + 2400, noteHz(note));
            lo = std::fmin(lo, r);
            hi = std::fmax(hi, r);
        }
        return hi - lo;
    };
    const double still = spread(0.f, 0.f, 0.f), swept = spread(0.6f, 0.f, 0.f), stepped = spread(0.6f, 0.f, 1.f);
    const double detuned = spread(0.f, 0.7f, 0.f);
    std::printf("arcade: second-harmonic swing: still %.3f, swept %.3f, swept raw %.3f, detuned %.3f\n", still, swept, stepped,
                detuned);
    CHECK(still < 0.02);
    CHECK(swept > 0.3);
    CHECK(stepped > 0.3);
    CHECK(detuned > 0.1);
}

TEST_CASE("Arcade: retriggering does not click at the clean end") {
    Arcade a;
    plain(a);
    a.setParam(Arcade::kWave, waveValue(Arcade::kTriangle));
    a.setParam(kAmpMode, 0.5f);
    a.noteOn(57, 1.f);
    Stereo first = render(a, 24000);
    const float normal = maxStep(first.l, 12000, 24000);
    a.noteOn(64, 1.f);
    Stereo second = render(a, 4800);
    float worst = std::fmax(maxStep(second.l, 0, 4800), std::fabs(second.l[0] - first.l.back()));
    std::printf("arcade: largest step %.4f steady, %.4f across a retrigger\n", (double)normal, (double)worst);
    CHECK(worst < 2.f * normal);
}

TEST_CASE("Arcade: publishes what its scene needs") {
    Arcade a;
    plain(a);
    a.setParam(Arcade::kWave, waveValue(Arcade::kPulse25));
    LiveState live;
    render(a, 640);
    a.publish(live);
    CHECK(live.voices == 0);
    CHECK(live.v[Arcade::kLiveDuty] == doctest::Approx(0.25f));
    CHECK(live.v[Arcade::kLiveArpStep] == -1.f);
    for (float s : live.scope) CHECK(s == 0.f);
    a.setParam(Arcade::kSlide, 1.f);
    a.setParam(Arcade::kSlideTime, 1.f);   // two seconds
    a.noteOn(60, 1.f);
    render(a, 4800);
    a.publish(live);
    CHECK(live.voices == 1);
    CHECK(live.v[Arcade::kLiveNotes] == 1.f);
    CHECK(live.v[Arcade::kLiveSlide] > 0.8f);
    CHECK(live.v[Arcade::kLiveVolume] > 0.5f);
    // The scope holds still on a steady note.
    a.setParam(Arcade::kSlide, 0.5f);
    a.noteOn(60, 1.f);
    render(a, 24000);
    LiveState s1, s2;
    a.publish(s1);
    render(a, 64 * 37);
    a.publish(s2);
    float lo = 0.f, hi = 0.f, drift = 0.f;
    for (int i = 0; i < 128; ++i) {
        lo = std::fmin(lo, s1.scope[i]);
        hi = std::fmax(hi, s1.scope[i]);
        drift = std::fmax(drift, std::fabs(s2.scope[i] - s1.scope[i]));
    }
    CHECK(hi > 0.2f);
    CHECK(lo < -0.2f);
    CHECK(drift < 0.1f * (hi - lo));
    a.allNotesOff();
    render(a, 9600);
    a.publish(live);
    CHECK(live.voices == 0);
    for (float s : live.scope) CHECK(s == 0.f);
}

TEST_CASE("Arcade: deterministic, and the same however the stream is cut") {
    auto perform = [](Arcade& a, int frame) {
        if (frame % 2000 == 0) a.noteOn(40 + (frame / 2000) * 7 % 40, 0.4f + 0.1f * (float)((frame / 2000) % 6));
        if (frame % 2000 == 1500) a.noteOff(40 + ((frame - 1500) / 2000) * 7 % 40);
        if (frame % 3000 == 0) {
            static const int kIndices[13] = {0, 1, 2, 3, 4, 5, 6, 7, 16, 17, 18, 19, kAmpDecay};
            a.setParam(kIndices[(frame / 3000) % 13], 0.1f + 0.8f * (float)((frame / 3000) % 5) / 4.f);
        }
        if (frame % 3500 == 0) a.setPitchBend(-2.f + (float)((frame / 3500) % 5));
        if (frame % 4500 == 0) a.setTranspose(-5.f + 2.f * (float)((frame / 4500) % 5));
        if (frame % 5000 == 0) a.setMod((float)((frame / 5000) % 3) * 0.5f);
    };
    Stereo outs[3];
    for (int pass = 0; pass < 3; ++pass) {
        Arcade a;
        a.setParam(Arcade::kArp, arpValue(Arcade::kArpBounce));
        a.setParam(Arcade::kSweep, 0.5f);
        a.setParam(Arcade::kVibrato, 0.5f);
        Rng cuts(17u + (uint32_t)pass);
        outs[pass] = silence(96000);
        int at = 0;
        while (at < 96000) {
            if (at % 100 == 0) perform(a, at);
            int n = pass == 0 ? 100 - at % 100 : 1 + cuts.below(pass == 1 ? 7 : 64);
            if (n > 100 - at % 100) n = 100 - at % 100;
            a.render(&outs[pass].l[(size_t)at], &outs[pass].r[(size_t)at], n, HostClock());
            at += n;
        }
    }
    CHECK(peak(outs[0]) > 0.05f);
    CHECK(allFinite(outs[0]));
    CHECK(outs[0].sameAs(outs[1]));
    CHECK(outs[0].sameAs(outs[2]));
}

TEST_CASE("Arcade: golden render") {
    // Every wave in turn, at a raw setting of its own, plays a chord, an arpeggio of it, a run
    // with a slide, and a held note with vibrato. Statistics everywhere; the hash only on the
    // Linux x86-64 build the tests run on.
    enableFlushToZero();
    Stereo all;
    for (int w = 0; w < Arcade::kWaves; ++w) {
        Arcade a;
        a.setParam(Arcade::kWave, waveValue(w));
        a.setParam(Arcade::kRaw, (float)w / (float)(Arcade::kWaves - 1));
        a.setParam(Arcade::kSweep, w < 3 ? 0.5f : 0.f);
        a.setParam(Arcade::kDetune, w % 2 ? 0.4f : 0.f);
        for (int n : {48, 55, 64}) a.noteOn(n, 0.7f);
        all.append(render(a, 9600));
        for (int n : {48, 55, 64}) a.noteOff(n);
        a.setParam(Arcade::kArp, arpValue(1 + w % 4));
        for (int n : {48, 55, 64}) a.noteOn(n, 0.7f);
        all.append(render(a, 9600));
        for (int n : {48, 55, 64}) a.noteOff(n);
        a.setParam(Arcade::kArp, arpValue(Arcade::kArpOff));
        a.setParam(Arcade::kSlide, 0.75f);
        for (int k = 0; k < 4; ++k) {
            a.noteOn(60 + 3 * k, 0.6f);
            all.append(render(a, 2400));
            a.noteOff(60 + 3 * k);
        }
        a.setParam(Arcade::kSlide, 0.5f);
        a.setParam(Arcade::kVibrato, 0.7f);
        a.noteOn(67, 1.f);
        all.append(render(a, 24000));
        a.noteOff(67);
        all.append(render(a, 4800));
    }
    const uint64_t h = fnv(all.l) ^ (fnv(all.r) * 31u);
    const double r = rms(all.l, 0, all.frames());
    std::printf("[golden] arcade: %zu frames, peak %.4f, rms %.4f, hash %016" PRIx64 "\n", all.frames(), (double)peak(all), r, h);
    CHECK(allFinite(all));
    CHECK(peak(all) > 0.2f);
    CHECK(peak(all) < 1.41f);
    CHECK(r > 0.02);
#if defined(__x86_64__) && defined(__linux__)
    CHECK(h == 0x8ffe923964b975ecull);
#endif
}

TEST_CASE("Arcade: voicings") {
    struct Voicing {
        const char* name;
        int wave, arp, speed;
        float slideSt, slideMs, raw, sweep, detune, vibrato, delayMs;
        float decayMs, sustain, releaseMs;
        int notes[3];
    };
    const Voicing voicings[] = {
        {"lead", Arcade::kPulse25, 0, 1, 0.f, 50.f, 0.6f, 0.f, 0.f, 0.45f, 350.f, 600.f, 0.7f, 120.f, {72, 0, 0}},
        {"arp", Arcade::kPulse12, 1, 0, 0.f, 50.f, 0.7f, 0.f, 0.f, 0.f, 0.f, 800.f, 0.6f, 80.f, {60, 64, 67}},
        {"laser", Arcade::kSquare, 0, 1, 36.f, 180.f, 0.8f, 0.f, 0.f, 0.f, 0.f, 220.f, 0.f, 60.f, {72, 0, 0}},
        {"kick", Arcade::kTriangle, 0, 1, 24.f, 60.f, 0.9f, 0.f, 0.f, 0.f, 0.f, 160.f, 0.f, 40.f, {40, 0, 0}},
        {"snare", Arcade::kNoise, 0, 1, 12.f, 40.f, 0.9f, 0.f, 0.f, 0.f, 0.f, 140.f, 0.f, 40.f, {76, 0, 0}},
        {"hat", Arcade::kNoise, 0, 1, 0.f, 50.f, 1.f, 0.f, 0.f, 0.f, 0.f, 50.f, 0.f, 30.f, {96, 0, 0}},
        {"bass", Arcade::kTriangle, 0, 1, 0.f, 50.f, 0.8f, 0.f, 0.f, 0.f, 0.f, 600.f, 0.8f, 60.f, {36, 0, 0}},
        {"pad", Arcade::kPulse12, 0, 1, 0.f, 50.f, 0.2f, 0.45f, 0.5f, 0.2f, 600.f, 2000.f, 0.8f, 600.f, {60, 64, 67}},
    };
    const char* dir = std::getenv("NR_VOICING_WAVS");
    for (const Voicing& v : voicings) {
        Arcade a;
        a.setParam(Arcade::kWave, waveValue(v.wave));
        a.setParam(Arcade::kArp, arpValue(v.arp));
        a.setParam(Arcade::kSpeed, stepValue(v.speed, Arcade::kSpeeds));
        a.setParam(Arcade::kSlide, 0.5f + 0.5f * v.slideSt / 48.f);
        a.setParam(Arcade::kSlideTime, valueFor(paramOf(Arcade::kSlideTime), v.slideMs));
        a.setParam(Arcade::kRaw, v.raw);
        a.setParam(Arcade::kSweep, v.sweep);
        a.setParam(Arcade::kDetune, v.detune);
        a.setParam(Arcade::kVibrato, v.vibrato);
        a.setParam(Arcade::kDelay, v.delayMs / 2000.f);
        a.setParam(kAmpAttack, 0.f);
        a.setParam(kAmpDecay, valueFor(kAmpPage.main[1], v.decayMs));
        a.setParam(kAmpSustain, v.sustain);
        a.setParam(kAmpRelease, valueFor(kAmpPage.main[3], v.releaseMs));
        Stereo out;
        // The notes held for a second, then four short hits.
        for (int n : v.notes)
            if (n) a.noteOn(n, 0.8f);
        out.append(render(a, 48000));
        for (int n : v.notes)
            if (n) a.noteOff(n);
        out.append(render(a, 12000));
        for (int k = 0; k < 4; ++k) {
            a.noteOn(v.notes[0] + (k % 2) * 7, 0.6f + 0.1f * (float)k);
            out.append(render(a, 6000));
            a.noteOff(v.notes[0] + (k % 2) * 7);
            out.append(render(a, 6000));
        }
        CAPTURE(v.name);
        CHECK(allFinite(out));
        CHECK(peak(out) > 0.05f);
        CHECK(peak(out) < 1.41f);
        std::printf("[voicing] arcade %-6s peak %.3f rms %.3f\n", v.name, (double)peak(out), rms(out.l, 0, 48000));
        if (dir) writeWav(std::string(dir) + "/arcade-" + v.name + ".wav", out);
    }
}
