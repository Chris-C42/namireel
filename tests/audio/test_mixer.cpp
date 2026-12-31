// SPDX-License-Identifier: GPL-3.0-or-later
// The mixer and the module slots: strips, sends, effects, parameters, automation, and what
// happens when a module is missing or swapped.
#include <algorithm>
#include <cmath>
#include <vector>

#include "doctest.h"

#include "audio/engine.h"
#include "fakes.h"

using namespace nr;
using namespace nrtest;

namespace {

const float kRoot2 = 1.41421356f;

// Two steady signals: track 0 plays 0.25 and track 1 plays 0.125, from the top of the tape.
struct Steady {
    TakeStore takes;
    Project p = emptyProject();
    Steady() {
        addRegion(p, 0, steadyTake(takes, 8192, 48000), 0, 48000);
        addRegion(p, 1, steadyTake(takes, 4096, 48000), 0, 48000);
    }
    // The mix at a frame well past the region fades.
    void mix(float& l, float& r) const {
        std::vector<float> out;
        renderMix(p, takes, fakeRegistry(), 0, 4800, out);
        l = out[2 * 2400];
        r = out[2 * 2400 + 1];
    }
    float left() const {
        float l, r;
        mix(l, r);
        return l;
    }
};

std::vector<float> paramValues(const CallLog& log, int index) {
    std::vector<float> out;
    for (int i = 0; i < log.count; ++i)
        if (log.e[i].kind == Logged::Param && log.e[i].note == index) out.push_back(log.e[i].value);
    return out;
}

}  // namespace

TEST_CASE("mixer: level, pan, mute, and solo") {
    float l = 0.f, r = 0.f;

    SUBCASE("defaults pass both tracks at unity") {
        Steady s;
        s.mix(l, r);
        CHECK(l == 0.375f);
        CHECK(r == 0.375f);
        CHECK(stripLevelToGain(0.75f) == 1.f);
        CHECK(stripLevelToGain(0.f) == 0.f);
        CHECK(masterLevelToGain(0.8f) == 1.f);
        CHECK(stripLevelToGain(1.f) > stripLevelToGain(0.9f));
    }
    SUBCASE("level") {
        Steady s;
        s.p.strips[0].level = 0.f;
        s.mix(l, r);
        CHECK(l == 0.125f);
        CHECK(r == 0.125f);
        s.p.strips[0].level = 1.f;
        s.mix(l, r);
        CHECK(l == doctest::Approx(0.25 * (1.0 / 0.75) * (1.0 / 0.75) + 0.125));
        s.p.strips[0].level = 0.375f;   // half way to unity: a quarter of the gain
        s.mix(l, r);
        CHECK(l == doctest::Approx(0.25 * 0.25 + 0.125));
    }
    SUBCASE("pan is equal power, with the centre at unity") {
        Steady s;
        s.p.strips[0].pan = 0.f;
        s.mix(l, r);
        CHECK(l == doctest::Approx(0.25 * kRoot2 + 0.125));
        CHECK(r == doctest::Approx(0.125));
        s.p.strips[0].pan = 1.f;
        s.mix(l, r);
        CHECK(l == doctest::Approx(0.125).epsilon(1e-5));
        CHECK(r == doctest::Approx(0.25 * kRoot2 + 0.125));
        for (float pan : {0.1f, 0.25f, 0.6f, 0.9f}) {
            s.p.strips[0].pan = pan;
            s.mix(l, r);
            const double a = (l - 0.125) / 0.25, b = (r - 0.125) / 0.25;
            CHECK(a * a + b * b == doctest::Approx(2.0).epsilon(1e-4));
            CHECK((pan < 0.5f) == (a > b));
        }
    }
    SUBCASE("mute and solo") {
        Steady s;
        s.p.strips[0].mute = true;
        CHECK(s.left() == 0.125f);
        s.p.strips[0].mute = false;
        s.p.strips[0].solo = true;
        CHECK(s.left() == 0.25f);
        s.p.strips[1].solo = true;
        CHECK(s.left() == 0.375f);
        s.p.strips[0].mute = true;      // a muted track stays silent even when soloed
        CHECK(s.left() == 0.125f);
        s.p.strips[1].mute = true;
        CHECK(s.left() == 0.f);
    }
    SUBCASE("master level, and the limiter when the sum is too hot") {
        Steady s;
        s.p.master.level = 0.4f;
        CHECK(s.left() == doctest::Approx(0.375 * 0.25));
        s.p.master.level = 0.8f;
        addRegion(s.p, 2, steadyTake(s.takes, 16384, 48000), 0, 48000);
        s.p.strips[0].level = s.p.strips[1].level = s.p.strips[2].level = 1.f;
        const float hot = s.left();     // 0.875 * 1.78 = 1.56 before the limiter
        CHECK(hot < 1.f);
        CHECK(hot > kLimiterThreshold);
    }
}

