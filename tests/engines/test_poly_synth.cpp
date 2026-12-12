// SPDX-License-Identifier: GPL-3.0-or-later
// The shared synth base, tested through the smallest possible engine: one sine per voice.
// A sine makes pitch and level easy to measure, and the engine records which voices the
// base starts and releases.
#include <cmath>
#include <cstdio>
#include <vector>

#include "doctest.h"
#include "dsp/fastmath.h"
#include "engine_test_util.h"
#include "engines/poly_synth.h"

using namespace nr;
using namespace nrtest;

namespace {

constexpr PageInfo kSinePages[2] = {
    {"engine", {kNoParam, kNoParam, kNoParam, kNoParam}, {kNoParam, kNoParam, kNoParam, kNoParam}}, kAmpPage};
constexpr ModuleInfo kSineInfo = {"test.sine", "Sine", ModuleKind::Synth, 2, kSinePages, "One sine per voice."};

class SineSynth final : public PolySynth {
public:
    struct Start {
        int voice;
        bool fromSilence;
        float note;
    };
    std::vector<Start> starts;
    std::vector<int> releases;
    int controls = 0;

    SineSynth() : PolySynth(kSineInfo) { prepare(kSampleRate); }

    using PolySynth::leadVoice;
    using PolySynth::mod;
    using PolySynth::playMode;
    using PolySynth::value;
    using PolySynth::voiceActive;
    using PolySynth::voiceLevel;

    float voiceNote(int v) const { return note_[v]; }

protected:
    void onReset() override {
        for (int v = 0; v < kSynthVoices; ++v) phase_[v] = inc_[v] = step_[v] = note_[v] = 0.f;
    }
    void onControl(const HostClock&) override { ++controls; }
    void voiceStart(int v, const VoicePitch& p, bool fromSilence) override {
        if (fromSilence) phase_[v] = 0.f;
        inc_[v] = p.freq / sampleRate();
        step_[v] = 0.f;
        note_[v] = p.note;
        starts.push_back({v, fromSilence, p.note});
    }
    void voiceRelease(int v) override { releases.push_back(v); }
    void voiceControl(int v, const VoicePitch& p) override {
        step_[v] = (p.freq / sampleRate() - inc_[v]) / (float)kControlPeriod;
        note_[v] = p.note;
    }
    void voiceRender(int v, float* out, int n) override {
        for (int i = 0; i < n; ++i) {
            out[i] = fastSin01(phase_[v]);
            phase_[v] += inc_[v];
            if (phase_[v] >= 1.f) phase_[v] -= 1.f;
            inc_[v] += step_[v];
        }
    }

private:
    float phase_[kSynthVoices] = {}, inc_[kSynthVoices] = {}, step_[kSynthVoices] = {}, note_[kSynthVoices] = {};
};

double hzOf(int note) { return 440.0 * std::pow(2.0, (note - 69) / 12.0); }

// Value for a time parameter (Exp curve) that shows `ms`.
float timeValue(const ParamInfo& p, double ms) { return (float)(std::log(ms / p.lo) / std::log(p.hi / p.lo)); }

// A synth with a fast, flat envelope: easy to reason about.
void flatEnvelope(SineSynth& s) {
    s.setParam(kAmpAttack, 0.f);                                 // 1 ms
    s.setParam(kAmpDecay, 0.f);                                  // 5 ms
    s.setParam(kAmpSustain, 1.f);
    s.setParam(kAmpRelease, timeValue(kAmpPage.main[3], 20.0));  // 20 ms
    s.setParam(kAmpVelocity, 0.f);
}

int voicesOf(const Instrument& inst) {
    LiveState live;
    inst.publish(live);
    return live.voices;
}

float biggestStep(const std::vector<float>& x, size_t from, size_t to) {
    float worst = 0.f;
    for (size_t i = from + 1; i < to && i < x.size(); ++i) worst = std::fmax(worst, std::fabs(x[i] - x[i - 1]));
    return worst;
}

}  // namespace

