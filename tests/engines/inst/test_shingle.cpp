// SPDX-License-Identifier: GPL-3.0-or-later
// nami.shingle: the kit, its controls, the pads' behaviour, and what it publishes.
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "doctest.h"
#include "engines/inst/shingle.h"
#include "engines/registry.h"
#include "inst_test_util.h"

using namespace nr;
using namespace nrtest;

namespace {

constexpr const char* kPadNames[16] = {"kick",  "snare",  "closed hat", "open hat", "clap",  "low tom", "high tom",   "rim",
                                       "kick 2", "snare 2", "cowbell",   "shaker",   "conga", "clave",   "tambourine", "cymbal"};

Stereo hit(Shingle& s, int pad, float vel, int frames) {
    s.noteOn(Shingle::kFirstNote + pad, vel);
    return render(s, frames);
}

std::vector<float> mono(const Stereo& s) {
    std::vector<float> m(s.frames());
    for (size_t i = 0; i < m.size(); ++i) m[i] = 0.5f * (s.l[i] + s.r[i]);
    return m;
}

}  // namespace

TEST_CASE("Shingle: module info") {
    const ModuleInfo& info = Shingle::moduleInfo();
    CHECK(std::string(info.id) == "nami.shingle");
    CHECK(std::string(info.name) == "Shingle");
    CHECK(info.kind == ModuleKind::Drum);
    CHECK(info.pageCount == 1);
    CHECK(std::string(info.pages[0].name) == "kit");
    const char* ids[8] = {"tune", "decay", "tone", "punch", "kit", "snap", "spread", "volume"};
    for (int i = 0; i < 8; ++i) {
        REQUIRE(paramAt(info, i));
        CHECK(std::string(paramAt(info, i)->id) == ids[i]);
    }
    CHECK(paramAt(info, Shingle::kKit)->steps == 4);
    CHECK(std::string(paramAt(info, Shingle::kKit)->labels[3]) == "dusty");
    char buf[32];
    formatParam(*paramAt(info, Shingle::kDecay), 0.5f, buf, sizeof buf);
    CHECK(std::string(buf) == "100 %");
    formatParam(*paramAt(info, Shingle::kVolume), paramAt(info, Shingle::kVolume)->def, buf, sizeof buf);
    CHECK(std::string(buf) == "0 db");
    Shingle s;
    CHECK(&s.info() == &info);
}

// The generic "defaults make sound" test plays note 60, which is not a pad. This is the same
// test on the first pad.
TEST_CASE("Shingle: defaults make sound on a pad note, on both channels") {
    Shingle s;
    CHECK(peak(render(s, 4800)) == 0.f);
    s.noteOn(36, 0.8f);
    Stereo out = render(s, 24000);
    CHECK(allFinite(out));
    CHECK(peak(out.l) > 0.05f);
    CHECK(peak(out.r) > 0.05f);
    CHECK(peak(out) < 1.f);
    CHECK(rms(out.l, 12000, 24000) > 0.01);
    std::printf("nami.shingle: the kick at defaults peaks at %.3f, rms %.3f from 0.25 to 0.5 s\n", (double)peak(out),
                rms(out.l, 12000, 24000));
    LiveState live;
    s.publish(live);
    CHECK(live.voices == 1);
    CHECK(live.lastNote == 36);
    CHECK(live.level > 0.f);
    CHECK(live.level <= 1.f);
}

TEST_CASE("Shingle: every pad of every kit sounds, at a sensible level") {
    const char* kits[4] = {"clean", "boxy", "electro", "dusty"};
    for (int kit = 0; kit < 4; ++kit) {
        std::printf("kit %-8s peak at velocity 0.8 (and time to fall 40 dB):\n", kits[kit]);
        for (int pad = 0; pad < 16; ++pad) {
            Shingle s;
            s.setParam(Shingle::kKit, stepValue(kit, 4));
            Stereo out = hit(s, pad, 0.8f, 96000);
            const float p = peak(out);
            std::printf("  %-11s %.3f (%.3f s)%s", kPadNames[pad], (double)p, fallTime(out.l, 40.0), pad % 4 == 3 ? "\n" : "");
            CAPTURE(kit);
            CAPTURE(pad);
            CHECK(allFinite(out));
            CHECK(p > 0.1f);
            CHECK(p < 0.75f);
            // It ends: two seconds in, nothing is left.
            CHECK(peak(out, 90000) < 1e-3f);
        }
    }
}

