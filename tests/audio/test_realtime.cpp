// SPDX-License-Identifier: GPL-3.0-or-later
// The realtime contract: the same output at any callback size, the same output offline, no
// allocation on the audio thread, and survival with a busy control thread. Plus a benchmark.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <thread>
#include <vector>

#include "doctest.h"

#include "audio/engine.h"
#include "fakes.h"

using namespace nr;
using namespace nrtest;

namespace {

// A project with a bit of everything in it.
struct Busy {
    TakeStore takes;
    Project p = emptyProject();

    explicit Busy(const char* machine = "nami.pocket") {
        Arrangement& a = arrangementOf(p);
        a.bpm = 126.0;
        a.swing = 0.3f;
        a.machine = machine;
        a.loop = true;
        a.loopIn = 960;
        a.loopOut = 2997;       // frames 22857 to 71357: not on the block grid
        const TakeId tone = sineTake(takes, 440.0, 96000, 0.3f);
        const TakeId noise = noiseTake(takes, 96000, 6000);

        for (int t = 0; t < 4; ++t) {
            giveSine(p, t);
            Clip& c = addClip(p, t, 0, 7680);
            if (t == 1) c.loopLength = 1920;
            for (int i = 0; i < 32; ++i) {
                Note n = note(i * 240 + t * 30, 200, 48 + t * 7 + (i % 5) * 2, 60 + i);
                n.ratchet = i % 4 == 3 ? 3 : 1;
                n.chance = i % 3 == 0 ? 60 : 100;
                n.micro = i % 2 ? 11 : -7;
                n.glide = i % 7 == 0;
                c.notes.push_back(n);
            }
            AutoLane level;
            level.slot = 0;
            level.param = 0;
            level.points = {{0, 0.3f}, {3840, 0.8f}, {7680, 0.4f}};
            c.lanes.push_back(level);
            if (t == 2) {
                AutoLane fx;
                fx.slot = 2;
                fx.param = 0;
                fx.points = {{0, 0.6f}, {1000, 0.2f}, {5000, 0.5f}};
                c.lanes.push_back(fx);
            }
        }
        giveGain(p.sounds[1].fx[0], 0.4f);
        giveGain(p.sounds[2].fx[1], 0.6f);
        giveGain(p.master.sendFx[0]);
        giveGain(p.master.fx, 0.45f);
        p.strips[0].send[0] = 0.5f;
        p.strips[4].send[0] = 0.7f;
        p.strips[1].pan = 0.2f;
        p.strips[3].level = 0.6f;
        p.strips[4].level = 0.5f;
        p.strips[5].pan = 0.8f;

        addRegion(p, 4, tone, 0, 96000);
        addRegion(p, 5, noise, 10000, 50000, 2000, 0.5f, true);
        addRegion(p, 6, tone, 500, 30000);
        addRegion(p, 6, noise, 40000, 30000, 0, 0.3f);
    }
};

struct Result {
    std::vector<float> audio;
    std::vector<EngineEvent> events;
};

// Plays a fixed performance over the busy project, asking for audio in the given callback
// sizes (cycled). Control calls land at multiples of 25600 frames, which every size divides.
Result perform(const Busy& busy, const std::vector<int>& sizes) {
    Result r;
    AudioEngine e(fakeRegistry());
    e.setSnapshot(makeSnapshot(busy.p, busy.takes));
    e.setMetronome(0.5f);
    e.setTapeRate(0.83f);
    e.locate(1000);
    e.noteOn(0, 72, 0.7f);
    e.play();

    size_t turn = 0;
    auto run = [&](int64_t frames) {
        const size_t at = r.audio.size();
        r.audio.resize(at + (size_t)frames * 2);
        int64_t done = 0;
        while (done < frames) {
            const int n = (int)std::min<int64_t>(sizes[turn++ % sizes.size()], frames - done);
            AudioThreadScope audio;
            e.render(r.audio.data() + at + (size_t)done * 2, n, nullptr);
            done += n;
        }
    };
    const int64_t part = 25600;

    run(2 * part);
    e.setTapeRate(1.f);
    e.noteOff(0, 72);
    Strip s = busy.p.strips[4];
    s.level = 0.9f;
    s.pan = 0.1f;
    e.setStrip(4, s);
    e.setParam(1, kSlotFx1, 0, 0.7f);
    run(2 * part);                                   // crosses loop out
    e.setTapeRate(-1.2f);
    e.setMasterLevel(0.6f);
    e.setBend(0, 1.5f);
    e.noteOn(3, 50, 1.f);
    run(part);                                       // backwards across loop in
    e.stop();
    e.locate(60000);
    e.setTapeRate(1.f);
    Project changed = busy.p;                        // another instrument on track 3, another machine
    changed.sounds[3].instrument.id = "test.sine2";
    {
        auto arr = std::make_shared<Arrangement>(*busy.p.arrangement);
        arr->machine = "nami.clean";
        changed.arrangement = arr;
    }
    e.setSnapshot(makeSnapshot(changed, busy.takes));
    e.play();
    run(part);

    EngineEvent ev;
    while (e.pollEvent(ev)) r.events.push_back(ev);
    return r;
}

bool sameEvents(const std::vector<EngineEvent>& a, const std::vector<EngineEvent>& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (a[i].type != b[i].type || a[i].track != b[i].track || a[i].note != b[i].note) return false;
        if (a[i].frame != b[i].frame || a[i].tick != b[i].tick || a[i].velocity != b[i].velocity) return false;
    }
    return true;
}

}  // namespace

