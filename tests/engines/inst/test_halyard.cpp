// SPDX-License-Identifier: GPL-3.0-or-later
// nami.halyard: tuning, what each control does, pitch moves without clicks, and what it
// publishes for its scene.
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "doctest.h"
#include "engines/inst/halyard.h"
#include "inst_test_util.h"

using namespace nr;
using namespace nrtest;

namespace {

float timeValue(const ParamInfo& p, double ms) { return valueFor(p, ms); }

const ParamInfo& ringInfo() { return Halyard::moduleInfo().pages[0].main[1]; }

// A Halyard held at full level with no body: what most tests change one thing from.
void plain(Halyard& h) {
    h.setParam(kAmpAttack, 0.f);
    h.setParam(kAmpSustain, 1.f);
    h.setParam(kAmpRelease, timeValue(kAmpPage.main[3], 20.0));
    h.setParam(kAmpVelocity, 0.f);
    h.setParam(Halyard::kBody, 0.f);
}

// The strongest component between lo and hi Hz (coarse scan, then a fine one).
double strongestHz(const std::vector<float>& x, size_t from, size_t to, double lo, double hi) {
    double best = lo, bestA = -1.0;
    for (double f = lo; f <= hi; f += 1.0) {
        const double a = toneAmplitude(x, from, to, f);
        if (a > bestA) {
            bestA = a;
            best = f;
        }
    }
    const double c = best;
    for (double f = c - 1.0; f <= c + 1.0; f += 0.05) {
        const double a = toneAmplitude(x, from, to, f);
        if (a > bestA) {
            bestA = a;
            best = f;
        }
    }
    return best;
}

// Window levels of the fundamental, corrected for a known steady decay.
double beating(const std::vector<float>& fund, double t60) {
    double lo = 1e9, hi = 0.0;
    for (size_t at = 14400; at + 2400 <= 110400; at += 2400) {
        const double t = (double)at / 48000.0;
        const double r = rms(fund, at, at + 2400) * std::pow(10.0, 3.0 * t / t60);
        lo = std::fmin(lo, r);
        hi = std::fmax(hi, r);
    }
    return hi / lo;
}

}  // namespace

TEST_CASE("Halyard: module info") {
    const ModuleInfo& info = Halyard::moduleInfo();
    CHECK(std::string(info.id) == "nami.halyard");
    CHECK(std::string(info.name) == "Halyard");
    CHECK(info.kind == ModuleKind::Synth);
    CHECK(info.pageCount == 2);
    // The green control is called decay; its id is "ring" because the AMP page has a "decay".
    const char* ids[8] = {"pluck", "ring", "tone", "body", "strings", "stretch", "mute", "drive"};
    const char* names[8] = {"pluck", "decay", "tone", "body", "strings", "stretch", "mute", "drive"};
    for (int i = 0; i < 8; ++i) {
        REQUIRE(paramAt(info, i));
        CHECK(std::string(paramAt(info, i)->id) == ids[i]);
        CHECK(std::string(paramAt(info, i)->name) == names[i]);
    }
    Halyard h;
    CHECK(&h.info() == &info);
}

TEST_CASE("Halyard: a default note is about as loud as Tide's") {
    Halyard h;
    h.noteOn(60, 0.8f);
    Stereo out = render(h, 48000);
    std::printf("halyard: default note peaks at %.3f\n", (double)peak(out));
    CHECK(peak(out) > 0.2f);
    CHECK(peak(out) < 0.5f);
    for (int note : {24, 36, 48, 72, 84, 96}) {
        Halyard k;
        k.noteOn(note, 0.8f);
        CAPTURE(note);
        const float p = peak(render(k, 24000));
        CHECK(p > 0.15f);
        CHECK(p < 0.6f);
    }
}