TEST_CASE("Shingle: notes outside 36..51 are ignored, and so are note-offs") {
    Shingle s;
    for (int note : {0, 24, 35, 52, 60, 64, 100, 127}) s.noteOn(note, 1.f);
    CHECK(peak(render(s, 9600)) == 0.f);
    LiveState live;
    s.publish(live);
    CHECK(live.voices == 0);
    CHECK(live.lastNote == 36);  // untouched

    // A hit with a note-off straight after plays out exactly as one without.
    Shingle a, b;
    a.noteOn(37, 0.9f);
    b.noteOn(37, 0.9f);
    b.noteOff(37);
    b.allNotesOff();
    CHECK(render(a, 24000).sameAs(render(b, 24000)));
    // Velocity zero is a note-off: nothing.
    Shingle c;
    c.noteOn(36, 0.f);
    CHECK(peak(render(c, 4800)) == 0.f);
}

TEST_CASE("Shingle: the closed hat chokes the open hat") {
    const int at = 2400;  // 50 ms in
    Shingle alone, choked;
    alone.noteOn(36 + Shingle::kOpenHat, 0.9f);
    choked.noteOn(36 + Shingle::kOpenHat, 0.9f);
    Stereo a = render(alone, at), b = render(choked, at);
    choked.noteOn(36 + Shingle::kClosedHat, 0.9f);
    a.append(render(alone, 24000));
    b.append(render(choked, 24000));
    // 150..300 ms after the choke the closed hat is long gone; the open hat would still ring.
    const double ringing = rms(a.l, (size_t)at + 7200, (size_t)at + 14400);
    const double after = rms(b.l, (size_t)at + 7200, (size_t)at + 14400);
    std::printf("open hat 150-300 ms after a closed hat: rms %.5f alone, %.7f choked\n", ringing, after);
    CHECK(ringing > 0.001);
    CHECK(after < ringing * 0.001);
    LiveState live;
    choked.publish(live);
    CHECK(live.v[Shingle::kOpenHat] == 0.f);
    // Other pads are not choked.
    Shingle cym;
    cym.noteOn(36 + Shingle::kCymbal, 0.9f);
    render(cym, at);
    cym.noteOn(36 + Shingle::kClosedHat, 0.9f);
    Stereo c = render(cym, 24000);
    CHECK(rms(c.l, 7200, 14400) > 0.003);
}

TEST_CASE("Shingle: retriggering a sounding pad does not click") {
    // The old hit is handed to a tail that fades out over 3 ms. Take the new hit away (it is
    // the same as a second hit on a pad that has fallen silent, since the noise seeds count
    // hits) and what is left, the old sound and its tail, must have no step in it bigger
    // than the steps the sound makes on its own.
    for (int pad : {(int)Shingle::kKick, (int)Shingle::kSnare, (int)Shingle::kLowTom, (int)Shingle::kClap, (int)Shingle::kConga}) {
        const int at = 4321;  // a little way into the first hit, off the control grid
        Shingle s;
        s.noteOn(36 + pad, 1.f);
        Stereo first = render(s, at);
        s.noteOn(36 + pad, 1.f);
        first.append(render(s, 9600));

        Shingle ref;
        ref.noteOn(36 + pad, 1.f);
        render(ref, 96000 * 2);  // long gone
        ref.noteOn(36 + pad, 1.f);
        Stereo second = render(ref, 9600);
        // Keep the reference on the same 16-frame grid phase as the retrigger.
        // (96000 * 2 is a multiple of 16; `at` is not, so compare from the frame the new hit lands.)

        std::vector<float> old(first.l.begin(), first.l.end());
        for (size_t i = 0; i < 9600; ++i) old[(size_t)at + i] -= second.l[i];
        const float natural = maxStep(first.l, (size_t)at - 960, (size_t)at);
        const float across = maxStep(old, (size_t)at - 960, (size_t)at + 960);
        std::printf("%-8s retrigger: largest step %.4f before, %.4f in the old sound across the retrigger\n", kPadNames[pad],
                    (double)natural, (double)across);
        CAPTURE(pad);
        CHECK(across < 1.5f * natural + 1e-3f);
        // And the old sound is gone 5 ms later.
        CHECK(peak(old, (size_t)at + 240, (size_t)at + 9600) < 1e-3f);
    }
}

TEST_CASE("Shingle: velocity sets level and brightness") {
    Shingle soft, hard;
    std::vector<float> a = mono(hit(soft, Shingle::kSnare, 0.3f, 9600)), b = mono(hit(hard, Shingle::kSnare, 1.f, 9600));
    const double ca = centroid(a, 0, 4096), cb = centroid(b, 0, 4096);
    std::printf("snare: velocity 0.3 peak %.3f centroid %.0f Hz; velocity 1 peak %.3f centroid %.0f Hz\n", (double)peak(a), ca,
                (double)peak(b), cb);
    CHECK(peak(b) > 3.f * peak(a));
    CHECK(cb > ca * 1.1);
}

