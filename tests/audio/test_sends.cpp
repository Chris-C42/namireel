// SPDX-License-Identifier: GPL-3.0-or-later
// The send buses and the master chain inside the renderer: what they leave alone, how the send
// and return levels scale, tails and sleep, print and mixdown, the realtime rules, and the cost
// in a whole mix.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <vector>

#include "doctest.h"

#include "audio/engine.h"
#include "audio/master_chain.h"
#include "dsp/denormal.h"
#include "fakes.h"

using namespace nr;
using namespace nrtest;

namespace {

// The real modules and the fakes in one registry.
const ModuleRegistry& mixedRegistry() {
    static ModuleRegistry* r = nullptr;
    if (!r) {
        r = new ModuleRegistry;
        registerBuiltinModules(*r);
        r->addInstrument(FakeSine::moduleInfo(), FakeSine::make);
        r->addEffect(FakeGain::moduleInfo(), FakeGain::make);
    }
    return *r;
}

ModuleState module(const char* id) {
    ModuleState m;
    m.id = id;
    const ModuleInfo* info = mixedRegistry().find(id);
    REQUIRE(info);
    defaultParams(*info, m.params.data());
    return m;
}

// A renderer driven block by block, as renderMix does, so a test can look inside it.
struct Rig {
    Renderer r;
    Rig(const Project& p, const TakeStore& takes, const ModuleRegistry& reg = mixedRegistry()) {
        SlotIds ids;
        SnapshotPacket* packet = makePacket(makeSnapshot(p, takes), reg, ids);
        r.applySnapshot(*packet);
        destroyPacket(packet);
    }
    ~Rig() { r.modules().destroy(); }
    std::vector<float> run(int blocks) {
        std::vector<float> out((size_t)blocks * kBlock * 2);
        float l[kBlock], rr[kBlock];
        for (int b = 0; b < blocks; ++b) {
            r.renderBlock(l, rr);
            r.clearEvents();
            for (int i = 0; i < kBlock; ++i) {
                out[((size_t)b * kBlock + (size_t)i) * 2] = l[i];
                out[((size_t)b * kBlock + (size_t)i) * 2 + 1] = rr[i];
            }
        }
        return out;
    }
};

// Track 0 plays a steady 0.25 and track 1 a steady 0.125 for a second.
struct Steady {
    TakeStore takes;
    Project p = emptyProject();
    Steady() {
        addRegion(p, 0, steadyTake(takes, 8192, 48000), 0, 48000);
        addRegion(p, 1, steadyTake(takes, 4096, 48000), 0, 48000);
    }
    float left() const {
        std::vector<float> out;
        renderMix(p, takes, mixedRegistry(), 0, 4800, out);
        return out[2 * 2400];
    }
};

// Four Tide tracks with chords, effects in their slots, tape regions, the pocket machine.
Project realProject(TakeStore& takes, int seconds = 4) {
    Project p = emptyProject();
    arrangementOf(p).machine = "nami.pocket";
    arrangementOf(p).bpm = 100.0;
    const TakeId tone = sineTake(takes, 330.0, (int64_t)seconds * 48000, 0.3f);
    const TakeId noise = noiseTake(takes, (int64_t)seconds * 48000, 5000);
    for (int t = 0; t < 4; ++t) {
        p.sounds[(size_t)t].instrument = module("nami.tide");
        Clip& c = addClip(p, t, 0, (int64_t)seconds * 2 * kPPQ);
        for (int i = 0; i < seconds * 4; ++i)
            for (int v = 0; v < 2; ++v) c.notes.push_back(note(i * 480, 300, 48 + t * 5 + v * 4 + (i % 3), 90));
        p.strips[(size_t)t].pan = 0.2f + 0.2f * (float)t;
    }
    p.sounds[0].fx[0] = module("nami.cove");
    p.sounds[1].fx[1] = module("nami.grotto");
    p.sounds[2].fx[0] = module("nami.swell");
    addRegion(p, 4, tone, 0, (int64_t)seconds * 48000);
    addRegion(p, 5, noise, 1000, (int64_t)seconds * 24000, 0, 0.4f);
    return p;
}

bool sameAudio(const std::vector<float>& a, const std::vector<float>& b) {
    return a.size() == b.size() && std::memcmp(a.data(), b.data(), a.size() * sizeof(float)) == 0;
}

}  // namespace