TEST_CASE("Halyard: in tune within 3 cents from MIDI 24 to 96") {
    struct Setting {
        float tone, stretch;
    };
    const Setting settings[] = {{0.55f, 0.1f}, {0.f, 0.f}, {1.f, 0.f}, {0.55f, 1.f}};
    for (const Setting& s : settings) {
        double worst = 0.0;
        for (int note : {24, 30, 36, 48, 60, 72, 84, 90, 96}) {
            Halyard h;
            plain(h);
            h.setParam(Halyard::kDecay, 1.f);  // 20 s: a long, steady stretch to measure
            h.setParam(Halyard::kTone, s.tone);
            h.setParam(Halyard::kStretch, s.stretch);
            h.noteOn(note, 1.f);
            const Stereo out = render(h, 72000);
            const double want = noteHz(note);
            // Eight poles at 1.3 times the note: with stretch the second partial is not
            // harmonic, and any of it left in would pull the autocorrelation peak.
            const std::vector<float> fund = lowpass(lowpass(out.l, 1.3 * want), 1.3 * want);
            const double got = periodHz(fund, 14400, 62400, want);
            const double c = cents(got, want);
            worst = std::fmax(worst, std::fabs(c));
            CAPTURE(note);
            CAPTURE(s.tone);
            CAPTURE(s.stretch);
            CHECK(std::fabs(c) < 3.0);
        }
        std::printf("halyard tuning, tone %.2f stretch %.2f: worst %.2f cents over MIDI 24..96\n", (double)s.tone,
                    (double)s.stretch, worst);
    }
}

TEST_CASE("Halyard: stays in tune under bend, transposition, and glide") {
    auto measure = [](Halyard& h, int note, double shift, int frames) {
        const Stereo out = render(h, frames);
        const double want = noteHz(note + shift);
        return cents(periodHz(lowpass(out.l, 1.4 * want), (size_t)frames - 43200, (size_t)frames, want), want);
    };
    {
        Halyard h;
        plain(h);
        h.setParam(Halyard::kDecay, 1.f);
        h.setPitchBend(2.f);
        h.noteOn(57, 1.f);
        const double c = measure(h, 57, 2.0, 60000);
        std::printf("bend +2: %.2f cents\n", c);
        CHECK(std::fabs(c) < 3.0);
    }
    {
        Halyard h;
        plain(h);
        h.setParam(Halyard::kDecay, 1.f);
        h.noteOn(57, 1.f);
        render(h, 4800);
        h.setTranspose(-12.f);  // the tape at half speed, under a ringing string
        const double c = measure(h, 57, -12.0, 60000);
        std::printf("tape at half speed: %.2f cents\n", c);
        CHECK(std::fabs(c) < 3.0);
    }
    {
        Halyard h;
        plain(h);
        h.setParam(Halyard::kDecay, 1.f);
        h.setParam(kAmpMode, 1.f);  // legato: the second note slides the same string
        h.setParam(kAmpGlide, timeValue(kAmpPage.alt[1], 120.0));
        h.noteOn(57, 1.f);
        render(h, 9600);
        h.noteOn(64, 1.f);
        const double c = measure(h, 64, 0.0, 60000);
        std::printf("legato glide to a fifth above: %.2f cents\n", c);
        CHECK(std::fabs(c) < 3.0);
    }
}