TEST_CASE("realtime: the output is bit-identical whatever the callback size") {
    const Busy busy;
    const Result base = perform(busy, {64});
    REQUIRE(base.audio.size() == (size_t)6 * 25600 * 2);

    // The performance really did exercise the engine.
    float peak = 0.f;
    for (float v : base.audio) {
        REQUIRE(std::isfinite(v));
        peak = std::max(peak, std::fabs(v));
    }
    CHECK(peak > 0.2f);
    CHECK(peak < 1.f);
    int wraps = 0, echoes = 0;
    for (const EngineEvent& ev : base.events) {
        if (ev.type == EngineEventType::LoopWrapped) ++wraps;
        if (ev.type == EngineEventType::NoteOn || ev.type == EngineEventType::NoteOff) ++echoes;
    }
    CHECK(wraps >= 3);
    CHECK(echoes == 3);

    const std::vector<std::vector<int>> shapes = {{100}, {512}, {1024}, {1, 37, 64, 255, 480, 1024, 3}};
    for (const std::vector<int>& sizes : shapes) {
        CAPTURE(sizes[0]);
        const Result other = perform(busy, sizes);
        REQUIRE(other.audio.size() == base.audio.size());
        CHECK(std::memcmp(other.audio.data(), base.audio.data(), base.audio.size() * sizeof(float)) == 0);
        CHECK(sameEvents(other.events, base.events));
    }
}

TEST_CASE("realtime: renderMix gives exactly what the engine plays after locate and play") {
    for (const char* machine : {"nami.clean", "nami.pocket"}) {
        CAPTURE(machine);
        const Busy busy(machine);
        const int64_t from = 3000, frames = 96000;
        AudioEngine e(fakeRegistry());
        e.setSnapshot(makeSnapshot(busy.p, busy.takes));
        e.locate(from);
        e.play();
        const std::vector<float> realtime = runEngine(e, frames, 480);
        std::vector<float> offline;
        renderMix(busy.p, busy.takes, fakeRegistry(), from, from + frames, offline);
        REQUIRE(offline.size() == realtime.size());
        CHECK(std::memcmp(offline.data(), realtime.data(), realtime.size() * sizeof(float)) == 0);
        CHECK(peakOf(offline, 0, frames) > 0.2f);

        // A length that is not a whole number of blocks, and an empty range.
        std::vector<float> shorter;
        renderMix(busy.p, busy.takes, fakeRegistry(), from, from + 1000, shorter);
        REQUIRE(shorter.size() == 2000);
        CHECK(std::memcmp(shorter.data(), realtime.data(), shorter.size() * sizeof(float)) == 0);
        renderMix(busy.p, busy.takes, fakeRegistry(), from, from, shorter);
        CHECK(shorter.empty());
    }
}