TEST_CASE("sends: at zero, with the master at its defaults, the mix is bit-identical to no buses at all") {
    TakeStore takes;
    const Project plain = realProject(takes);
    std::vector<float> before;
    renderMix(plain, takes, mixedRegistry(), 0, 4 * 48000, before);
    REQUIRE(peakOf(before, 0, 4 * 48000) > 0.05f);

    // A new tape's buses: a reverb and an echo, fully wet; every send at zero.
    Project buses = plain;
    setNewTapeSends(buses.master, mixedRegistry());
    REQUIRE(buses.master.sendFx[0].id == "nami.grotto");
    REQUIRE(buses.master.sendFx[1].id == "nami.cove");
    CHECK(buses.master.sendFx[0].params[3] == 1.f);   // their mix, fully wet
    CHECK(buses.master.sendFx[1].params[3] == 1.f);
    std::vector<float> after;
    renderMix(buses, takes, mixedRegistry(), 0, 4 * 48000, after);
    CHECK(sameAudio(after, before));

    // The same through the realtime engine, in odd callback sizes, against the engine without buses.
    for (int callback : {64, 333}) {
        CAPTURE(callback);
        AudioEngine a(mixedRegistry()), b(mixedRegistry());
        a.setSnapshot(makeSnapshot(plain, takes));
        b.setSnapshot(makeSnapshot(buses, takes));
        a.play();
        b.play();
        CHECK(sameAudio(runEngine(a, 2 * 48000, callback), runEngine(b, 2 * 48000, callback)));
    }

    // The buses never ran: they are asleep, and cost nothing.
    Rig rig(buses, takes);
    rig.r.play();
    rig.run(500);
    CHECK(rig.r.bus(0).idle());
    CHECK(rig.r.bus(1).idle());
    CHECK_FALSE(rig.r.chain().eqActive());
    CHECK_FALSE(rig.r.chain().compActive());
}

TEST_CASE("sends: send and return levels scale as stated") {
    Steady s;
    giveGain(s.p.master.sendFx[0]);   // passes the bus through unchanged
    CHECK(s.left() == 0.375f);         // send at zero: nothing comes back
    s.p.strips[0].send[0] = 1.f;
    CHECK(s.left() == 0.625f);         // unity send, unity return: the track again
    s.p.strips[0].send[0] = 0.5f;      // a send's gain is its value squared
    CHECK(s.left() == doctest::Approx(0.375 + 0.25 * 0.25));
    s.p.strips[0].send[0] = 1.f;
    s.p.master.sendReturn[0] = 0.375f; // as a fader: half way to unity is a quarter of the gain
    CHECK(s.left() == doctest::Approx(0.375 + 0.25 * 0.25));
    s.p.strips[0].send[0] = 0.f;
    s.p.strips[1].send[0] = 1.f;       // the quieter track, to stay under the limiter
    s.p.master.sendReturn[0] = 1.f;    // the top is (4/3)^2, about +5 dB
    CHECK(s.left() == doctest::Approx(0.375 + 0.125 * (16.0 / 9.0)));
    s.p.master.sendReturn[0] = 0.f;
    CHECK(s.left() == 0.375f);
    s.p.strips[1].send[0] = 0.f;
    s.p.strips[0].send[0] = 1.f;
    s.p.master.sendReturn[0] = 0.75f;
    // Bus B is independent of A, and both add up.
    giveGain(s.p.master.sendFx[1], 0.25f);   // halves
    s.p.strips[1].send[1] = 1.f;
    CHECK(s.left() == doctest::Approx(0.625 + 0.125 * 0.5));
    s.p.master.sendReturn[1] = 0.375f;
    CHECK(s.left() == doctest::Approx(0.625 + 0.125 * 0.5 * 0.25));
    // An empty bus returns nothing, whatever is sent to it.
    s.p.master.sendFx[1] = ModuleState();
    CHECK(s.left() == 0.625f);
}