TEST_CASE("Halyard: bends, glides, and tape moves do not click") {
    Halyard h;
    plain(h);
    h.setParam(Halyard::kTone, 0.15f);  // a smooth wave, so a click would stand out
    h.setParam(Halyard::kDecay, 1.f);
    h.setParam(kAmpMode, 1.f);
    h.setParam(kAmpGlide, timeValue(kAmpPage.alt[1], 60.0));
    h.noteOn(52, 1.f);
    Stereo a = render(h, 24000);
    const float natural = maxStep(a.l, 12000, 24000);
    Stereo b;
    h.setPitchBend(7.f);
    b.append(render(h, 4800));
    h.setPitchBend(0.f);
    b.append(render(h, 4800));
    h.setTranspose(-12.f);
    b.append(render(h, 4800));
    h.setTranspose(0.f);
    b.append(render(h, 4800));
    h.noteOn(55, 1.f);  // legato: a glide, no new pluck
    b.append(render(h, 4800));
    float worst = maxStep(b.l, 0, b.frames());
    worst = std::fmax(worst, std::fabs(b.l[0] - a.l.back()));
    std::printf("halyard: largest step %.4f steady, %.4f through bends, tape moves, and a glide\n", (double)natural, (double)worst);
    // A fifth up moves the wave 1.5 times as fast; a click would be many times the step.
    CHECK(worst < 2.f * natural);
}

TEST_CASE("Halyard: retriggering and stealing do not click") {
    Halyard h;
    plain(h);
    h.setParam(Halyard::kTone, 0.15f);
    h.setParam(Halyard::kPluck, 0.f);
    h.setParam(kAmpMode, 0.5f);  // mono: every note re-plucks the one string
    h.noteOn(52, 1.f);
    Stereo a = render(h, 24000);
    // A pluck is meant to be sharp: compare with the first pluck from silence, at the
    // higher of the two pitches (a higher note moves faster).
    Halyard ref;
    plain(ref);
    ref.setParam(Halyard::kTone, 0.15f);
    ref.setParam(Halyard::kPluck, 0.f);
    ref.noteOn(59, 1.f);
    const float natural = std::fmax(maxStep(a.l, 0, 24000), maxStep(render(ref, 4800).l, 0, 4800));
    h.noteOn(52, 1.f);
    Stereo b = render(h, 4800);
    h.noteOn(59, 1.f);
    Stereo c = render(h, 4800);
    float worst = std::fmax(maxStep(b.l, 0, 4800), maxStep(c.l, 0, 4800));
    worst = std::fmax(worst, std::fabs(b.l[0] - a.l.back()));
    worst = std::fmax(worst, std::fabs(c.l[0] - b.l.back()));
    std::printf("halyard: largest step %.4f in a fresh pluck, %.4f across re-plucks\n", (double)natural, (double)worst);
    CHECK(worst < 1.5f * natural);
    // Re-plucking the same string over and over does not pile up.
    Halyard r;
    plain(r);
    r.setParam(Halyard::kDecay, 1.f);
    r.setParam(kAmpMode, 0.5f);
    float most = 0.f;
    for (int k = 0; k < 40; ++k) {
        r.noteOn(48, 1.f);
        most = std::fmax(most, peak(render(r, 1200)));
    }
    std::printf("halyard: forty quick re-plucks of one string peak at %.3f\n", (double)most);
    CHECK(most < 1.2f);
}

TEST_CASE("Halyard: the decay control sets the ring time") {
    double last = 0.0;
    for (double t60 : {0.5, 2.0, 6.0}) {
        Halyard h;
        plain(h);
        h.setParam(Halyard::kDecay, timeValue(ringInfo(), t60 * 1000.0));
        h.noteOn(48, 1.f);
        const Stereo out = render(h, (int)(48000 * (t60 * 0.7 + 0.3)));
        // The fundamental's fall by 30 dB should take half the 60 dB time.
        const double t = fallTime(lowpass(out.l, 1.4 * noteHz(48)), 30.0);
        std::printf("decay set to %.1f s: the fundamental falls 30 dB in %.3f s\n", t60, t);
        CHECK(t == doctest::Approx(t60 * 0.5).epsilon(0.3));
        CHECK(t > last);
        last = t;
    }
}