TEST_CASE("mixer: effect slots, sends, and the master effect") {
    SUBCASE("track effects run in order, and can be switched off") {
        Steady s;
        giveGain(s.p.sounds[0].fx[0], 0.25f);            // halves
        CHECK(s.left() == 0.25f);
        giveGain(s.p.sounds[0].fx[1], 0.25f);
        CHECK(s.left() == 0.1875f);
        s.p.sounds[0].fx[0].on = false;
        CHECK(s.left() == 0.25f);
        s.p.sounds[0].fx[1].on = false;
        CHECK(s.left() == 0.375f);
    }
    SUBCASE("a missing effect is bypassed and a missing instrument is silent") {
        Steady s;
        s.p.sounds[0].fx[0].id = "nami.not-installed";
        s.p.sounds[0].fx[0].params[0] = 0.1f;
        s.p.sounds[1].instrument.id = "nami.also-missing";
        addClip(s.p, 1, 0, 3840).notes.push_back(note(0, 3000));
        s.p.master.fx.id = "nami.gone";
        s.p.master.sendFx[1].id = "nami.gone-too";
        s.p.strips[0].send[1] = 1.f;
        CHECK(s.left() == 0.375f);
        // An instrument id given to an effect slot is just as missing.
        s.p.sounds[0].fx[1].id = "test.sine";
        CHECK(s.left() == 0.375f);
    }
    SUBCASE("sends are after the fader and come back through the send effect") {
        Steady s;
        s.p.strips[0].send[0] = 1.f;
        CHECK(s.left() == 0.375f);                       // no send effect: nothing comes back
        giveGain(s.p.master.sendFx[0]);
        CHECK(s.left() == 0.625f);                       // 0.25 again through the return
        s.p.strips[0].send[0] = 0.5f;
        CHECK(s.left() == doctest::Approx(0.375 + 0.25 * 0.25));
        s.p.strips[0].send[0] = 1.f;
        s.p.master.sendFx[0].params[0] = 0.25f;
        CHECK(s.left() == 0.5f);
        s.p.strips[0].level = 0.375f;                    // the send follows the fader
        CHECK(s.left() == doctest::Approx(0.125 + 0.0625 + 0.03125));
        s.p.strips[0].level = 0.75f;
        s.p.strips[0].mute = true;
        CHECK(s.left() == 0.125f);
        s.p.strips[0].mute = false;
        s.p.master.sendFx[0].on = false;
        CHECK(s.left() == 0.375f);
        // The second bus works the same way.
        giveGain(s.p.master.sendFx[1]);
        s.p.strips[1].send[1] = 1.f;
        CHECK(s.left() == 0.5f);
    }
    SUBCASE("the master effect sees the whole mix") {
        Steady s;
        giveGain(s.p.master.fx, 0.25f);
        CHECK(s.left() == 0.1875f);
        s.p.master.fx.on = false;
        CHECK(s.left() == 0.375f);
    }
    SUBCASE("an instrument that is switched off makes no sound") {
        Steady s;
        giveSine(s.p, 3);
        addClip(s.p, 3, 0, 3840).notes.push_back(note(0, 3000));
        std::vector<float> on, off;
        renderMix(s.p, s.takes, fakeRegistry(), 0, 4800, on);
        s.p.sounds[3].instrument.on = false;
        renderMix(s.p, s.takes, fakeRegistry(), 0, 4800, off);
        CHECK(on[2 * 2400] != 0.375f);
        CHECK(off[2 * 2400] == 0.375f);
    }
}