TEST_CASE("Shingle: decay lengthens and tone brightens") {
    double last = 0.0;
    for (float d : {0.2f, 0.5f, 0.8f}) {
        Shingle s;
        s.setParam(Shingle::kDecay, d);
        const double t = fallTime(mono(hit(s, Shingle::kLowTom, 0.8f, 192000)), 40.0);
        std::printf("low tom, decay %.1f: falls 40 dB in %.3f s\n", (double)d, t);
        CHECK(t > last * 1.5);
        last = t;
    }
    last = 0.0;
    for (float tone : {0.1f, 0.5f, 0.9f}) {
        Shingle s;
        s.setParam(Shingle::kTone, tone);
        const double c = centroid(mono(hit(s, Shingle::kSnare, 0.8f, 9600)), 0, 4096);
        std::printf("snare, tone %.1f: centroid %.0f Hz\n", (double)tone, c);
        CHECK(c > last * 1.1);
        last = c;
    }
    // Hats too.
    Shingle dark, bright;
    dark.setParam(Shingle::kTone, 0.1f);
    bright.setParam(Shingle::kTone, 0.9f);
    CHECK(centroid(mono(hit(bright, Shingle::kOpenHat, 0.8f, 9600)), 0, 4096) >
          centroid(mono(hit(dark, Shingle::kOpenHat, 0.8f, 9600)), 0, 4096) * 1.1);
}

TEST_CASE("Shingle: punch and snap") {
    // Punch: a deeper sweep and more click on the kick, so more high energy at the start.
    Shingle flat, punchy;
    flat.setParam(Shingle::kPunch, 0.f);
    punchy.setParam(Shingle::kPunch, 1.f);
    const double b0 = brightness(mono(hit(flat, Shingle::kKick, 0.8f, 4800)), 0, 1440, 300.0);
    const double b1 = brightness(mono(hit(punchy, Shingle::kKick, 0.8f, 4800)), 0, 1440, 300.0);
    std::printf("kick, first 30 ms above 300 Hz: punch 0 %.3f, punch 1 %.3f\n", b0, b1);
    CHECK(b1 > 1.5 * b0);
    // Snap: more noise on the snare, so the late part (wires) is louder relative to the head.
    Shingle dry, wiry;
    dry.setParam(Shingle::kSnap, 0.f);
    wiry.setParam(Shingle::kSnap, 1.f);
    const double w0 = brightness(mono(hit(dry, Shingle::kSnare, 0.8f, 9600)), 0, 9600, 1500.0);
    const double w1 = brightness(mono(hit(wiry, Shingle::kSnare, 0.8f, 9600)), 0, 9600, 1500.0);
    std::printf("snare above 1.5 kHz: snap 0 %.3f, snap 1 %.3f\n", w0, w1);
    CHECK(w1 > 1.5 * w0);
}

TEST_CASE("Shingle: tune and tape transposition move the whole kit") {
    // The low tom's head, after its sweep has settled (100..400 ms).
    auto pitchOf = [](float tune, float transpose) {
        Shingle s;
        s.setParam(Shingle::kTune, tune);
        s.setTranspose(transpose);
        const std::vector<float> m = lowpass(mono(hit(s, Shingle::kLowTom, 0.8f, 30000)), 250.0);
        return crossingHz(m, 9600, 28800);
    };
    const double base = pitchOf(0.5f, 0.f);
    const double up = pitchOf(1.f, 0.f);           // +12
    const double slowTape = pitchOf(0.5f, -12.f);  // half speed
    const double both = pitchOf(0.75f, -6.f);      // +6 and -6
    std::printf("low tom: %.2f Hz; tune +12 %.2f Hz; tape at half speed %.2f Hz; +6 and -6 %.2f Hz\n", base, up, slowTape, both);
    CHECK(base == doctest::Approx(98.0).epsilon(0.03));
    CHECK(std::fabs(cents(up, 2.0 * base)) < 10.0);
    CHECK(std::fabs(cents(slowTape, 0.5 * base)) < 10.0);
    CHECK(std::fabs(cents(both, base)) < 10.0);
}

TEST_CASE("Shingle: a transposition move under a ringing pad does not click") {
    Shingle s;
    s.setParam(Shingle::kDecay, 0.9f);
    s.noteOn(36 + Shingle::kLowTom, 1.f);
    Stereo before = render(s, 9600);
    const float natural = maxStep(before.l, 4800, 9600);
    s.setTranspose(-7.f);  // the tape slows suddenly
    Stereo during = render(s, 4800);
    s.setPitchBend(5.f);
    during.append(render(s, 4800));
    float worst = maxStep(during.l, 0, during.frames());
    worst = std::fmax(worst, std::fabs(during.l[0] - before.l.back()));
    std::printf("low tom: largest step %.4f steady, %.4f through a tape move and a bend\n", (double)natural, (double)worst);
    CHECK(worst < 1.3f * natural);
}