TEST_CASE("Halyard: tone and pluck brighten") {
    double last = 0.0;
    for (float tone : {0.2f, 0.5f, 0.8f}) {
        Halyard h;
        plain(h);
        h.setParam(Halyard::kTone, tone);
        h.noteOn(48, 1.f);
        const double c = centroid(render(h, 16800).l, 2400, 16800);
        std::printf("tone %.1f: centroid %.0f Hz from 50 to 350 ms\n", (double)tone, c);
        CHECK(c > last * 1.15);
        last = c;
    }
    last = 0.0;
    for (float pluck : {0.1f, 0.5f, 0.9f}) {
        Halyard h;
        plain(h);
        h.setParam(Halyard::kPluck, pluck);
        h.noteOn(48, 0.8f);
        const double c = centroid(render(h, 2400).l, 0, 2400);
        std::printf("pluck %.1f: centroid %.0f Hz in the first 50 ms\n", (double)pluck, c);
        CHECK(c > last * 1.1);
        last = c;
    }
    // Velocity brightens the pluck as well.
    Halyard soft, hard;
    plain(soft);
    plain(hard);
    soft.noteOn(48, 0.2f);
    hard.noteOn(48, 1.f);
    CHECK(centroid(render(hard, 2400).l, 0, 2400) > 1.1 * centroid(render(soft, 2400).l, 0, 2400));
}

TEST_CASE("Halyard: body colours the low end and keeps the level") {
    double ratio[3], level[3];
    int k = 0;
    for (float body : {0.f, 0.5f, 1.f}) {
        Halyard h;
        plain(h);
        h.setParam(Halyard::kBody, body);
        h.noteOn(36, 1.f);
        const Stereo out = render(h, 24000);
        level[k] = rms(out.l, 0, 24000);
        ratio[k] = rms(lowpass(out.l, 320.0), 2400, 24000) / rms(out.l, 2400, 24000);
        std::printf("body %.1f: rms %.3f, share below 320 Hz %.3f\n", (double)body, level[k], ratio[k]);
        ++k;
    }
    CHECK(ratio[2] > 1.1 * ratio[0]);
    for (int i = 1; i < 3; ++i) {
        CHECK(level[i] < 2.0 * level[0]);
        CHECK(level[i] > 0.5 * level[0]);
    }
}

TEST_CASE("Halyard: strings add a beating second string, then an octave string") {
    auto run = [](float strings, int note, float pluck) {
        Halyard h;
        plain(h);
        h.setParam(Halyard::kDecay, 1.f);
        h.setParam(Halyard::kStrings, strings);
        h.setParam(Halyard::kPluck, pluck);
        h.noteOn(note, 1.f);
        return render(h, 120000);
    };
    const double still = beating(lowpass(run(0.f, 57, 0.5f).l, 1.4 * noteHz(57)), 20.0);
    const double beats = beating(lowpass(run(0.45f, 57, 0.5f).l, 1.4 * noteHz(57)), 20.0);
    std::printf("level swing of the fundamental over 2 s: one string %.2f, strings 0.45 %.2f\n", still, beats);
    CHECK(still < 1.4);
    CHECK(beats > 2.0);
    // At the top, an octave string: far more at twice the note. (Plucked mid-string, the
    // main string has little second harmonic of its own.)
    const Stereo one = run(0.f, 45, 0.f), twelve = run(1.f, 45, 0.f);
    const double r1 = toneAmplitude(one.l, 9600, 33600, 2.0 * noteHz(45)) / toneAmplitude(one.l, 9600, 33600, noteHz(45));
    const double r12 = toneAmplitude(twelve.l, 9600, 33600, 2.0 * noteHz(45)) / toneAmplitude(twelve.l, 9600, 33600, noteHz(45));
    std::printf("2nd harmonic / fundamental: one string %.3f, twelve-string %.3f\n", r1, r12);
    CHECK(r12 > 1.8 * r1);
}

