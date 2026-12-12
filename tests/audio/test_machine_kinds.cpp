// SPDX-License-Identifier: GPL-3.0-or-later
// The five machines with characters of their own (worn, memo, video, twelve, disc), each
// measured against what its header in src/audio/machines/ says it does: the record and
// playback stages' responses, saturation with level, noise, wobble, the sampler's steps and
// aliasing, and the disc's pre-echo. Then what holds for every machine: unity for ordinary
// material, a change of machine on a playing tape without a click, the same output however the
// callback is cut, nothing that is not a number, and prints and bounces through each record stage.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <vector>

#include "doctest.h"

#include "audio/engine.h"
#include "audio/tape_render.h"
#include "fakes.h"
#include "machine_measure.h"

using namespace nr;
using namespace nrtest;

namespace {

const MachineSpec& spec(const char* id) {
    const MachineSpec* m = findMachine(id);
    REQUIRE(m != nullptr);
    return *m;
}

// The gain of a stage for a steady sine, measured on the second half of half a second.
double recordGain(const MachineSpec& m, double hz, float amp) {
    Stereo s = sine(24000, hz, amp);
    s = recorded(m, s);
    return toneAmp(s.l, 12000, 24000, hz) / amp;
}
double liveGain(const MachineSpec& m, double hz, float amp, float rate = 1.f) {
    Stereo s = sine(24000, hz, amp);
    runLive(m, s, rate, 0.f);
    return toneAmp(s.l, 12000, 24000, hz) / amp;
}

}  // namespace

// ---- the list ----

TEST_CASE("machines: seven machines, the clean one first, each new one with a character of its own") {
    REQUIRE(machineCount() == 7);
    CHECK(std::strcmp(machineAt(0).id, "nami.clean") == 0);
    CHECK(std::strcmp(machineAt(1).id, "nami.pocket") == 0);
    const char* ids[5] = {"nami.worn", "nami.memo", "nami.video", "nami.twelve", "nami.disc"};
    const MachineKind kinds[5] = {MachineKind::Worn, MachineKind::Memo, MachineKind::Video, MachineKind::Twelve,
                                  MachineKind::Disc};
    for (int k = 0; k < 5; ++k) {
        const MachineSpec& m = spec(ids[k]);
        CAPTURE(m.id);
        CHECK(m.kind == kinds[k]);
        CHECK(std::strlen(m.name) <= 6);          // short enough for the status strip
        CHECK(std::strlen(m.blurb) > 20);
        CHECK(m.playHighCutHz == 0.f);            // their loss and dropouts are in their own live stage
        CHECK(m.dropouts == 0.f);
    }
    for (int i = 0; i < machineCount(); ++i)
        for (int j = i + 1; j < machineCount(); ++j) {
            CHECK(std::strcmp(machineAt(i).id, machineAt(j).id) != 0);
            CHECK(std::strcmp(machineAt(i).name, machineAt(j).name) != 0);
        }
    CHECK(machineAt(0).kind == MachineKind::Plain);
    CHECK(machineAt(1).kind == MachineKind::Plain);
    // Who makes the noise: the memo and the video in their own stage, the worn deck through the
    // ordinary hiss; the digital machines have none.
    CHECK(spec("nami.memo").ownNoise);
    CHECK(spec("nami.video").ownNoise);
    CHECK_FALSE(spec("nami.worn").ownNoise);
    CHECK(spec("nami.twelve").hissLevel == 0.f);
    CHECK(spec("nami.disc").hissLevel == 0.f);
    TapeHiss h;
    h.configure(spec("nami.memo"));
    CHECK_FALSE(h.active());
    h.configure(spec("nami.worn"));
    CHECK(h.active());
}

// ---- level ----