TEST_CASE("sends: a return level change glides; the bus meter follows the return") {
    Steady s;
    giveGain(s.p.master.sendFx[0]);
    s.p.strips[0].send[0] = 1.f;
    AudioEngine e(mixedRegistry());
    e.setSnapshot(makeSnapshot(s.p, s.takes));
    e.play();
    std::vector<float> out = runEngine(e, 4800);
    CHECK(out[2 * 4799] == 0.625f);
    LiveView live;
    e.readLive(live);
    CHECK(live.busPeak[0][0] == 0.25f);
    CHECK(live.busPeak[1][0] == 0.f);

    s.p.master.sendReturn[0] = 0.f;
    e.setSnapshot(makeSnapshot(s.p, s.takes));
    out = runEngine(e, 16 * kBlock);
    float worst = 0.f, prev = 0.625f;
    for (int i = 0; i < 16 * kBlock; ++i) {
        worst = std::max(worst, std::fabs(out[(size_t)i * 2] - prev));
        prev = out[(size_t)i * 2];
    }
    CHECK(worst < 0.25f / 400.f);
    CHECK(out[2 * (16 * kBlock - 1)] == 0.375f);
}

TEST_CASE("sends: the effect's tail rings on after the track stops, then the bus goes to sleep") {
    TakeStore takes;
    Project p = emptyProject();
    addRegion(p, 0, noiseTake(takes, 12000, 8000), 0, 12000);   // a quarter second of noise
    p.strips[0].send[0] = 1.f;
    p.master.sendFx[0] = sendBusModule(*mixedRegistry().find("nami.grotto"));
    p.master.sendFx[0].params[1] = 0.3f;   // a decay of about a second
    Rig rig(p, takes);
    rig.r.play();
    CHECK(rig.r.bus(0).idle());
    std::vector<float> out = rig.run(750);   // 1 s
    // The reverb is still sounding well after the noise ended at 0.25 s.
    CHECK(peakOf(out, 24000, 30000) > 1e-3f);
    CHECK_FALSE(rig.r.bus(0).idle());
    // Its tail dies; the output is exactly silent from when the reverb itself fell silent; three
    // seconds after that the bus sleeps.
    int blocks = 0;
    while (!rig.r.bus(0).idle() && blocks < 750 * 20) {
        const std::vector<float> more = rig.run(1);
        out.insert(out.end(), more.begin(), more.end());
        ++blocks;
    }
    CHECK(rig.r.bus(0).idle());
    const int64_t total = (int64_t)out.size() / 2;
    const int64_t last = [&] {
        for (int64_t i = total - 1; i >= 0; --i)
            if (out[(size_t)i * 2] != 0.f || out[(size_t)i * 2 + 1] != 0.f) return i;
        return (int64_t)-1;
    }();
    MESSAGE("reverb silent after ", last / 48000.0, " s; bus asleep after ", total / 48000.0, " s");
    CHECK(last > 30000);
    // The wait counts from when the reverb fell below -140 dB, a little before its last bit.
    CHECK(total - last > SendBus::kIdleBlocks * kBlock / 2);
    CHECK(total - last <= SendBus::kIdleBlocks * kBlock + 2 * kBlock);
    // And it stays asleep, and silent.
    const std::vector<float> later = rig.run(750 * 2);
    CHECK(rig.r.bus(0).idle());
    CHECK(peakOf(later, 0, 750 * 2 * kBlock) == 0.f);

    // Asleep it does no work: a fake effect on the bus counts its blocks.
    Project q = emptyProject();
    TakeStore t2;
    addRegion(q, 0, steadyTake(t2, 8192, 4800), 0, 4800);   // a tenth of a second
    q.strips[0].send[0] = 1.f;
    giveGain(q.master.sendFx[0]);
    Rig fake(q, t2);
    FakeGain* bus = FakeGain::instances().back();
    fake.r.play();
    fake.run(100);
    const long busy = bus->blocks;
    CHECK(busy == 100);                  // running while fed, and while its output is still being watched
    fake.run(SendBus::kIdleBlocks + 10);
    CHECK(fake.r.bus(0).idle());
    const long slept = bus->blocks;
    fake.run(1000);
    CHECK(bus->blocks == slept);         // not run at all
    CHECK(slept < 100 + SendBus::kIdleBlocks);
    // Input wakes it.
    fake.r.locate(0);
    fake.run(10);
    CHECK_FALSE(fake.r.bus(0).idle());
    CHECK(bus->blocks == slept + 10);
}