TEST_CASE("mixer: live changes glide instead of jumping") {
    Steady s;
    AudioEngine e(fakeRegistry());
    e.setSnapshot(makeSnapshot(s.p, s.takes));
    e.play();
    std::vector<float> out = runEngine(e, 6400);
    CHECK(out[2 * 6399] == 0.375f);

    Strip strip = s.p.strips[0];
    strip.level = 0.f;
    e.setStrip(0, strip);
    out = runEngine(e, 16 * kBlock);
    float worstStep = 0.f, prev = 0.375f;
    bool falling = true;
    for (int i = 0; i < 16 * kBlock; ++i) {
        const float v = out[(size_t)i * 2];
        if (v > prev) falling = false;
        worstStep = std::max(worstStep, prev - v);
        prev = v;
    }
    CHECK(falling);
    CHECK(worstStep < 0.25f / 400.f);                    // about 11 ms from one level to the other
    CHECK(out[2 * 100] < 0.375f);
    CHECK(out[2 * 100] > 0.125f);
    CHECK(out[2 * (8 * kBlock)] == 0.125f);              // and then exactly there

    e.setMasterLevel(0.4f);
    out = runEngine(e, 16 * kBlock);
    CHECK(out[2 * 20] < 0.125f);
    CHECK(out[2 * 20] > 0.125f * 0.25f);
    CHECK(out[2 * (8 * kBlock)] == doctest::Approx(0.125 * 0.25));

    // A snapshot carries the model's strips and master: back to where the project is.
    e.setSnapshot(makeSnapshot(s.p, s.takes));
    out = runEngine(e, 16 * kBlock);
    CHECK(out[2 * (16 * kBlock - 1)] == 0.375f);

    // Solo arrives through setStrip as well.
    strip = s.p.strips[1];
    strip.solo = true;
    e.setStrip(1, strip);
    out = runEngine(e, 16 * kBlock);
    CHECK(out[2 * (16 * kBlock - 1)] == 0.125f);
}