TEST_CASE("machines: ordinary material comes out within a decibel of where it went in") {
    const Stereo in = ordinary(48000 * 6);
    const double ref = rmsOf(in, 9600);
    std::printf("\n-- level of ordinary material (pink noise 30 Hz to 16 kHz, -18 dBFS, channels 60 %% alike) --\n");
    std::printf("%-12s %10s %10s %10s %12s\n", "machine", "record", "live", "playing", "printed+live");
    for (int i = 0; i < machineCount(); ++i) {
        const MachineSpec& m = machineAt(i);
        CAPTURE(m.id);
        const Stereo rec = recorded(m, in);
        Stereo live = in, playing = in, both = rec;
        runLive(m, live, 1.f, 0.f);
        runLive(m, playing, 1.f, 1.f);
        runLive(m, both, 1.f, 1.f);
        const double recDb = db(rmsOf(rec, 9600) / ref), liveDb = db(rmsOf(live, 9600) / ref);
        const double playDb = db(rmsOf(playing, 9600) / ref), bothDb = db(rmsOf(both, 9600) / ref);
        std::printf("%-12s %+9.2f %+9.2f %+9.2f %+11.2f dB\n", m.id, recDb, liveDb, playDb, bothDb);
        if (m.kind == MachineKind::Plain) continue;   // the first two are as they always were
        CHECK(std::fabs(recDb) <= 1.0);
        CHECK(std::fabs(liveDb) <= 1.0);
        CHECK(std::fabs(playDb) <= 1.0);
        CHECK(std::fabs(bothDb) <= 1.0);
    }
}

// ---- worn ----

TEST_CASE("machines: worn: a head bump, an 11 kHz top, highs that squash first, soft highs, and dropouts") {
    const MachineSpec& m = spec("nami.worn");
    // Record, quietly: the bump, flat mids, the band limit. Ordinary material loses a decibel
    // to the band limits and the saturator, which the stage gives back, so quiet mids are 1 dB up.
    const double mids = recordGain(m, 1000.0, 0.01f);
    CHECK(db(mids) > 0.5);
    CHECK(db(mids) < 1.5);
    CHECK(db(recordGain(m, 70.0, 0.01f) / mids) > 0.8);
    CHECK(db(recordGain(m, 70.0, 0.01f) / mids) < 2.3);
    CHECK(db(recordGain(m, 16000.0, 0.01f) / mids) < -6.0);
    // Saturation with level: none to speak of at -26 dBFS, several dB at full scale.
    const double quiet = recordGain(m, 1000.0, 0.05f), loud = recordGain(m, 1000.0, 1.f);
    CHECK(db(quiet / mids) > -0.3);
    CHECK(db(loud / quiet) < -4.0);
    CHECK(db(loud / quiet) > -12.0);
    // The highs squash first: at the same level, 6 kHz loses more than 500 Hz does.
    const double squash6k = recordGain(m, 6000.0, 0.4f) / recordGain(m, 6000.0, 0.01f);
    const double squash500 = recordGain(m, 500.0, 0.4f) / recordGain(m, 500.0, 0.01f);
    std::printf("worn record: 70 Hz %+.2f dB, 16 kHz %+.1f dB, full scale %+.1f dB; at -8 dBFS 6 kHz %+.1f dB, 500 Hz %+.1f dB\n",
                db(recordGain(m, 70.0, 0.01f)), db(recordGain(m, 16000.0, 0.01f)), db(loud / quiet), db(squash6k), db(squash500));
    CHECK(db(squash6k) < db(squash500) - 1.0);

    // Playback: flat in the middle, soft at the top.
    CHECK(std::fabs(db(liveGain(m, 1000.0, 0.1f))) < 0.8);
    CHECK(db(liveGain(m, 12000.0, 0.1f) / liveGain(m, 1000.0, 0.1f)) < -6.0);
    std::printf("worn playback: 12 kHz %+.1f dB against 1 kHz\n", db(liveGain(m, 12000.0, 0.1f) / liveGain(m, 1000.0, 0.1f)));

    // Dropouts: on a playing tape about one every six seconds. The same seed gives the same
    // dropouts whatever is playing, so a low tone and a high one can be compared.
    const int seconds = 120;
    double lowest[2] = {0.0, 0.0};
    int episodes = 0;
    for (int run = 0; run < 2; ++run) {
        const double hz = run == 0 ? 500.0 : 9000.0;
        TapeColour c;
        c.configure(m, false);
        const double clean = liveGain(m, hz, 0.25f) * 0.25;
        bool in = false;
        for (int b = 0; b < seconds * 750; b += 8) {
            Stereo s = sine(size_t(kBlock) * 8, hz, 0.25f);
            // Each piece starts where the last one ended, so the tone runs on.
            for (size_t i = 0; i < s.frames(); ++i)
                s.l[i] = s.r[i] = 0.25f * float(std::sin(6.283185307179586 * hz * double(size_t(b) * kBlock + i) / kSampleRate));
            runLive(c, s, 1.f, 1.f);
            const double level = toneAmp(s.l, 0, s.frames(), hz) / clean;
            lowest[run] = std::min(lowest[run], db(level));
            const float d = c.voice().worn.dropout();
            if (run == 0) {
                if (!in && d > 0.1f) ++episodes;
                in = d > 0.05f;
            }
        }
    }
    std::printf("worn dropouts: %d in %d s; deepest %.1f dB at 500 Hz, %.1f dB at 9 kHz\n", episodes, seconds, lowest[0], lowest[1]);
    CHECK(episodes >= 8);
    CHECK(episodes <= 40);
    CHECK(lowest[0] >= -6.5);
    CHECK(lowest[0] < -1.0);
    CHECK(lowest[1] < lowest[0] - 4.0);
    // A tape that stands still has none.
    TapeColour still;
    still.configure(m, false);
    for (int b = 0; b < 750 * 30; ++b) {
        float l[kBlock] = {}, r[kBlock] = {};
        still.process(l, r, kBlock, 0.f, 0.f, 0.f);
        REQUIRE(still.voice().worn.dropout() == 0.f);
    }
}