TEST_CASE("sends: printing leaves the sends out; the mixdown has them and the master chain") {
    TakeStore takes;
    Project p = emptyProject();
    giveSine(p, 0);
    Clip& c = addClip(p, 0, 0, 1920);
    c.notes.push_back(note(0, 960, 60));
    c.notes.push_back(note(960, 480, 64));

    // A print with the track sent hard to a reverb and an echo is the same take as without.
    const TakeId plain = printRange(p, takes, mixedRegistry(), 0, 0, 1920, takes);
    p.strips[0].send[0] = p.strips[0].send[1] = 1.f;
    setNewTapeSends(p.master, mixedRegistry());
    p.master.comp[1] = 0.7f;                 // and a compressor that would change it, were it in the print
    p.master.eq[0] = 1.f;
    const TakeId sent = printRange(p, takes, mixedRegistry(), 0, 0, 1920, takes);
    REQUIRE(plain != 0);
    REQUIRE(sent != 0);
    REQUIRE(takes.get(plain)->pcm.size() == takes.get(sent)->pcm.size());
    CHECK(takes.get(plain)->pcm == takes.get(sent)->pcm);

    // The mixdown is the renderer at full: the tail is there after the notes end, and the
    // master chain has acted.
    Project dry = p;
    dry.strips[0].send[0] = dry.strips[0].send[1] = 0.f;
    dry.master = Master();
    std::vector<float> wet, flat;
    renderMix(p, takes, mixedRegistry(), 0, 3 * 48000, wet);
    renderMix(dry, takes, mixedRegistry(), 0, 3 * 48000, flat);
    CHECK(peakOf(flat, 72000, 96000) == 0.f);    // the notes end at 1.5 s
    CHECK(peakOf(wet, 72000, 96000) > 1e-3f);    // the reverb and the echo carry on
    // The same mixdown, block for block, as the realtime engine plays after locate and play.
    AudioEngine e(mixedRegistry());
    e.setSnapshot(makeSnapshot(p, takes));
    e.locate(0);
    e.play();
    CHECK(sameAudio(runEngine(e, 3 * 48000, 480), wet));
}