TEST_CASE("params: setParam and snapshots reach the right module, and only declared parameters") {
    Steady s;
    giveSine(s.p, 0);
    giveGain(s.p.sounds[0].fx[0]);
    giveGain(s.p.sounds[1].fx[1]);
    giveGain(s.p.master.fx);
    giveGain(s.p.master.sendFx[1]);
    AudioEngine e(fakeRegistry());
    e.setSnapshot(makeSnapshot(s.p, s.takes));
    e.play();
    std::vector<float> out = runEngine(e, 4800);
    CHECK(out[2 * 4799] == 0.375f);
    REQUIRE(FakeGain::instances().size() == 4);          // made in order: track 0, track 1, send B, master
    FakeGain* fx0 = FakeGain::instances()[0];
    FakeGain* fx1 = FakeGain::instances()[1];
    FakeGain* sendB = FakeGain::instances()[2];
    FakeGain* master = FakeGain::instances()[3];
    FakeSine* sine = FakeSine::instances().at(0);
    // Each module was given its starting values before it reached the audio thread.
    CHECK(paramValues(fx0->log, 0) == std::vector<float>{0.5f});
    CHECK(paramValues(sine->log, 0) == std::vector<float>{0.5f});

    e.setParam(0, kSlotFx1, 0, 0.25f);
    out = runEngine(e, 4800);
    CHECK(out[2 * 4799] == 0.25f);
    CHECK(fx0->gain == 0.5f);
    e.setParam(1, kSlotFx2, 0, 1.f);
    e.setParam(0, kSlotInstrument, 0, 0.9f);
    e.setParam(kMasterTrack, kSlotMasterFx, 0, 0.25f);
    e.setParam(kMasterTrack, kSlotSendB, 0, 0.75f);
    out = runEngine(e, 4800);
    CHECK(out[2 * 4799] == doctest::Approx((0.125 + 0.25) * 0.5));
    CHECK(fx1->gain == 2.f);
    CHECK(sine->level == 0.9f);
    CHECK(master->gain == 0.5f);
    CHECK(sendB->gain == 1.5f);

    // Out of range, undeclared, or aimed at an empty slot: ignored without harm.
    const int before = fx0->log.count;
    e.setParam(0, kSlotFx1, 5, 0.3f);                    // test.gain declares only parameter 0
    e.setParam(0, kSlotFx1, 99, 0.3f);
    e.setParam(0, kSlotFx2, 0, 0.3f);                    // nothing in that slot
    e.setParam(12, 0, 0, 0.3f);
    e.setParam(0, 7, 0, 0.3f);
    e.setParam(0, kSlotFx1, 0, 7.f);                     // clamped to 1
    runEngine(e, kBlock);
    CHECK(fx0->log.count == before + 1);
    CHECK(fx0->gain == 2.f);

    // A new snapshot with the same modules: only the values that differ are sent, and the
    // instances stay.
    s.p.sounds[0].fx[0].params[0] = 0.5f;
    s.p.sounds[1].fx[1].params[0] = 1.f;                 // what the engine already has
    s.p.sounds[0].instrument.params[0] = 0.9f;
    s.p.master.fx.params[0] = 0.5f;
    const int fx1Before = fx1->log.count, sineBefore = sine->log.countOf(Logged::Param);
    e.setSnapshot(makeSnapshot(s.p, s.takes));
    out = runEngine(e, 4800);
    CHECK(FakeGain::instances().size() == 4);
    CHECK(FakeGain::instances()[0] == fx0);
    CHECK(fx0->gain == 1.f);
    CHECK(master->gain == 1.f);
    CHECK(fx1->log.count == fx1Before);
    CHECK(sine->log.countOf(Logged::Param) == sineBefore);
    CHECK(out[2 * 4799] == 0.5f);                        // 0.25 + 0.125 * 2
}

TEST_CASE("modules: a changed id swaps the instance, and the old one is freed off the audio thread") {
    const int sinesAtStart = FakeSine::alive.load(), gainsAtStart = FakeGain::alive.load();
    {
        Project p = emptyProject();
        TakeStore takes;
        giveSine(p, 0);
        giveSine(p, 1);
        giveGain(p.sounds[0].fx[0]);
        addClip(p, 0, 0, 96000).notes.push_back(note(0, 90000, 69));
        AudioEngine e(fakeRegistry());
        e.setSnapshot(makeSnapshot(p, takes));
        e.play();
        std::vector<float> out = runEngine(e, 4800);
        CHECK(FakeSine::alive.load() == sinesAtStart + 2);
        CHECK(FakeGain::alive.load() == gainsAtStart + 1);
        CHECK(peakOf(out, 0, 4800) > 0.1f);
        FakeSine* first = FakeSine::instances().at(0);

        // Another instrument on track 0; track 1 loses its instrument; the effect goes away.
        giveSine(p, 0, "test.sine2");
        p.sounds[1].instrument.id.clear();
        p.sounds[0].fx[0].id.clear();
        e.setSnapshot(makeSnapshot(p, takes));
        CHECK(FakeSine::alive.load() == sinesAtStart + 3);   // the new one exists before the swap
        out = runEngine(e, 4800);
        // Still held by the returned packet until the control thread collects.
        CHECK(FakeSine::alive.load() == sinesAtStart + 3);
        e.collectGarbage();
        CHECK(FakeSine::alive.load() == sinesAtStart + 1);
        CHECK(FakeGain::alive.load() == gainsAtStart);
        REQUIRE(FakeSine::instances().size() == 1);
        CHECK(FakeSine::instances()[0] != first);
        // The note that was sounding belonged to the old instance: it eases out over four blocks
        // (Renderer::Mend) and the new one starts clean.
        CHECK(peakOf(out, 4 * kBlock, 4800) == 0.f);

        // The same snapshot again changes nothing.
        e.setSnapshot(makeSnapshot(p, takes));
        runEngine(e, kBlock);
        e.collectGarbage();
        CHECK(FakeSine::alive.load() == sinesAtStart + 1);

        // A missing module, then a present one again.
        p.sounds[0].instrument.id = "nami.not-installed";
        e.setSnapshot(makeSnapshot(p, takes));
        e.locate(0);
        out = runEngine(e, 4800);
        e.collectGarbage();
        CHECK(FakeSine::alive.load() == sinesAtStart);
        CHECK(firstSound(out) == -1);
        giveSine(p, 0);
        e.setSnapshot(makeSnapshot(p, takes));
        e.locate(0);
        out = runEngine(e, 4800);
        CHECK(peakOf(out, 0, 4800) > 0.1f);

        // Snapshots queued but never rendered are cleaned up with the engine.
        giveSine(p, 5);
        e.setSnapshot(makeSnapshot(p, takes));
        giveSine(p, 6);
        e.setSnapshot(makeSnapshot(p, takes));
    }
    CHECK(FakeSine::alive.load() == sinesAtStart);
    CHECK(FakeGain::alive.load() == gainsAtStart);
}