TEST_CASE("realtime: nothing is allocated or freed on the audio thread") {
    // The watch itself works: this is counted.
    const long seenBefore = gAudioAllocs.load();
    const long freedBefore = gAudioFrees.load();
    {
        AudioThreadScope audio;
        int* volatile probe = new int(1);   // volatile, so the pair cannot be optimised away
        delete probe;
    }
    REQUIRE(gAudioAllocs.load() == seenBefore + 1);
    REQUIRE(gAudioFrees.load() == freedBefore + 1);

    const long allocs = gAudioAllocs.load(), frees = gAudioFrees.load();
    const Busy busy;
    perform(busy, {64});
    perform(busy, {1, 37, 64, 255, 480, 1024, 3});

    // Module swaps, panic, and a full garbage queue, all between audio callbacks.
    {
        Project p = busy.p;
        AudioEngine e(fakeRegistry());
        e.setSnapshot(makeSnapshot(p, busy.takes));
        e.play();
        runEngine(e, 6400, 512);
        const char* ids[4] = {"test.sine2", "", "nami.not-installed", "test.sine"};
        for (int i = 0; i < 40; ++i) {
            giveSine(p, i % 8, ids[i % 4]);
            if (i % 3 == 0) giveGain(p.sounds[(size_t)(i % 8)].fx[(size_t)(i % 2)], 0.3f);
            else p.sounds[(size_t)(i % 8)].fx[(size_t)(i % 2)].id.clear();
            p.strips[(size_t)(i % 8)].level = 0.3f + 0.01f * (float)i;
            e.setSnapshot(makeSnapshot(p, busy.takes));
            e.noteOn(i % 8, 50 + i, 0.6f);
            if (i % 10 == 9) e.panic();
            if (i % 7 == 6) e.locate(i * 900);
            runEngine(e, 1000, i % 2 ? 100 : 512);
        }
        e.collectGarbage();
    }
    CHECK(gAudioAllocs.load() == allocs);
    CHECK(gAudioFrees.load() == frees);
}

TEST_CASE("realtime: the audio thread keeps going while the control thread does everything at once") {
    const long allocs = gAudioAllocs.load(), frees = gAudioFrees.load();
    const int sines = FakeSine::alive.load(), gains = FakeGain::alive.load();
    {
        const Busy busy;
        Project p = busy.p;
        AudioEngine e(fakeRegistry());
        e.setSnapshot(makeSnapshot(p, busy.takes));
        e.play();

        std::atomic<bool> quit{false}, bad{false};
        std::atomic<long> rendered{0};
        std::thread audio([&] {
            tlAudioThread = true;
            float buf[2 * 512];
            const int sizes[5] = {64, 512, 100, 256, 37};
            int turn = 0;
            while (!quit.load()) {
                const int n = sizes[turn++ % 5];
                e.render(buf, n, nullptr);
                for (int i = 0; i < 2 * n; ++i)
                    if (!std::isfinite(buf[i]) || std::fabs(buf[i]) > 1.6f) bad.store(true);
                rendered.fetch_add(n);
            }
            tlAudioThread = false;
        });

        const char* ids[4] = {"test.sine2", "", "nami.not-installed", "test.sine"};
        long events = 0;
        LiveView live;
        for (int i = 0; i < 400; ++i) {
            const int t = i % 8;
            giveSine(p, t, ids[i % 4]);
            if (i % 3 == 0) giveGain(p.sounds[(size_t)t].fx[(size_t)(i % 2)], 0.3f);
            else p.sounds[(size_t)t].fx[(size_t)(i % 2)].id.clear();
            if (i % 5 == 0) {
                auto arr = std::make_shared<Arrangement>(*p.arrangement);
                arr->machine = i % 10 == 0 ? "nami.clean" : "nami.pocket";
                arr->bpm = 90.0 + i % 60;
                auto lane = std::make_shared<TrackLane>(*arr->tracks[(size_t)(i % 4)]);
                if (!lane->clips.empty()) {
                    auto clip = std::make_shared<Clip>(*lane->clips[0]);
                    clip->notes.push_back(note(clip->notes.back().start + 10, 100, 40 + i % 30));
                    lane->clips[0] = clip;
                }
                arr->tracks[(size_t)(i % 4)] = lane;
                p.arrangement = arr;
            }
            p.strips[(size_t)t].level = 0.2f + 0.001f * (float)i;
            e.setSnapshot(makeSnapshot(p, busy.takes));
            e.noteOn(t, 40 + i % 40, 0.5f);
            e.setParam(t, i % 3, 0, 0.3f + 0.001f * (float)i);
            e.setStrip((t + 3) % 8, p.strips[(size_t)t]);
            e.setBend(t, 0.01f * (float)(i % 100));
            if (i % 10 == 0) e.locate((int64_t)i * 1000);
            if (i % 25 == 0) e.setTapeRate(i % 50 == 0 ? 1.f : -0.7f);
            if (i % 50 == 49) e.panic();
            if (i % 40 == 39) e.play();
            EngineEvent ev;
            while (e.pollEvent(ev)) ++events;
            e.readLive(live);
            if (!std::isfinite(live.rate) || live.tapeFrame < 0 || live.tapeFrame > kTapeFrames) bad.store(true);
            e.collectGarbage();
            // Carry on once the audio thread has taken a few more blocks, however busy the machine is.
            const long seen = rendered.load();
            std::this_thread::sleep_for(std::chrono::microseconds(300));
            while (rendered.load() < seen + 2 * kBlock) std::this_thread::yield();
            e.noteOff(t, 40 + i % 40);
        }
        // Let the audio thread take in the last messages before it stops.
        const long mark = rendered.load();
        while (rendered.load() < mark + 4096) std::this_thread::yield();
        quit.store(true);
        audio.join();
        e.collectGarbage();

        CHECK_FALSE(bad.load());
        CHECK(rendered.load() > 48000);
        CHECK(events > 400);
        CHECK(e.droppedMessages() == 0);
    }
    CHECK(gAudioAllocs.load() == allocs);
    CHECK(gAudioFrees.load() == frees);
    CHECK(FakeSine::alive.load() == sines);
    CHECK(FakeGain::alive.load() == gains);
}