TEST_CASE("sends: realtime rules with every new stage running") {
    TakeStore takes;
    Project p = realProject(takes);
    setNewTapeSends(p.master, mixedRegistry());
    p.master.fx = module("nami.swell");
    p.strips[0].send[0] = 0.8f;
    p.strips[1].send[1] = 0.6f;
    p.strips[4].send[0] = 0.5f;
    p.master.eq[0] = 0.7f;
    p.master.eq[1] = 0.3f;
    p.master.eq[3] = 0.6f;
    p.master.comp[1] = 0.5f;
    p.master.comp[4] = 0.2f;
    p.master.sendReturn[1] = 0.6f;

    // The same performance cut into different callback sizes gives the same bits.
    auto perform = [&](const std::vector<int>& sizes) {
        AudioEngine e(mixedRegistry());
        e.setSnapshot(makeSnapshot(p, takes));
        e.play();
        std::vector<float> out((size_t)3 * 48000 * 2);
        int64_t done = 0;
        size_t turn = 0;
        const int64_t change = 64 * 400;   // every size below divides it
        while (done < 3 * 48000) {
            if (done == change) {
                Project q = p;
                q.master.eq[2] = 0.9f;
                q.master.comp[0] = 0.4f;
                q.master.sendReturn[0] = 0.4f;
                q.strips[2].send[0] = 1.f;
                e.setSnapshot(makeSnapshot(q, takes));
            }
            int n = sizes[turn++ % sizes.size()];
            if (done < change && done + n > change) n = (int)(change - done);
            n = (int)std::min<int64_t>(n, 3 * 48000 - done);
            AudioThreadScope audio;
            e.render(out.data() + done * 2, n, nullptr);
            done += n;
        }
        return out;
    };
    const long allocs = gAudioAllocs.load(), frees = gAudioFrees.load();
    const std::vector<float> base = perform({64});
    CHECK(peakOf(base, 0, 3 * 48000) > 0.05f);
    for (const std::vector<int>& sizes : std::vector<std::vector<int>>{{100}, {512}, {1, 37, 64, 255, 480, 1024, 3}}) {
        CAPTURE(sizes[0]);
        CHECK(sameAudio(perform(sizes), base));
    }
    CHECK(gAudioAllocs.load() == allocs);
    CHECK(gAudioFrees.load() == frees);
}

TEST_CASE("sends: a frozen granular delay sounds on with nothing sent to it, and sleeps once let go") {
    TakeStore takes;
    Project p = emptyProject();
    giveSine(p, 0);
    addClip(p, 0, 0, 1920).notes = {note(0, 1900)};
    p.strips[0].send[0] = 1.f;
    p.master.sendFx[0] = sendBusModule(*mixedRegistry().find("nami.eddy"));
    Rig rig(p, takes);
    rig.r.play();
    rig.run(600);
    rig.r.setParam(kMasterTrack, kSlotSendA, 7, 1.f);   // freeze
    rig.run(7500);                                      // ten seconds
    CHECK_FALSE(rig.r.bus(0).idle());
    CHECK(peakOf(rig.run(750), 0, 48000) > 0.02f);
    rig.r.setParam(kMasterTrack, kSlotSendA, 7, 0.f);
    rig.run(750 * 16);
    CHECK(rig.r.bus(0).idle());
}

TEST_CASE("sends: nothing out of bounds under random settings") {
    TakeStore takes;
    Project p = realProject(takes, 2);
    setNewTapeSends(p.master, mixedRegistry());
    p.master.fx = module("nami.sluice");
    const char* effects[] = {"", "nami.grotto", "nami.cove", "nami.sluice", "nami.swell", "nami.barnacle", "test.gain",
                             "nami.breaker", "nami.spindrift", "nami.eddy"};
    const int kinds = (int)(sizeof effects / sizeof effects[0]);
    uint32_t s = 12345;
    auto rnd = [&] {
        s = s * 1664525u + 1013904223u;
        return (float)(s >> 8) * (1.f / 16777216.f);
    };
    AudioEngine e(mixedRegistry());
    e.setSnapshot(makeSnapshot(p, takes));
    e.play();
    bool finite = true;
    float peak = 0.f;
    for (int round = 0; round < 60; ++round) {
        for (float& v : p.master.eq) v = rnd();
        for (float& v : p.master.comp) v = rnd();
        for (float& v : p.master.sendReturn) v = rnd();
        p.master.level = rnd();
        for (Strip& st : p.strips) {
            st.send[0] = rnd();
            st.send[1] = rnd();
            st.level = rnd();
        }
        if (round % 5 == 0) {
            for (int k = 0; k < 2; ++k) {
                const char* id = effects[(int)(rnd() * ((float)kinds - 0.01f))];
                const ModuleInfo* info = *id ? mixedRegistry().find(id) : nullptr;
                p.master.sendFx[(size_t)k] = info ? sendBusModule(*info) : ModuleState();
            }
        }
        for (ModuleState* m : {&p.master.sendFx[0], &p.master.sendFx[1], &p.master.fx})
            for (float& v : m->params) v = rnd();
        e.setSnapshot(makeSnapshot(p, takes));
        if (round % 17 == 16) e.panic();
        if (round % 7 == 3) e.locate((int64_t)(rnd() * 90000.f));
        const std::vector<float> out = runEngine(e, 1600 + round * 37, 256);
        for (float v : out) {
            if (!std::isfinite(v)) finite = false;
            peak = std::max(peak, std::fabs(v));
        }
        e.collectGarbage();
    }
    CHECK(finite);
    CHECK(peak < 1.6f);   // the limiter's ceiling times the master level's top
}