// ---- memo ----

TEST_CASE("machines: memo: a narrow nasal band, a closed stereo image, a gain control that pumps, and noise") {
    const MachineSpec& m = spec("nami.memo");
    // The speaker: the band and the honk (tape standing, so no noise).
    const double g100 = liveGain(m, 100.0, 0.1f), g700 = liveGain(m, 700.0, 0.1f), g1500 = liveGain(m, 1500.0, 0.1f);
    const double g3k = liveGain(m, 3000.0, 0.1f), g8k = liveGain(m, 8000.0, 0.1f);
    std::printf("memo playback: 100 Hz %+.1f, 700 Hz %+.1f, 1.5 kHz %+.1f, 3 kHz %+.1f, 8 kHz %+.1f dB\n", db(g100), db(g700),
                db(g1500), db(g3k), db(g8k));
    CHECK(g1500 > g700 * 1.4);       // the honk
    CHECK(g1500 > g3k * 1.4);
    CHECK(db(g100 / g1500) < -18.0); // the band
    CHECK(db(g8k / g1500) < -18.0);
    // A mono machine: what is different between the channels is mostly gone.
    {
        Stereo side = sine(24000, 1500.0, 0.1f);
        for (float& v : side.r) v = -v;
        runLive(m, side, 1.f, 0.f);
        CHECK(toneAmp(side.l, 12000, 24000, 1500.0) / 0.1 < 0.3 * g1500);
    }

    // Record: the band limit, then the gain control.
    CHECK(db(recordGain(m, 60.0, 0.1f) / recordGain(m, 1000.0, 0.1f)) < -6.0);
    CHECK(db(recordGain(m, 10000.0, 0.1f) / recordGain(m, 1000.0, 0.1f)) < -6.0);
    const Stereo base = ordinary(48000 * 4);
    auto through = [&](float gain) {
        Stereo s = base;
        for (size_t i = 0; i < s.frames(); ++i) {
            s.l[i] *= gain;
            s.r[i] *= gain;
        }
        const double in = rmsOf(s, 96000);
        s = recorded(m, s);
        return db(rmsOf(s, 96000) / in);
    };
    const double quietDb = through(0.1f), loudDb = through(4.f), usualDb = through(1.f);
    std::printf("memo record: -38 dBFS in %+.1f dB, -18 dBFS %+.1f dB, -6 dBFS %+.1f dB\n", quietDb, usualDb, loudDb);
    CHECK(quietDb > 8.0);
    CHECK(loudDb < -5.0);
    CHECK(std::fabs(usualDb) < 1.0);
    // It pumps: a quiet tone straight after something loud comes up over a second or so.
    {
        Stereo s(48000 * 3);
        for (size_t i = 0; i < s.frames(); ++i) {
            const float amp = i < 24000 ? 0.5f : 0.02f;
            s.l[i] = s.r[i] = amp * float(std::sin(6.283185307179586 * 1000.0 * double(i) / kSampleRate));
        }
        s = recorded(m, s);
        const double soon = toneAmp(s.l, 26400, 31200, 1000.0), later = toneAmp(s.l, 120000, 124800, 1000.0);
        std::printf("memo pumping: 0.1 s after the loud part %+.1f dB against 2 s after\n", db(soon / later));
        CHECK(db(soon / later) < -4.0);
    }
}