TEST_CASE("PolySynth: note numbers land on the right pitches") {
    for (int note : {21, 33, 57, 60, 69, 81, 96}) {
        SineSynth s;
        flatEnvelope(s);
        s.noteOn(note, 1.f);
        Stereo out = render(s, 24000);
        const double hz = crossingHz(out.l, 2400, 24000);
        CAPTURE(note);
        CHECK(std::fabs(1200.0 * std::log2(hz / hzOf(note))) < 0.5);  // within half a cent
    }
    // Out-of-range note numbers are held to 0..127.
    SineSynth s;
    flatEnvelope(s);
    s.noteOn(500, 1.f);
    CHECK(s.starts.back().note == 127.f);
    s.noteOff(500);
    CHECK(s.releases.size() == 1);
}

TEST_CASE("PolySynth: pitch bend and tape transpose add to the note") {
    SineSynth s;
    flatEnvelope(s);
    s.noteOn(69, 1.f);
    render(s, 4800);
    s.setPitchBend(2.f);
    Stereo bent = render(s, 24000);
    CHECK(crossingHz(bent.l, 4800, 24000) == doctest::Approx(440.0 * std::pow(2.0, 2.0 / 12.0)).epsilon(0.0005));
    // The bend is smoothed, so the waveform has no jump where it was applied.
    CHECK(biggestStep(bent.l, 0, 2400) < 0.5f * 0.08f);

    s.setTranspose(-12.f);
    Stereo both = render(s, 24000);
    CHECK(crossingHz(both.l, 4800, 24000) == doctest::Approx(220.0 * std::pow(2.0, 2.0 / 12.0)).epsilon(0.0005));
    s.setPitchBend(0.f);
    s.setTranspose(0.37f);  // a wobble's worth
    Stereo wob = render(s, 24000);
    CHECK(crossingHz(wob.l, 4800, 24000) == doctest::Approx(440.0 * std::pow(2.0, 0.37 / 12.0)).epsilon(0.0005));

    // A note started while bent starts on the bent pitch, not on its way there.
    SineSynth t;
    flatEnvelope(t);
    t.setPitchBend(-5.f);
    t.setTranspose(12.f);
    t.noteOn(60, 1.f);
    Stereo out = render(t, 4800);
    CHECK(crossingHz(out.l, 0, 2400) == doctest::Approx(hzOf(67)).epsilon(0.002));
    // NaN is ignored.
    t.setPitchBend(std::nanf(""));
    t.setTranspose(std::nanf(""));
    t.setMod(std::nanf(""));
    CHECK(allFinite(render(t, 4800)));
}

TEST_CASE("PolySynth: voice allocation takes free voices first, then steals") {
    SineSynth s;
    flatEnvelope(s);
    s.setParam(kAmpRelease, timeValue(kAmpPage.main[3], 2000.0));
    // Eight notes take the eight voices in order, each from silence.
    for (int k = 0; k < 8; ++k) {
        s.noteOn(40 + 4 * k, 1.f);
        render(s, 480);
    }
    REQUIRE(s.starts.size() == 8);
    for (int k = 0; k < 8; ++k) {
        CHECK(s.starts[(size_t)k].voice == k);
        CHECK(s.starts[(size_t)k].fromSilence);
    }
    CHECK(voicesOf(s) == 8);
    CHECK(s.leadVoice() == 7);

    // A ninth, with every key still down, takes the oldest: voice 0. It was sounding.
    s.noteOn(90, 1.f);
    REQUIRE(s.starts.size() == 9);
    CHECK(s.starts[8].voice == 0);
    CHECK_FALSE(s.starts[8].fromSilence);
    CHECK(voicesOf(s) == 8);
    CHECK(s.leadVoice() == 0);
    // The next oldest is voice 1.
    s.noteOn(91, 1.f);
    CHECK(s.starts[9].voice == 1);

    // Stealing does not click: the level slides and the phase carries on.
    Stereo after = render(s, 2400);
    CHECK(allFinite(after));

    // Now let go of two keys at different times. The earlier one is quieter by the time a
    // new note needs a voice, so it is the one taken, ahead of older voices still held.
    s.noteOff(40 + 4 * 5);  // voice 5
    render(s, 24000);
    s.noteOff(40 + 4 * 3);  // voice 3
    render(s, 4800);
    CHECK(s.voiceLevel(5) < s.voiceLevel(3));
    CHECK(voicesOf(s) == 8);
    s.noteOn(95, 1.f);
    CHECK(s.starts.back().voice == 5);
    CHECK_FALSE(s.starts.back().fromSilence);
    // And then the other released one, before any held voice.
    s.noteOn(96, 1.f);
    CHECK(s.starts.back().voice == 3);
}