TEST_CASE("benchmark: eight tracks of instrument, tape, and effects") {
    struct Case {
        const char* name;
        const char* machine;
        float rate;
    };
    const Case cases[3] = {
        {"clean machine, rate 1 (copy)", "nami.clean", 1.f},
        {"clean machine, rate 0.9 (interpolating)", "nami.clean", 0.9f},
        {"pocket machine, rate 1 (wobble, loss, hiss)", "nami.pocket", 1.f},
    };
    const int seconds = 20;
    const int64_t frames = (int64_t)seconds * kSampleRate;
    for (const Case& c : cases) {
        TakeStore takes;
        Project p = emptyProject();
        arrangementOf(p).machine = c.machine;
        const TakeId tone = sineTake(takes, 330.0, frames + kSampleRate, 0.3f);
        for (int t = 0; t < kTracks; ++t) {
            giveSine(p, t);
            p.sounds[(size_t)t].instrument.params[0] = 0.2f;
            giveGain(p.sounds[(size_t)t].fx[0]);
            Clip& clip = addClip(p, t, 0, (int64_t)(seconds + 1) * 2 * kPPQ);
            for (int beat = 0; beat < (seconds + 1) * 2; ++beat)      // a three-note chord on every beat
                for (int v = 0; v < 3; ++v) clip.notes.push_back(note(beat * kPPQ, kPPQ - 20, 40 + t * 3 + v * 4));
            addRegion(p, t, tone, 0, frames + kSampleRate, 0, 0.2f);
            p.strips[(size_t)t].pan = (float)t / 7.f;
            p.strips[(size_t)t].send[0] = 0.3f;
        }
        giveGain(p.master.sendFx[0]);
        giveGain(p.master.fx);

        AudioEngine e(fakeRegistry());
        e.setSnapshot(makeSnapshot(p, takes));
        e.setTapeRate(c.rate);
        e.play();
        std::vector<float> buf((size_t)512 * 2);
        float peak = 0.f;
        const auto began = std::chrono::steady_clock::now();
        for (int64_t done = 0; done < frames; done += 512) {
            AudioThreadScope audio;
            e.render(buf.data(), 512, nullptr);
            peak = std::max(peak, std::fabs(buf[0]));
        }
        const std::chrono::duration<double> took = std::chrono::steady_clock::now() - began;
        LiveView live;
        e.readLive(live);
        const double percent = 100.0 * took.count() / seconds;
        std::printf("[benchmark] %-44s %d s of audio in %.3f s = %.2f%% of real time (engine load %.2f%%, worst callback %.2f%%)\n",
                    c.name, seconds, took.count(), percent, 100.0 * live.load, 100.0 * live.loadWorst);
        std::fflush(stdout);
        CHECK(peak > 0.05f);
        CHECK(percent < 100.0);
    }
}