// ---- video ----

TEST_CASE("machines: video: flat, with a field-rate buzz, a tracking drift that sags, and noise that breathes") {
    const MachineSpec& m = spec("nami.video");
    // Record: flat across the band at small levels.
    for (double hz : {80.0, 250.0, 1000.0, 4000.0, 12000.0}) {
        CAPTURE(hz);
        CHECK(std::fabs(db(recordGain(m, hz, 0.03f))) < 0.8);
    }
    // Playback with the tape standing: nothing at all.
    {
        Stereo s = ordinary(48000), want = s;
        runLive(m, s, 1.f, 0.f);
        CHECK(s.l == want.l);
        CHECK(s.r == want.r);
    }
    // Playing silence: the buzz is on the field rate's harmonics.
    TapeColour c;
    c.configure(m, false);
    Stereo quiet(48000 * 4);
    runLive(c, quiet, 1.f, 1.f);
    double on = 0.0, off = 0.0;
    for (int k = 1; k <= 12; ++k) {
        on += toneAmp(quiet.l, 0, quiet.frames(), 59.94 * k);
        off += toneAmp(quiet.l, 0, quiet.frames(), 59.94 * (k + 0.5));
    }
    std::printf("video buzz: harmonics of 59.94 Hz %.1f dB above the frequencies between them\n", db(on / off));
    CHECK(db(on / off) > 10.0);
    // The tracking drifts, slowly, and the level never sags by more than 0.3 dB.
    float lo = 1.f, hi = 0.f, prev = c.voice().video.tracking(), fastest = 0.f;
    double sag = 0.0;
    for (int sec = 0; sec < 90; ++sec) {
        Stereo s(48000);
        for (size_t i = 0; i < s.frames(); ++i)
            s.l[i] = s.r[i] = 0.3f * float(std::sin(6.283185307179586 * 1000.0 * double(i) / kSampleRate));
        for (size_t at = 0; at < s.frames(); at += kBlock) {
            c.process(s.l.data() + at, s.r.data() + at, kBlock, 1.f, 1.f, 1.f);
            const float t = c.voice().video.tracking();
            fastest = std::max(fastest, std::fabs(t - prev));
            prev = t;
            lo = std::min(lo, t);
            hi = std::max(hi, t);
        }
        sag = std::min(sag, db(toneAmp(s.l, 0, s.frames(), 1000.0) / 0.3));
    }
    std::printf("video tracking: from %.2f to %.2f over 90 s, at most %.4f a block; level down at most %.2f dB\n", lo, hi, fastest,
                -sag);
    CHECK(hi - lo > 0.1f);
    CHECK(fastest < 0.002f);
    CHECK(sag > -0.35);
    // The noise breathes: under loud music there is more of it at the top than in silence.
    {
        TapeColour a, b;
        a.configure(m, false);
        b.configure(m, false);
        Stereo loud = sine(48000 * 2, 200.0, 0.5f), none(48000 * 2);
        runLive(a, loud, 1.f, 1.f);
        runLive(b, none, 1.f, 1.f);
        // Above 9 kHz there is only noise in either.
        machines::Biquad2 hpA, hpB;
        hpA.highpass(9000.0, 0.7071);
        hpB.highpass(9000.0, 0.7071);
        double ea = 0.0, eb = 0.0;
        for (size_t i = 0; i < loud.frames(); ++i) {
            const float ya = hpA.run(machines::pair(loud.l[i], 0.f))[0], yb = hpB.run(machines::pair(none.l[i], 0.f))[0];
            if (i > 4800) {
                ea += double(ya) * ya;
                eb += double(yb) * yb;
            }
        }
        std::printf("video noise: %.1f dB more at the top under loud music than in silence\n", 10.0 * std::log10(ea / eb));
        CHECK(10.0 * std::log10(ea / eb) > 4.0);
    }
}