TEST_CASE("PolySynth: a finished voice is free again, and a repeated note reuses its voice") {
    SineSynth s;
    flatEnvelope(s);
    s.noteOn(60, 1.f);
    s.noteOn(64, 1.f);
    s.noteOn(67, 1.f);
    render(s, 4800);
    CHECK(voicesOf(s) == 3);
    s.noteOff(64);
    render(s, 4800);  // 20 ms release, long gone
    CHECK(voicesOf(s) == 2);
    CHECK_FALSE(s.voiceActive(1));
    s.noteOn(72, 1.f);
    CHECK(s.starts.back().voice == 1);  // the lowest free voice
    CHECK(s.starts.back().fromSilence);

    // The same note again: one voice, retriggered, not two.
    s.noteOn(60, 1.f);
    CHECK(s.starts.back().voice == 0);
    CHECK_FALSE(s.starts.back().fromSilence);
    CHECK(voicesOf(s) == 3);
    // Also while it is releasing.
    s.noteOff(60);
    render(s, 240);
    s.noteOn(60, 1.f);
    CHECK(s.starts.back().voice == 0);
    CHECK(voicesOf(s) == 3);

    // noteOff for a note that is not playing does nothing; velocity 0 is a noteOff.
    const size_t releases = s.releases.size();
    s.noteOff(11);
    CHECK(s.releases.size() == releases);
    s.noteOn(67, 0.f);
    CHECK(s.releases.size() == releases + 1);
    CHECK(s.releases.back() == 2);

    LiveState live;
    s.publish(live);
    CHECK(live.lastNote == 60);
}

TEST_CASE("PolySynth: mono mode plays one voice, newest key first") {
    SineSynth s;
    flatEnvelope(s);
    s.setParam(kAmpMode, 0.5f);
    CHECK(s.playMode() == PlayMode::Mono);
    s.noteOn(57, 1.f);
    render(s, 4800);
    s.noteOn(64, 1.f);
    Stereo a = render(s, 9600);
    CHECK(voicesOf(s) == 1);
    CHECK(crossingHz(a.l, 2400, 9600) == doctest::Approx(hzOf(64)).epsilon(0.001));
    // Every key press retriggers, on the same voice, without a restart from silence.
    REQUIRE(s.starts.size() == 2);
    CHECK(s.starts[1].voice == 0);
    CHECK_FALSE(s.starts[1].fromSilence);

    s.noteOn(72, 1.f);
    render(s, 4800);
    // Letting go of the newest key falls back to the one before it, with no retrigger.
    s.noteOff(72);
    Stereo b = render(s, 9600);
    CHECK(crossingHz(b.l, 2400, 9600) == doctest::Approx(hzOf(64)).epsilon(0.001));
    CHECK(s.starts.size() == 3);
    CHECK(s.releases.empty());
    // Letting go of a key that is not the sounding one changes nothing audible.
    s.noteOff(57);
    Stereo c = render(s, 4800);
    CHECK(crossingHz(c.l, 0, 4800) == doctest::Approx(hzOf(64)).epsilon(0.001));
    CHECK(s.releases.empty());
    // The last key up releases the voice.
    s.noteOff(64);
    CHECK(s.releases.size() == 1);
    render(s, 4800);
    CHECK(voicesOf(s) == 0);
    CHECK(peak(render(s, 2400)) == 0.f);
}