TEST_CASE("automation: lanes move parameters while their clip plays and let go afterwards") {
    Project p = emptyProject();
    TakeStore takes;
    giveSine(p, 0);
    giveGain(p.sounds[0].fx[1]);
    Clip& c = addClip(p, 0, 960, 960);                   // one beat, from frame 24000 to 48000
    c.notes.push_back(note(0, 900));
    AutoLane level;
    level.slot = 0;
    level.param = 0;
    level.points = {{240, 0.2f}, {720, 1.f}};
    AutoLane gain;
    gain.slot = 2;
    gain.param = 0;
    gain.points = {{0, 0.25f}};
    AutoLane ignored;                                    // the modulation slot: not handled yet
    ignored.slot = 3;
    ignored.param = 0;
    ignored.points = {{0, 0.9f}};
    c.lanes = {level, gain, ignored};

    AudioEngine e(fakeRegistry());
    e.setSnapshot(makeSnapshot(p, takes));
    e.play();
    runEngine(e, 375 * kBlock);                          // up to the clip
    FakeSine* sine = FakeSine::instances().at(0);
    FakeGain* fx = FakeGain::instances().at(0);
    CHECK(sine->level == 0.5f);
    CHECK(fx->gain == 1.f);

    runEngine(e, kBlock);                                // the clip's first block
    CHECK(sine->level == 0.2f);                          // flat before the first point
    CHECK(fx->gain == 0.5f);
    runEngine(e, 187 * kBlock);                          // tick 480.6 of the clip is the start of the last block
    CHECK(sine->level == doctest::Approx(0.2 + 0.8 * (187.0 * 64.0 / 25.0 - 240.0) / 480.0).epsilon(1e-4));

    // A knob turned under automation is kept for later, not fought over.
    const int sets = sine->log.countOf(Logged::Param);
    e.setParam(0, kSlotInstrument, 0, 0.75f);
    runEngine(e, kBlock);
    CHECK(sine->log.countOf(Logged::Param) == sets + 1); // just this block's automation value
    CHECK(sine->level < 0.75f);

    runEngine(e, 150 * kBlock);                          // past the last point, still in the clip
    CHECK(sine->level == 1.f);
    runEngine(e, 40 * kBlock);                           // past the clip's end at block 750
    CHECK(sine->level == 0.75f);                         // the sound's own value again
    CHECK(fx->gain == 1.f);

    // The values rose block by block, never jumping back.
    const std::vector<float> seen = paramValues(sine->log, 0);
    REQUIRE(seen.size() > 100);
    int rises = 0;
    for (size_t i = 2; i + 1 < seen.size(); ++i)
        if (seen[i] > seen[i - 1]) ++rises;
    CHECK(rises > 100);
    CHECK(seen[seen.size() - 2] == 1.f);
    CHECK(seen.back() == 0.75f);

    // Stopping inside the clip also lets go.
    e.locate(24000 + 6400);
    runEngine(e, 4 * kBlock);
    CHECK(sine->level != 0.75f);
    e.stop();
    runEngine(e, kBlock);
    CHECK(sine->level == 0.75f);
}