TEST_CASE("Halyard: stretch makes the upper partials sharp") {
    double ratio[2];
    int k = 0;
    for (float stretch : {0.f, 1.f}) {
        Halyard h;
        plain(h);
        h.setParam(Halyard::kDecay, 1.f);
        h.setParam(Halyard::kTone, 0.8f);
        h.setParam(Halyard::kStretch, stretch);
        h.setParam(Halyard::kPluck, 0.8f);
        h.noteOn(48, 1.f);
        const Stereo out = render(h, 33600);
        const double f0 = noteHz(48);
        const double f1 = strongestHz(out.l, 4800, 33600, f0 * 0.97, f0 * 1.03);
        const double f2 = strongestHz(out.l, 4800, 33600, f0 * 1.97, f0 * 2.6);
        ratio[k++] = f2 / f1;
        std::printf("stretch %.0f: second partial at %.4f times the first\n", (double)stretch, f2 / f1);
    }
    CHECK(ratio[0] == doctest::Approx(2.0).epsilon(0.003));
    CHECK(ratio[1] > 2.04);
}

TEST_CASE("Halyard: mute damps the string when the key is let go") {
    double t[2];
    int k = 0;
    for (float mute : {0.f, 1.f}) {
        Halyard h;
        plain(h);
        h.setParam(Halyard::kDecay, 1.f);
        h.setParam(Halyard::kMute, mute);
        h.setParam(kAmpRelease, timeValue(kAmpPage.main[3], 3000.0));  // the amp lets it ring
        h.noteOn(48, 1.f);
        render(h, 24000);
        h.noteOff(48);
        t[k++] = fallTime(render(h, 96000).l, 40.0);
    }
    // (-1 means it never fell 40 dB in the two seconds: the unmuted string rings on.)
    std::printf("after release, 40 dB down in: mute 0 %.3f s, mute 1 %.3f s\n", t[0], t[1]);
    CHECK(t[1] > 0.0);
    CHECK(t[1] < 0.3);
    CHECK((t[0] < 0.0 || t[0] > 1.0));
}

TEST_CASE("Halyard: drive thickens without getting much louder") {
    // Saturation squares the wave off while the note is loud: its crest factor (peak over
    // RMS) falls. (Counting one harmonic is misleading: the clipper's own third partly
    // cancels the third the pluck already has.)
    double r[2], crest[2];
    int k = 0;
    for (float drive : {0.f, 1.f}) {
        Halyard h;
        plain(h);
        h.setParam(Halyard::kTone, 0.f);
        h.setParam(Halyard::kPluck, 0.f);
        h.setParam(Halyard::kDrive, drive);
        h.noteOn(45, 1.f);
        const Stereo out = render(h, 24000);
        r[k] = rms(out.l, 0, 24000);
        crest[k] = (double)peak(out.l, 480, 5280) / rms(out.l, 480, 5280);
        std::printf("drive %.0f: rms %.3f, crest factor in the first 100 ms %.3f\n", (double)drive, r[k], crest[k]);
        ++k;
    }
    CHECK(crest[1] < 0.85 * crest[0]);
    CHECK(r[1] < 2.0 * r[0]);
    CHECK(r[1] > 0.5 * r[0]);
}