TEST_CASE("PolySynth: legato ties overlapping notes and retriggers detached ones") {
    // An envelope with a clear bump: instant attack, 50 ms decay to a low sustain.
    auto setup = [](SineSynth& s, float mode) {
        s.setParam(kAmpAttack, 0.f);
        s.setParam(kAmpDecay, timeValue(kAmpPage.main[1], 50.0));
        s.setParam(kAmpSustain, 0.2f);
        s.setParam(kAmpRelease, timeValue(kAmpPage.main[3], 20.0));
        s.setParam(kAmpVelocity, 0.f);
        s.setParam(kAmpMode, mode);
    };
    float bump[2];
    int k = 0;
    for (float mode : {0.5f, 1.f}) {
        SineSynth s;
        setup(s, mode);
        s.noteOn(57, 1.f);
        Stereo first = render(s, 14400);
        const float sustained = peak(first.l, 12000, 14400);
        CHECK(peak(first.l, 0, 2400) > 3.f * sustained);  // the attack bump
        s.noteOn(64, 1.f);                                 // overlapping
        Stereo second = render(s, 14400);
        bump[k++] = peak(second.l, 0, 2400) / sustained;
        CHECK(crossingHz(second.l, 4800, 14400) == doctest::Approx(hzOf(64)).epsilon(0.001));
        CHECK(voicesOf(s) == 1);
        if (mode == 1.f) {
            CHECK(s.playMode() == PlayMode::Legato);
            CHECK(s.starts.size() == 1);  // the envelopes were left alone
            // A detached note does retrigger.
            s.noteOff(57);
            s.noteOff(64);
            render(s, 4800);
            CHECK(voicesOf(s) == 0);
            s.noteOn(60, 1.f);
            CHECK(s.starts.size() == 2);
            CHECK(s.starts.back().fromSilence);
            Stereo third = render(s, 2400);
            CHECK(peak(third.l) > 3.f * sustained);
            // Falling back to a held key is also tied.
            s.noteOn(62, 1.f);
            render(s, 9600);
            s.noteOff(62);
            Stereo back = render(s, 9600);
            CHECK(s.starts.size() == 2);
            CHECK(crossingHz(back.l, 2400, 9600) == doctest::Approx(hzOf(60)).epsilon(0.001));
        } else {
            CHECK(s.starts.size() == 2);
        }
    }
    std::printf("level after an overlapping note, relative to sustain: mono %.2f, legato %.2f\n", (double)bump[0], (double)bump[1]);
    CHECK(bump[0] > 3.f);   // mono: the envelope starts again
    CHECK(bump[1] < 1.2f);  // legato: it does not
}