TEST_CASE("live view: position, meters, load, and module state come back to the control thread") {
    Steady s;
    giveSine(s.p, 4);
    s.p.strips[0].pan = 0.f;
    AudioEngine e(fakeRegistry());
    e.setSnapshot(makeSnapshot(s.p, s.takes));
    LiveView live;
    e.readLive(live);
    CHECK(live.tapeFrame == 0);
    CHECK_FALSE(live.playing);

    e.locate(1000);
    e.play();
    e.noteOn(4, 60, 0.4f);   // quiet enough that the mix stays under the limiter
    e.noteOn(4, 64, 0.4f);
    std::vector<float> in((size_t)512 * 2, 0.f);
    in[100] = -0.6f;       // left
    in[201] = 0.3f;        // right
    std::vector<float> out((size_t)512 * 2);
    for (int i = 0; i < 20; ++i) {
        AudioThreadScope audio;
        e.render(out.data(), 512, i == 19 ? in.data() : nullptr);
    }
    e.readLive(live);
    CHECK(live.tapeFrame == 1000 + 20 * 512);
    CHECK(live.tapePos == doctest::Approx(1000.0 + 20 * 512));
    CHECK(e.tapeFrame() == live.tapeFrame);
    CHECK(live.playing);
    CHECK(e.playing());
    CHECK(live.rate == 1.f);
    CHECK(live.trackPeak[0][0] == doctest::Approx(0.25f * kRoot2));
    CHECK(live.trackPeak[0][1] == doctest::Approx(0.f).epsilon(1e-5));
    CHECK(live.trackPeak[1][0] == 0.125f);
    CHECK(live.trackPeak[1][1] == 0.125f);
    CHECK(live.trackPeak[2][0] == 0.f);
    CHECK(live.trackPeak[4][0] > 0.1f);
    CHECK(live.masterPeak[0] > live.masterPeak[1]);
    CHECK(live.masterPeak[1] > 0.125f);
    CHECK(live.inputPeak[0] == doctest::Approx(0.6f));
    CHECK(live.inputPeak[1] == doctest::Approx(0.3f));
    CHECK(live.load > 0.f);
    CHECK(live.loadWorst >= live.load * 0.5f);
    CHECK(live.loadWorst < 1000.f);
    CHECK(live.instrument[4].voices == 2);
    CHECK(live.instrument[4].level > 0.f);
    CHECK(live.instrument[0].voices == 0);
    CHECK(live.limiterGain == 1.f);

    // Meters fall back once the sound stops.
    e.stop();
    e.noteOff(4, 60);
    e.noteOff(4, 64);
    for (int i = 0; i < 200; ++i) {
        AudioThreadScope audio;
        e.render(out.data(), 512, nullptr);
    }
    e.readLive(live);
    CHECK_FALSE(live.playing);
    CHECK(live.rate == 0.f);
    CHECK(live.trackPeak[1][0] < 0.001f);
    CHECK(live.masterPeak[0] < 0.001f);
    CHECK(live.instrument[4].voices == 0);

    // panic silences everything at once.
    e.noteOn(4, 72, 1.f);
    e.render(out.data(), 512, nullptr);
    CHECK(peakOf(out, 0, 512) > 0.1f);
    e.panic();
    e.render(out.data(), 512, nullptr);
    e.render(out.data(), 512, nullptr);
    CHECK(peakOf(out, 0, 512) == 0.f);
    CHECK(FakeSine::instances().at(0)->log.countOf(Logged::Reset) == 1);
}