TEST_CASE("Shingle: spread places the pads") {
    // At spread 0 every pad is in the middle.
    for (int pad = 0; pad < 16; ++pad) {
        Shingle s;
        s.setParam(Shingle::kSpread, 0.f);
        Stereo out = hit(s, pad, 0.8f, 4800);
        CAPTURE(pad);
        CHECK(out.sameAs(Stereo{out.l, out.l}));
    }
    // At the top the open hat leans right and the low tom left; the kick stays central.
    auto balance = [](int pad) {
        Shingle s;
        s.setParam(Shingle::kSpread, 1.f);
        Stereo out = hit(s, pad, 0.8f, 9600);
        return rms(out.r, 0, 9600) / rms(out.l, 0, 9600);
    };
    CHECK(balance(Shingle::kOpenHat) > 1.5);
    CHECK(balance(Shingle::kLowTom) < 0.6);
    CHECK(balance(Shingle::kKick) == doctest::Approx(1.0).epsilon(0.001));
}

TEST_CASE("Shingle: publishes pad lights, a scope, and counts") {
    Shingle s;
    LiveState live;
    s.publish(live);
    for (int p = 0; p < 16; ++p) CHECK(live.v[p] == 0.f);
    for (float x : live.scope) CHECK(x == 0.f);
    CHECK(live.voices == 0);

    s.noteOn(36, 1.f);
    s.noteOn(38, 0.5f);
    render(s, 64);
    s.publish(live);
    CHECK(live.voices == 2);
    CHECK(live.lastNote == 38);
    CHECK(live.v[0] > 0.9f);  // a full-velocity hit lights its pad fully
    CHECK(live.v[0] <= 1.f);
    CHECK(live.v[2] > 0.2f);
    CHECK(live.v[2] < live.v[0]);
    CHECK(live.v[1] == 0.f);
    float lo = 0.f, hi = 0.f;
    for (float x : live.scope) {
        lo = std::fmin(lo, x);
        hi = std::fmax(hi, x);
    }
    CHECK(hi > 0.01f);
    CHECK(hi <= 1.f);
    CHECK(lo >= -1.f);
    // The lights fall with the sound and go out.
    render(s, 4800);
    LiveState later;
    s.publish(later);
    CHECK(later.v[0] < live.v[0]);
    CHECK(later.v[0] > 0.f);
    render(s, 96000 * 2);
    s.publish(later);
    CHECK(later.voices == 0);
    CHECK(later.v[0] == 0.f);
    CHECK(later.level == 0.f);
}

TEST_CASE("Shingle: deterministic, and the same however the stream is cut") {
    // A busy pattern on all sixteen pads with the controls moving and the tape wobbling.
    auto perform = [](Shingle& s, int frame) {
        if (frame % 1500 == 0) s.noteOn(36 + (frame / 1500) % 16, 0.4f + 0.5f * (float)((frame / 1500) % 3) / 2.f);
        if (frame % 4100 == 0) s.noteOn(36 + Shingle::kClosedHat, 0.7f);
        if (frame % 2900 == 0) s.setParam((frame / 2900) % 8, 0.2f + 0.6f * (float)((frame / 2900) % 5) / 4.f);
        if (frame % 3700 == 0) s.setTranspose(-3.f + (float)((frame / 3700) % 7));
    };
    Stereo outs[3];
    for (int pass = 0; pass < 3; ++pass) {
        Shingle s;
        Rng cuts(31u + (uint32_t)pass);
        outs[pass] = silence(96000);
        int at = 0;
        while (at < 96000) {
            // Events land every 100 frames; cut the stream anywhere between them.
            if (at % 100 == 0) perform(s, at);
            int n = pass == 0 ? 100 - at % 100 : 1 + cuts.below(pass == 1 ? 7 : 64);
            if (n > 100 - at % 100) n = 100 - at % 100;
            s.render(&outs[pass].l[(size_t)at], &outs[pass].r[(size_t)at], n, HostClock());
            at += n;
        }
    }
    CHECK(peak(outs[0]) > 0.1f);
    CHECK(outs[0].sameAs(outs[1]));
    CHECK(outs[0].sameAs(outs[2]));
}

TEST_CASE("Shingle: bounded with everything at the top") {
    Shingle s;
    for (int i = 0; i < 8; ++i) s.setParam(i, 1.f);
    s.setTranspose(60.f);
    Stereo out;
    for (int k = 0; k < 64; ++k) {
        for (int p = 0; p < 16; ++p) s.noteOn(36 + p, 1.f);
        out.append(render(s, 480));
    }
    CHECK(allFinite(out));
    std::printf("all pads, every control at the top, hit every 10 ms: worst |output| %.3f\n", (double)peak(out));
    CHECK(peak(out) <= 3.f);
}