TEST_CASE("PolySynth: glide") {
    const float glide100 = timeValue(kAmpPage.alt[1], 100.0);

    SUBCASE("mono slides between any two notes, from wherever the pitch is") {
        SineSynth s;
        flatEnvelope(s);
        s.setParam(kAmpMode, 0.5f);
        s.setParam(kAmpGlide, glide100);
        s.noteOn(57, 1.f);
        Stereo first = render(s, 9600);
        CHECK(crossingHz(first.l, 0, 2400) == doctest::Approx(220.0).epsilon(0.002));  // the first note has nowhere to slide from
        s.noteOn(69, 1.f);
        Stereo out = render(s, 24000);
        const double early = crossingHz(out.l, 240, 1200), late = crossingHz(out.l, 14400, 24000);
        std::printf("glide 100 ms, A3 to A4: %.1f Hz after 5-25 ms, %.2f Hz at the end\n", early, late);
        CHECK(early > 225.0);
        CHECK(early < 400.0);
        CHECK(late == doctest::Approx(440.0).epsilon(0.001));
        // Mostly there by the set time: within a semitone at 100 ms.
        CHECK(crossingHz(out.l, 4800, 5760) > 440.0 / 1.06);
        // The slide is continuous: the note in between is passed, not skipped.
        CHECK(s.voiceNote(0) == doctest::Approx(69.f).epsilon(0.001));
        // Detached notes slide too, from the last pitch.
        s.noteOff(57);
        s.noteOff(69);
        render(s, 4800);
        CHECK(voicesOf(s) == 0);
        s.noteOn(57, 1.f);
        Stereo down = render(s, 4800);
        CHECK(crossingHz(down.l, 240, 1200) > 230.0);
    }
    SUBCASE("legato slides only between tied notes") {
        SineSynth s;
        flatEnvelope(s);
        s.setParam(kAmpMode, 1.f);
        s.setParam(kAmpGlide, glide100);
        s.noteOn(57, 1.f);
        render(s, 9600);
        s.noteOff(57);
        render(s, 4800);
        s.noteOn(69, 1.f);  // detached: straight to pitch
        Stereo detached = render(s, 9600);
        CHECK(crossingHz(detached.l, 0, 1200) == doctest::Approx(440.0).epsilon(0.002));
        s.noteOn(57, 1.f);  // tied: slides
        Stereo tied = render(s, 24000);
        const double early = crossingHz(tied.l, 240, 1200);
        CHECK(early < 435.0);
        CHECK(early > 240.0);
        CHECK(crossingHz(tied.l, 14400, 24000) == doctest::Approx(220.0).epsilon(0.001));
    }
    SUBCASE("poly slides each new note in from the one before") {
        SineSynth s;
        flatEnvelope(s);
        s.setParam(kAmpGlide, glide100);
        s.noteOn(57, 1.f);
        render(s, 4800);
        s.noteOff(57);
        render(s, 4800);
        CHECK(voicesOf(s) == 0);
        s.noteOn(69, 1.f);
        Stereo out = render(s, 24000);
        CHECK(crossingHz(out.l, 240, 1200) < 400.0);
        CHECK(crossingHz(out.l, 14400, 24000) == doctest::Approx(440.0).epsilon(0.001));
    }
    SUBCASE("with glide off a new note is on pitch at once, in every mode") {
        for (float mode : {0.f, 0.5f, 1.f}) {
            SineSynth s;
            flatEnvelope(s);
            s.setParam(kAmpMode, mode);
            s.noteOn(57, 1.f);
            render(s, 9600);
            s.noteOn(69, 1.f);
            Stereo out = render(s, 4800);
            CAPTURE(mode);
            if (mode == 0.f) {
                CHECK(voicesOf(s) == 2);
            } else {
                // One control period (a third of a millisecond) and it is there.
                CHECK(crossingHz(out.l, 48, 2400) == doctest::Approx(440.0).epsilon(0.002));
                // Without a click: the phase runs on through the change of pitch.
                CHECK(biggestStep(out.l, 0, 480) < 0.5f * 0.07f);
            }
        }
    }
}