// ---- twelve ----

TEST_CASE("machines: twelve: 12-bit steps, a hard edge, no wobble, and aliasing that grows as the tape slows") {
    const MachineSpec& m = spec("nami.twelve");
    // Record: every value on a 12-bit step, never past full scale, held at 26.04 kHz.
    {
        Stereo s = ordinary(48000);
        for (size_t i = 0; i < s.frames(); ++i) s.l[i] *= 12.f;   // far too loud: clipped hard
        runRecord(m, s);
        int changes = 0;
        for (size_t i = 0; i < s.frames(); ++i) {
            const float steps = s.l[i] * 2048.f;
            REQUIRE(steps == std::floor(steps));
            REQUIRE(std::fabs(s.l[i]) <= 1.f + 1.f / 2048.f);
            if (i > 0 && s.l[i] != s.l[i - 1]) ++changes;
        }
        CHECK(changes <= 26040);   // held: never more changes than the converter's clock
        CHECK(changes > 10000);
    }
    // Playback: steps at any speed, and silence is exact silence.
    for (float rate : {1.f, 0.5f, -0.7f, 0.f, 1.9f}) {
        CAPTURE(rate);
        Stereo s = ordinary(9600);
        runLive(m, s, rate, 1.f);
        for (size_t i = 0; i < s.frames(); ++i) REQUIRE(s.r[i] * 2048.f == std::floor(s.r[i] * 2048.f));
        Stereo z(9600);
        runLive(m, z, rate, 1.f);
        CHECK(rmsOf(z) == 0.0);
    }
    CHECK(machines::TwelvePlay::clockHz(1.f) == doctest::Approx(26040.f));
    CHECK(machines::TwelvePlay::clockHz(0.5f) == doctest::Approx(13020.f));
    CHECK(machines::TwelvePlay::clockHz(-2.f) == doctest::Approx(52080.f));
    CHECK(machines::TwelvePlay::clockHz(0.f) == doctest::Approx(26040.f));
    // Aliasing: a 5 kHz tone held at the converter's clock leaves an image at the clock less
    // 5 kHz. At speed 1 that is 21 kHz; at half speed it is 8 kHz, well inside the band.
    auto image = [&](float rate, double at) {
        Stereo s = sine(48000, 5000.0, 0.5f);
        runLive(m, s, rate, 1.f);
        return db(toneAmp(s.l, 9600, 48000, at) / toneAmp(s.l, 9600, 48000, 5000.0));
    };
    const double fullAt8k = image(1.f, 8020.0), halfAt8k = image(0.5f, 8020.0), fullAt21k = image(1.f, 21040.0);
    std::printf("twelve aliasing of 5 kHz: speed 1 image at 21.0 kHz %+.1f dB, at 8.0 kHz %+.1f dB; half speed at 8.0 kHz %+.1f dB\n",
                fullAt21k, fullAt8k, halfAt8k);
    CHECK(fullAt21k > -20.0);
    CHECK(fullAt8k < -50.0);
    CHECK(halfAt8k > -12.0);
    // No wobble at all.
    TapeWobble w;
    w.configure(m);
    CHECK_FALSE(w.active());
    for (int i = 0; i < 7500; ++i) REQUIRE(w.next() == 0.f);
}