TEST_CASE("Halyard: publishes what its scene needs") {
    Halyard h;
    plain(h);
    h.setParam(Halyard::kTone, 0.f);
    h.setParam(Halyard::kStretch, 0.f);
    h.setParam(Halyard::kPluck, 0.f);
    h.setParam(Halyard::kBody, 0.3f);
    h.setParam(Halyard::kMute, 1.f);
    h.setParam(kAmpRelease, timeValue(kAmpPage.main[3], 400.0));
    LiveState live;
    render(h, 64);
    h.publish(live);
    CHECK(live.voices == 0);
    CHECK(live.v[Halyard::kLiveEnergy] == 0.f);
    CHECK(live.v[Halyard::kLivePick] == doctest::Approx(0.45f));
    CHECK(live.v[Halyard::kLiveBody] == doctest::Approx(0.3f));
    for (float s : live.scope) CHECK(s == 0.f);

    h.noteOn(57, 1.f);
    render(h, 960);
    h.publish(live);
    CHECK(live.voices == 1);
    CHECK(live.lastNote == 57);
    const float early = live.v[Halyard::kLiveEnergy];
    CHECK(early > 0.3f);
    CHECK(early <= 1.f);
    render(h, 48000);
    LiveState s1, s2;
    h.publish(s1);
    CHECK(s1.v[Halyard::kLiveEnergy] < early);
    CHECK(s1.v[Halyard::kLiveEnergy] > 0.f);
    // The scope: one period, the same picture when read again later.
    int rises = 0;
    float lo = 0.f, hi = 0.f;
    for (int i = 0; i < 128; ++i) {
        lo = std::fmin(lo, s1.scope[i]);
        hi = std::fmax(hi, s1.scope[i]);
        if (s1.scope[i] >= 0.f && s1.scope[(i + 127) % 128] < 0.f) ++rises;
    }
    CHECK(rises == 1);
    CHECK(hi > 0.02f);
    CHECK(lo < -0.02f);
    render(h, 64 * 37);
    h.publish(s2);
    float drift = 0.f;
    for (int i = 0; i < 128; ++i) drift = std::fmax(drift, std::fabs(s2.scope[i] - s1.scope[i]));
    CHECK(drift < 0.1f * (hi - lo));
    // Let go: with mute up, the damping shown jumps, and the picture goes flat at the end.
    const float heldDamping = s2.v[Halyard::kLiveDamping];
    h.noteOff(57);
    render(h, 2400);
    h.publish(live);
    CHECK(live.v[Halyard::kLiveDamping] > heldDamping + 0.3f);
    render(h, 48000);
    h.publish(live);
    CHECK(live.voices == 0);
    for (float s : live.scope) CHECK(s == 0.f);
    // The pick position follows pluck.
    h.setParam(Halyard::kPluck, 1.f);
    render(h, 64);
    h.publish(live);
    CHECK(live.v[Halyard::kLivePick] == doctest::Approx(0.07f));
}

TEST_CASE("Halyard: deterministic, and the same however the stream is cut") {
    auto perform = [](Halyard& h, int frame) {
        if (frame % 2000 == 0) h.noteOn(40 + (frame / 2000) * 5 % 36, 0.5f + 0.1f * (float)((frame / 2000) % 5));
        if (frame % 2000 == 1000) h.noteOff(40 + ((frame - 1000) / 2000) * 5 % 36);
        if (frame % 3000 == 0) h.setParam((frame / 3000) % 8, 0.15f + 0.7f * (float)((frame / 3000) % 4) / 3.f);
        if (frame % 3500 == 0) h.setPitchBend(-2.f + (float)((frame / 3500) % 5));
        if (frame % 4500 == 0) h.setTranspose(-5.f + 2.f * (float)((frame / 4500) % 5));
        if (frame == 40000) h.setParam(kAmpMode, 0.5f);
    };
    Stereo outs[3];
    for (int pass = 0; pass < 3; ++pass) {
        Halyard h;
        h.setParam(Halyard::kStrings, 0.7f);
        h.setParam(Halyard::kStretch, 0.6f);
        Rng cuts(77u + (uint32_t)pass);
        outs[pass] = silence(72000);
        int at = 0;
        while (at < 72000) {
            if (at % 100 == 0) perform(h, at);
            int n = pass == 0 ? 100 - at % 100 : 1 + cuts.below(pass == 1 ? 7 : 64);
            if (n > 100 - at % 100) n = 100 - at % 100;
            h.render(&outs[pass].l[(size_t)at], &outs[pass].r[(size_t)at], n, HostClock());
            at += n;
        }
    }
    CHECK(peak(outs[0]) > 0.05f);
    CHECK(allFinite(outs[0]));
    CHECK(outs[0].sameAs(outs[1]));
    CHECK(outs[0].sameAs(outs[2]));
}