TEST_CASE("PolySynth: velocity sensitivity and volume") {
    auto level = [](float sens, float velocity, float volume) {
        SineSynth s;
        flatEnvelope(s);
        s.setParam(kAmpVelocity, sens);
        s.setParam(kAmpVolume, volume);
        s.noteOn(60, velocity);
        Stereo out = render(s, 9600);
        return peak(out.l, 4800, 9600);
    };
    const float def = kAmpPage.alt[3].def;
    const float full = level(0.f, 1.f, def);
    // One voice at full velocity and 0 dB: the voice gain, 0.5.
    CHECK(full == doctest::Approx(0.5f).epsilon(0.01));
    // No sensitivity: velocity makes no difference.
    CHECK(level(0.f, 0.1f, def) == doctest::Approx(full).epsilon(0.001));
    // Full sensitivity: level follows velocity squared.
    CHECK(level(1.f, 0.5f, def) == doctest::Approx(full * 0.25f).epsilon(0.01));
    CHECK(level(1.f, 1.f, def) == doctest::Approx(full).epsilon(0.001));
    // Half way: half fixed, half velocity.
    CHECK(level(0.5f, 0.5f, def) == doctest::Approx(full * 0.625f).epsilon(0.01));

    // Volume is in decibels as displayed: -48 .. +6, with the bottom of the range silent.
    CHECK(level(0.f, 1.f, 1.f) == doctest::Approx(full * std::pow(10.f, 6.f / 20.f)).epsilon(0.01));
    const float minus12 = (float)((-12.0 - (-48.0)) / 54.0);
    CHECK(level(0.f, 1.f, minus12) == doctest::Approx(full * std::pow(10.f, -12.f / 20.f)).epsilon(0.01));
    CHECK(level(0.f, 1.f, 0.f) == 0.f);

    // A big volume move while a note sounds is ramped, not stepped.
    SineSynth s;
    flatEnvelope(s);
    s.noteOn(45, 1.f);  // 110 Hz: at most 0.0072 per sample at an amplitude of 0.5
    Stereo before = render(s, 9600);
    const float normal = biggestStep(before.l, 4800, 9600);
    s.setParam(kAmpVolume, 0.3f);
    Stereo during = render(s, 9600);
    CHECK(biggestStep(during.l, 0, 9600) < normal * 2.5f);  // a step would be 50 times that
    CHECK(peak(during.l, 7200, 9600) < 0.1f * peak(before.l, 4800, 9600));
}

TEST_CASE("PolySynth: the amp envelope shapes the note") {
    SineSynth s;
    s.setParam(kAmpAttack, timeValue(kAmpPage.main[0], 100.0));
    s.setParam(kAmpDecay, timeValue(kAmpPage.main[1], 200.0));
    s.setParam(kAmpSustain, 0.5f);
    s.setParam(kAmpRelease, timeValue(kAmpPage.main[3], 300.0));
    s.setParam(kAmpVelocity, 0.f);
    s.noteOn(69, 1.f);
    Stereo out = render(s, 48000);
    // Rising through the attack, full at 100 ms, at the sustain level after the decay.
    CHECK(peak(out.l, 0, 480) < 0.15f);
    CHECK(peak(out.l, 2160, 2640) > 0.2f);
    CHECK(peak(out.l, 2160, 2640) < 0.4f);
    CHECK(peak(out.l, 4560, 5280) == doctest::Approx(0.5f).epsilon(0.02));
    CHECK(peak(out.l, 24000, 48000) == doctest::Approx(0.25f).epsilon(0.02));
    s.noteOff(69);
    Stereo tail = render(s, 24000);
    CHECK(peak(tail.l, 0, 480) > 0.2f);
    CHECK(peak(tail.l, 13440, 14400) > 0.f);         // still going just before 300 ms
    CHECK(peak(tail.l, 14400 + 96, 24000) == 0.f);   // and silent just after
    CHECK(voicesOf(s) == 0);

    // Moving sustain while a note is held slides the level; it does not jump.
    SineSynth t;
    flatEnvelope(t);
    t.noteOn(45, 1.f);
    Stereo held = render(t, 9600);
    const float normal = biggestStep(held.l, 4800, 9600);
    t.setParam(kAmpSustain, 0.1f);
    Stereo moved = render(t, 9600);
    CHECK(biggestStep(moved.l, 0, 9600) < normal * 1.5f);
    CHECK(peak(moved.l, 7200, 9600) == doctest::Approx(0.05f).epsilon(0.05));
}