// ---- disc ----

TEST_CASE("machines: disc: pre-echo at most a frame early and 30 dB down, smear only on busy highs, no hiss") {
    const MachineSpec& m = spec("nami.disc");
    // A click in silence, through the record stage with its latency taken out.
    const size_t click = 2560 + 440;   // 440 frames into the codec's sixth frame
    Stereo s(16384);
    for (int k = 0; k < 24; ++k) s.l[click + size_t(k)] = s.r[click + size_t(k)] = 0.8f * float(std::pow(-0.7, k));
    const Stereo out = recorded(m, s);
    float before = 0.f, pre = 0.f, peak = 0.f;
    for (size_t i = 0; i < 2560; ++i) before = std::max(before, std::fabs(out.l[i]));
    for (size_t i = 2560; i < click; ++i) pre = std::max(pre, std::fabs(out.l[i]));
    for (size_t i = click; i < click + 64; ++i) peak = std::max(peak, std::fabs(out.l[i]));
    std::printf("disc pre-echo: %.1f dB under the click, within the %zu frames before it; nothing earlier (%g)\n", db(pre / peak),
                click - 2560, double(before));
    CHECK(before == 0.f);
    CHECK(pre > 0.f);
    CHECK(db(pre / peak) < -30.0);
    CHECK(peak > 0.5f);

    // Busy highs are changed; a tone in the top band, and anything below it, hardly at all.
    auto change = [&](const Stereo& in, bool live) {
        Stereo o = in;
        if (live) runLive(m, o, 1.f, 1.f);
        else o = recorded(m, in);
        double d = 0.0, e = 0.0;
        for (size_t i = 9600; i < in.frames(); ++i) {
            const double x = in.l[i], y = o.l[i];
            d += (y - x) * (y - x);
            e += x * x;
        }
        return 10.0 * std::log10(d / e);
    };
    const Stereo busy = ordinary(48000 * 2), tonal = sine(48000 * 2, 9000.0, 0.18f), low = sine(48000 * 2, 1000.0, 0.5f);
    const double recBusy = change(busy, false), recTonal = change(tonal, false), recLow = change(low, false);
    const double liveBusy = change(busy, true), liveTonal = change(tonal, true), liveLow = change(low, true);
    std::printf("disc changes: record busy %.1f dB, 9 kHz tone %.1f dB, 1 kHz %.1f dB; live %.1f, %.1f, %.1f dB\n", recBusy, recTonal,
                recLow, liveBusy, liveTonal, liveLow);
    CHECK(recBusy > -20.0);
    CHECK(recTonal < -28.0);
    CHECK(recLow < -60.0);
    CHECK(liveBusy > -20.0);
    CHECK(liveTonal < -40.0);
    CHECK(liveLow < -60.0);
    // No hiss: silence in, silence out, recorded or played.
    Stereo z(48000);
    runLive(m, z, 1.f, 1.f);
    CHECK(rmsOf(z) == 0.0);
    CHECK(rmsOf(recorded(m, Stereo(48000))) == 0.0);
    // And the disc never wobbles.
    TapeWobble w;
    w.configure(m);
    CHECK_FALSE(w.active());
}