TEST_CASE("benchmark: a whole mix with the send buses and the master chain") {
    enableFlushToZero();
    struct Case {
        const char* name;
        int setup;
    };
    const Case cases[] = {
        {"8 tracks, no buses (as before)", 0},
        {"... new tape's buses, sends at zero", 1},
        {"... sends up into reverb and echo", 2},
        {"... and the master EQ and compressor", 3},
    };
    const int seconds = 10;
    const int64_t frames = (int64_t)seconds * kSampleRate;
    double baseline = 0.0;
    for (const Case& c : cases) {
        TakeStore takes;
        Project p = emptyProject();
        arrangementOf(p).machine = "nami.pocket";
        const TakeId tone = sineTake(takes, 330.0, frames + kSampleRate, 0.3f);
        for (int t = 0; t < kTracks; ++t) {
            giveSine(p, t);
            p.sounds[(size_t)t].instrument.params[0] = 0.2f;
            Clip& clip = addClip(p, t, 0, (int64_t)(seconds + 1) * 2 * kPPQ);
            for (int beat = 0; beat < (seconds + 1) * 2; ++beat)
                for (int v = 0; v < 3; ++v) clip.notes.push_back(note(beat * kPPQ, kPPQ - 20, 40 + t * 3 + v * 4));
            addRegion(p, t, tone, 0, frames + kSampleRate, 0, 0.2f);
            p.strips[(size_t)t].pan = (float)t / 7.f;
        }
        if (c.setup >= 1) setNewTapeSends(p.master, mixedRegistry());
        if (c.setup >= 2)
            for (int t = 0; t < kTracks; ++t) {
                p.strips[(size_t)t].send[0] = 0.4f;
                p.strips[(size_t)t].send[1] = t % 2 ? 0.3f : 0.f;
            }
        if (c.setup >= 3) {
            p.master.eq[0] = 0.6f;
            p.master.eq[1] = 0.4f;
            p.master.eq[2] = 0.6f;
            p.master.comp[0] = 0.5f;
            p.master.comp[1] = 0.5f;
        }
        AudioEngine e(mixedRegistry());
        e.setSnapshot(makeSnapshot(p, takes));
        e.play();
        std::vector<float> buf((size_t)512 * 2);
        double best = 1e30;
        for (int run = 0; run < 3; ++run) {
            e.locate(0);
            const auto began = std::chrono::steady_clock::now();
            for (int64_t done = 0; done < frames; done += 512) {
                AudioThreadScope audio;
                e.render(buf.data(), 512, nullptr);
            }
            const std::chrono::duration<double> took = std::chrono::steady_clock::now() - began;
            best = std::min(best, took.count());
        }
        const double percent = 100.0 * best / seconds;
        if (c.setup == 0) baseline = percent;
        std::printf("[benchmark] %-40s %.3f%% of real time (%+.3f%% against no buses)\n", c.name, percent, percent - baseline);
        std::fflush(stdout);
        CHECK(percent < 100.0);
    }
}