TEST_CASE("PolySynth: stereo placement") {
    // One note sits in the middle; a chord spreads but stays balanced.
    SineSynth s;
    flatEnvelope(s);
    s.noteOn(60, 1.f);
    Stereo one = render(s, 4800);
    CHECK(one.l == one.r);
    for (int note : {64, 67, 71, 74}) s.noteOn(note, 1.f);
    Stereo chord = render(s, 24000);
    CHECK(chord.l != chord.r);
    CHECK(rms(chord.l, 4800, 24000) == doctest::Approx(rms(chord.r, 4800, 24000)).epsilon(0.15));
    // Mono and legato modes use the centred voice.
    SineSynth m;
    flatEnvelope(m);
    m.setParam(kAmpMode, 0.5f);
    m.noteOn(60, 1.f);
    m.noteOn(67, 1.f);
    Stereo mono = render(m, 4800);
    CHECK(mono.l == mono.r);
}

TEST_CASE("PolySynth: changing play mode lets go of everything") {
    SineSynth s;
    flatEnvelope(s);
    for (int note : {60, 64, 67}) s.noteOn(note, 1.f);
    render(s, 4800);
    CHECK(voicesOf(s) == 3);
    s.setParam(kAmpMode, 0.5f);
    CHECK(s.releases.size() == 3);
    render(s, 4800);
    CHECK(voicesOf(s) == 0);
    // The keys that were down are forgotten: letting go of them later does nothing odd.
    s.noteOn(72, 1.f);
    s.noteOff(60);
    Stereo out = render(s, 4800);
    CHECK(voicesOf(s) == 1);
    CHECK(crossingHz(out.l, 480, 4800) == doctest::Approx(hzOf(72)).epsilon(0.001));
    // Setting the same mode again changes nothing.
    s.setParam(kAmpMode, 0.5f);
    CHECK(voicesOf(s) == 1);
}

TEST_CASE("PolySynth: parameters jump while silent and glide while sounding") {
    SineSynth s;
    flatEnvelope(s);
    // Silent: a new value is in force by the first sample of the next note.
    s.setParam(kAmpVolume, 0.2f);
    render(s, 640);
    s.setParam(kAmpVolume, kAmpPage.alt[3].def);
    s.noteOn(69, 1.f);
    Stereo out = render(s, 4800);
    CHECK(peak(out.l, 96, 480) == doctest::Approx(0.5f).epsilon(0.02));  // full level within the first cycles
    CHECK(s.value(kAmpVolume) == kAmpPage.alt[3].def);
    // Sounding: the smoothed value takes a few milliseconds.
    s.setParam(kAmpSustain, 0.f);
    render(s, 64);
    CHECK(s.value(kAmpSustain) > 0.5f);
    CHECK(s.value(kAmpSustain) < 1.f);
    render(s, 9600);
    CHECK(s.value(kAmpSustain) == 0.f);
    // Stepped and time parameters are never smoothed.
    s.setParam(kAmpGlide, 0.7f);
    CHECK(s.value(kAmpGlide) == 0.7f);
    // Values are held to 0..1; NaN counts as 0; indices out of range are ignored.
    s.setParam(kAmpGlide, 7.f);
    CHECK(s.value(kAmpGlide) == 1.f);
    s.setParam(kAmpGlide, -7.f);
    CHECK(s.value(kAmpGlide) == 0.f);
    s.setParam(kAmpGlide, std::nanf(""));
    CHECK(s.value(kAmpGlide) == 0.f);
    s.setParam(-1, 0.5f);
    s.setParam(kParamsPerModule, 0.5f);
    s.setParam(9999, 0.5f);

    // The engine is only asked for control updates while something sounds.
    SineSynth idle;
    render(idle, 6400);
    CHECK(idle.controls == 0);
    idle.noteOn(60, 1.f);
    CHECK(idle.controls == 1);  // brought up to date as the note starts
    render(idle, 640);
    CHECK(idle.controls == 1 + 640 / kControlPeriod);

    // Performance modulation reaches the engine, smoothed.
    idle.setMod(1.f);
    render(idle, 64);
    CHECK(idle.mod() > 0.f);
    CHECK(idle.mod() < 1.f);
    render(idle, 24000);
    CHECK(idle.mod() == 1.f);
    idle.setMod(5.f);
    render(idle, 64);
    CHECK(idle.mod() == 1.f);
}