// ---- transport ----

TEST_CASE("machines: wobble depth and rate are what each machine says") {
    // Each part alone: the wow's rate from its zero crossings, the flutter's likewise, and every
    // part within its depth.
    for (const char* id : {"nami.worn", "nami.memo", "nami.video"}) {
        const MachineSpec& m = spec(id);
        CAPTURE(id);
        const int blocks = 750 * 120;
        for (int part = 0; part < 3; ++part) {
            MachineSpec one = m;
            one.wowDepth = part == 0 ? m.wowDepth : 0.f;
            one.flutterDepth = part == 1 ? m.flutterDepth : 0.f;
            one.drift = part == 2 ? m.drift : 0.f;
            const float depth = part == 0 ? m.wowDepth : (part == 1 ? m.flutterDepth : m.drift);
            const float rate = part == 0 ? m.wowRateHz : (part == 1 ? m.flutterRateHz : 0.f);
            if (depth <= 0.f) continue;
            TapeWobble w;
            w.configure(one);
            float lo = 0.f, hi = 0.f, prev = 0.f;
            int crossings = 0;
            for (int b = 0; b < blocks; ++b) {
                const float v = w.next();
                lo = std::min(lo, v);
                hi = std::max(hi, v);
                if (b > 0 && (v > 0.f) != (prev > 0.f)) ++crossings;
                prev = v;
            }
            const double hz = crossings / (2.0 * blocks / 750.0);
            std::printf("%-11s %-7s depth %.3f %% (says %.3f %%), %.2f Hz (says %.2f Hz)\n", id,
                        part == 0 ? "wow" : (part == 1 ? "flutter" : "drift"), 100.0 * std::max(hi, -lo), 100.0 * depth, hz, rate);
            CHECK(std::max(hi, -lo) <= depth * 1.0001f);
            CHECK(std::max(hi, -lo) > depth * (part == 2 ? 0.5f : 0.9f));
            if (part == 0) CHECK(hz == doctest::Approx(rate).epsilon(0.15));
            if (part == 1) CHECK(hz == doctest::Approx(rate).epsilon(0.25));
            if (part == 2) CHECK(hz < 0.5);
        }
    }
}

// ---- noise ----

TEST_CASE("machines: the noise floor is what each machine says, and only while the tape plays") {
    for (int i = 0; i < machineCount(); ++i) {
        const MachineSpec& m = machineAt(i);
        CAPTURE(m.id);
        // The engine itself, playing an empty tape for a minute, so the hiss comes from wherever
        // the machine makes it.
        Project p = emptyProject();
        arrangementOf(p).machine = m.id;
        TakeStore takes;
        AudioEngine e(fakeRegistry());
        e.setSnapshot(makeSnapshot(p, takes));
        const std::vector<float> stopped = runEngine(e, 48000);
        e.play();
        const std::vector<float> played = runEngine(e, 48000 * 60, 512);
        CHECK(peakOf(stopped, 0, 48000) == 0.f);
        double sq = 0.0;
        float pk = 0.f;
        for (size_t k = 9600; k < played.size(); ++k) {
            sq += double(played[k]) * played[k];
            pk = std::max(pk, std::fabs(played[k]));
        }
        const double rms = std::sqrt(sq / double(played.size() - 9600));
        std::printf("%-12s noise %.6f RMS (%.1f dBFS; says %.6f), peak %.5f = %.1f x its level\n", m.id, rms, db(rms), double(m.hissLevel),
                    double(pk), m.hissLevel > 0.f ? double(pk / m.hissLevel) : 0.0);
        if (m.hissLevel > 0.f) {
            CHECK(rms == doctest::Approx(m.hissLevel).epsilon(0.2));
            // An export ends its tail when the mix falls under six times this level.
            CHECK(pk < 6.f * m.hissLevel);
        } else {
            CHECK(rms == 0.0);
        }
    }
}
