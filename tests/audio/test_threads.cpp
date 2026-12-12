// SPDX-License-Identifier: GPL-3.0-or-later
// Several render threads (audio/render_pool.h): the output is the same bit for bit for every
// number of threads and every way the callbacks cut the stream, on a dense tape of the real
// instruments and effects; print and mixdown agree with it; no render thread allocates; a light
// tape leaves the extra threads asleep; and the engine's counts of late callbacks add up.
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
#include "audio/heavy_tape.h"
#include "core/cpu_list.h"
#include "core/stream_clock.h"
#include "fakes.h"

using namespace nr;
using namespace nrtest;

namespace {

const ModuleRegistry& realRegistry() {
    static ModuleRegistry* r = nullptr;
    if (!r) {
        r = new ModuleRegistry;
        registerBuiltinModules(*r);
    }
    return *r;
}

struct Heavy {
    TakeStore takes;
    Project p;
    explicit Heavy(const char* machine = "nami.clean") : p(makeHeavyTape(realRegistry(), takes, machine)) {}
};

// Renders `frames` frames in callbacks of the given sizes, taken in turn.
void renderInto(AudioEngine& e, std::vector<float>& out, int64_t frames, const std::vector<int>& sizes, size_t& turn) {
    const size_t at = out.size();
    out.resize(at + (size_t)frames * 2);
    int64_t done = 0;
    while (done < frames) {
        const int n = (int)std::min<int64_t>(sizes[turn++ % sizes.size()], frames - done);
        AudioThreadScope audio;
        e.render(out.data() + at + (size_t)done * 2, n, nullptr);
        done += n;
    }
}

// A fixed performance on the heavy tape: the tape playing, live chords, an arpeggio, knobs,
// a jump, a change of speed. Every command lands at a multiple of 12000 frames.
std::vector<float> perform(const Heavy& h, int threads, const std::vector<int>& sizes, PoolStats* stats = nullptr,
                           const PoolTuning* tuning = nullptr) {
    std::vector<float> out;
    AudioEngine e(realRegistry());
    if (tuning) e.setPoolTuning(*tuning);
    REQUIRE(e.setThreads(threads, ThreadUse::Always) == threads);
    e.setSnapshot(makeSnapshot(h.p, h.takes));
    e.locate(0);
    e.play();
    size_t turn = 0;
    const int64_t part = 12000;
    const int chord[7] = {45, 52, 55, 60, 64, 67, 71};

    renderInto(e, out, 2 * part, sizes, turn);
    for (int n : chord) e.noteOn(1, n, 0.8f);
    e.setParam(0, kSlotFx2, 0, 0.8f);
    renderInto(e, out, 2 * part, sizes, turn);
    PerformSettings arp;
    arp.arp = ArpMode::UpDown;
    arp.arpOctaves = 2;
    e.setPerform(2, arp);
    e.performNotes(2, chord, 7, 0.7f, true);
    Strip s = h.p.strips[3];
    s.send[0] = 0.9f;
    s.pan = 0.2f;
    e.setStrip(3, s);
    renderInto(e, out, 2 * part, sizes, turn);
    for (int n : chord) e.noteOff(1, n);
    e.locate(4 * ticksToFrames(kPPQ * 4, kHeavyTapeBpm) - 3000);   // into the printed audio on track 5
    e.setTapeRate(0.93f);
    renderInto(e, out, 2 * part, sizes, turn);
    e.setTapeRate(1.f);
    e.setMasterLevel(0.7f);
    e.performNotes(2, nullptr, 0, 0.f, false);
    renderInto(e, out, part, sizes, turn);
    e.stop();
    renderInto(e, out, part, sizes, turn);   // tails
    if (stats) e.readPoolStats(*stats);
    return out;
}

bool same(const std::vector<float>& a, const std::vector<float>& b) {
    return a.size() == b.size() && std::memcmp(a.data(), b.data(), a.size() * sizeof(float)) == 0;
}

#if defined(__SANITIZE_THREAD__) || defined(__SANITIZE_ADDRESS__)
const bool kSanitized = true;
#else
const bool kSanitized = false;
#endif

}  // namespace

TEST_CASE("threads: the heavy tape renders the same bit for bit on any number of threads, at any callback size") {
    for (const char* machine : {"nami.clean", "nami.worn"}) {
        CAPTURE(machine);
        const Heavy h(machine);
        const std::vector<float> base = perform(h, 1, {64});
        REQUIRE(base.size() == (size_t)10 * 12000 * 2);
        float peak = 0.f;
        for (float v : base) {
            REQUIRE(std::isfinite(v));
            peak = std::max(peak, std::fabs(v));
        }
        CHECK(peak > 0.1f);

        const std::vector<std::vector<int>> shapes = {{64}, {256}, {1, 37, 64, 255, 480, 1024, 3}};
        for (int threads : {1, 2, 3, 4, 8}) {
            for (const std::vector<int>& sizes : shapes) {
                if (threads == 1 && sizes.size() == 1 && sizes[0] == 64) continue;
                CAPTURE(threads);
                CAPTURE(sizes[0]);
                PoolStats stats;
                const std::vector<float> other = perform(h, threads, sizes, &stats);
                CHECK(same(other, base));
                if (threads > 1) {
                    // The tracks really were put on the board, and every thread was fit for them.
                    CHECK(stats.threads == threads);
                    CHECK(stats.fit == threads);
                    CHECK(stats.sharedBlocks > 1000);
                }
            }
        }
    }
}

TEST_CASE("threads: workers take a real share of the tracks") {
    if (std::thread::hardware_concurrency() < 2) return;   // one core: the audio thread does it all
    const Heavy h;
    PoolStats stats;
    perform(h, 3, {256}, &stats);
    uint64_t byWorkers = 0;
    for (int i = 1; i < PoolStats::kMaxThreads; ++i) byWorkers += stats.tracks[i];
    MESSAGE("tracks rendered: audio thread " << stats.tracks[0] << ", workers " << byWorkers << "; woken " << stats.wakes
            << " times, at work after " << (stats.wakes ? (double)stats.wakeNsSum / (double)stats.wakes * 1e-3 : 0.0)
            << " us on average");
    CHECK(stats.wakes > 0);
    CHECK(byWorkers > 0);
}

TEST_CASE("threads: a mixdown is exactly what the engine plays on several threads") {
    const Heavy h("nami.pocket");
    const int64_t from = 24000, frames = 96000;
    AudioEngine e(realRegistry());
    e.setThreads(4, ThreadUse::Always);
    e.setSnapshot(makeSnapshot(h.p, h.takes));
    e.locate(from);
    e.play();
    const std::vector<float> realtime = runEngine(e, frames, 256);
    std::vector<float> offline;
    renderMix(h.p, h.takes, realRegistry(), from, from + frames, offline);
    CHECK(same(offline, realtime));
}

TEST_CASE("threads: the thread count can change while the tape plays, with the same output") {
    const Heavy h;
    auto run = [&](bool change) {
        AudioEngine e(realRegistry());
        e.setSnapshot(makeSnapshot(h.p, h.takes));
        e.play();
        std::vector<float> out;
        size_t turn = 0;
        const int counts[6] = {1, 4, 2, 8, 1, 3};
        for (int i = 0; i < 6; ++i) {
            if (change) e.setThreads(counts[i], i % 2 ? ThreadUse::Always : ThreadUse::Auto);
            renderInto(e, out, 9600, {256}, turn);
        }
        return out;
    };
    CHECK(same(run(true), run(false)));
}

TEST_CASE("threads: no render thread allocates or frees") {
    const Heavy h;
    AudioEngine e(realRegistry());
    e.setThreads(4, ThreadUse::Always);
    e.setSnapshot(makeSnapshot(h.p, h.takes));
    e.play();
    std::vector<float> out((size_t)2 * 256);
    for (int i = 0; i < 40; ++i) e.render(out.data(), 256, nullptr);   // everything is up and warm

    const long allocs = gAudioAllocs.load(), frees = gAudioFrees.load();
    gWatchEveryThread.store(true);
    const int chord[7] = {45, 52, 55, 60, 64, 67, 71};
    for (int i = 0; i < 400; ++i) {
        if (i == 50) for (int n : chord) e.noteOn(0, n, 0.9f);
        if (i == 120) e.locate(30000);
        if (i == 200) for (int n : chord) e.noteOff(0, n);
        if (i == 300) e.stop();
        e.render(out.data(), 256, nullptr);
    }
    gWatchEveryThread.store(false);
    CHECK(gAudioAllocs.load() == allocs);
    CHECK(gAudioFrees.load() == frees);
    PoolStats stats;
    e.readPoolStats(stats);
    CHECK(stats.sharedBlocks > 0);
}

TEST_CASE("threads: with Auto use a light tape never wakes the workers") {
    // Four sine tracks cost next to nothing: the audio thread keeps them to itself.
    Project p = emptyProject();
    for (int t = 0; t < 4; ++t) {
        giveSine(p, t);
        Clip& c = addClip(p, t, 0, 7680);
        for (int i = 0; i < 16; ++i) c.notes.push_back(note(i * 480, 400, 50 + 3 * t + i % 5));
    }
    TakeStore takes;
    AudioEngine e(fakeRegistry());
    CHECK(e.setThreads(3) == 3);
    e.setSnapshot(makeSnapshot(p, takes));
    e.play();
    const std::vector<float> out = runEngine(e, 48000, 256);
    CHECK(peakOf(out, 0, 48000) > 0.05f);
    PoolStats stats;
    e.readPoolStats(stats);
    CHECK(stats.threads == 3);
    // (A busy machine can hold a block up for long enough to look like load once in a while,
    // which brings the workers in for a moment: allow a little of that.)
    if (!kSanitized) CHECK(stats.sharedBlocks < 750 / 2);
    LiveView live;
    e.readLive(live);
    CHECK(live.threads == 3);
}

TEST_CASE("threads: the live view counts callbacks, the late ones, and the time while sounding") {
    // An instrument that takes its time: every block sleeps, so every callback is late.
    class Slow : public Instrument {
    public:
        static Instrument* make() { return new Slow; }
        static const ModuleInfo* moduleInfo() {
            static const PageInfo pages[] = {
                {"slow", {param("level", "level", 0.5f), kNoParam, kNoParam, kNoParam}, {kNoParam, kNoParam, kNoParam, kNoParam}}};
            static const ModuleInfo info = {"test.slow", "Slow", ModuleKind::Synth, 1, pages, "takes its time", nullptr};
            return &info;
        }
        const ModuleInfo& info() const override { return *moduleInfo(); }
        void prepare(double) override {}
        void reset() override {}
        void setParam(int, float) override {}
        void noteOn(int, float) override { on_ = true; }
        void noteOff(int) override { on_ = false; }
        void allNotesOff() override { on_ = false; }
        void render(float* l, float* r, int frames, const HostClock&) override {
            if (on_) std::this_thread::sleep_for(std::chrono::microseconds(1500));   // a 64-frame block lasts 1333
            for (int i = 0; i < frames; ++i) l[i] = r[i] = on_ ? 0.25f : 0.f;
        }

    private:
        bool on_ = false;
    };
    ModuleRegistry reg;
    reg.addInstrument(Slow::moduleInfo(), &Slow::make);
    Project p = emptyProject();
    p.sounds[0].instrument.id = "test.slow";
    defaultParams(*Slow::moduleInfo(), p.sounds[0].instrument.params.data());
    TakeStore takes;
    AudioEngine e(reg);
    e.setSnapshot(makeSnapshot(p, takes));

    // Silence, stopped: callbacks are counted, none late, nothing sounding.
    runEngine(e, 256 * 20, 256);
    LiveView live;
    e.readLive(live);
    CHECK(live.callbacks == 20);
    CHECK(live.callbacksLate == 0);
    CHECK(live.soundingSeconds == 0.0);
    CHECK(live.threads == 1);
    CHECK(live.threadsNow == 1);

    // A held note: every callback now takes longer than its frames last.
    e.noteOn(0, 60, 1.f);
    runEngine(e, 256 * 10, 256);
    e.readLive(live);
    CHECK(live.callbacks == 30);
    CHECK(live.callbacksLate == 10);
    CHECK(live.callbacksOver80 == 10);
    CHECK(live.soundingSeconds == doctest::Approx(10.0 * 256.0 / kSampleRate));
    CHECK(live.soundingRenderSeconds > live.soundingSeconds);
    CHECK(live.loadWorst > 1.f);

    // Let go: the counts stand still again.
    e.noteOff(0, 60);
    runEngine(e, 256 * 10, 256);
    e.readLive(live);
    CHECK(live.callbacks == 40);
    CHECK(live.callbacksLate == 10);
    CHECK(live.soundingSeconds == doctest::Approx(10.0 * 256.0 / kSampleRate));
}

TEST_CASE("threads: the render threads keep going while the control thread does everything at once") {
    const int sines = FakeSine::alive.load();
    {
        const Heavy h;
        Project p = h.p;
        AudioEngine e(realRegistry());
        e.setThreads(3, ThreadUse::Always);
        e.setSnapshot(makeSnapshot(p, h.takes));
        e.play();

        std::atomic<bool> quit{false}, bad{false};
        std::atomic<long> rendered{0};
        std::thread audio([&] {
            float buf[2 * 512];
            const int sizes[5] = {256, 64, 512, 100, 37};
            int turn = 0;
            while (!quit.load()) {
                const int n = sizes[turn++ % 5];
                e.render(buf, n, nullptr);
                for (int i = 0; i < 2 * n; ++i)
                    if (!std::isfinite(buf[i]) || std::fabs(buf[i]) > 4.f) bad.store(true);
                rendered.fetch_add(n);
            }
        });

        const char* instruments[3] = {"nami.tide", "nami.halyard", "nami.shingle"};
        const char* effects[4] = {"nami.grotto", "", "nami.cove", "nami.swell"};
        LiveView live;
        PoolStats stats;
        for (int i = 0; i < 120; ++i) {
            const int t = i % 8;
            // Another instrument or effect on a track: new instances arrive while the workers render.
            if (i % 3 == 0) {
                const ModuleInfo* info = realRegistry().find(instruments[(i / 3) % 3]);
                p.sounds[(size_t)t].instrument.id = info->id;
                defaultParams(*info, p.sounds[(size_t)t].instrument.params.data());
            }
            if (i % 4 == 1) {
                ModuleState& fx = p.sounds[(size_t)t].fx[(size_t)(i % 2)];
                fx = ModuleState();
                if (const ModuleInfo* info = realRegistry().find(effects[(i / 4) % 4])) {
                    fx.id = info->id;
                    defaultParams(*info, fx.params.data());
                }
            }
            p.strips[(size_t)t].level = 0.3f + 0.004f * (float)i;
            p.strips[(size_t)t].send[i % 2] = 0.01f * (float)(i % 60);
            e.setSnapshot(makeSnapshot(p, h.takes));
            e.noteOn(t, 48 + i % 30, 0.6f);
            e.setParam(t, i % 3, i % 8, 0.2f + 0.005f * (float)i);
            if (i % 10 == 5) e.locate((int64_t)i * 3000);
            if (i % 25 == 12) e.setTapeRate(i % 50 == 12 ? 0.8f : 1.f);
            if (i % 40 == 39) e.panic();
            if (i % 40 == 0) e.play();
            if (i % 15 == 7) e.setThreads(1 + (i / 15) % 4, i % 30 == 7 ? ThreadUse::Auto : ThreadUse::Always);
            e.readLive(live);
            e.readPoolStats(stats);
            EngineEvent ev;
            while (e.pollEvent(ev)) {}
            e.collectGarbage();
            const long seen = rendered.load();
            std::this_thread::sleep_for(std::chrono::microseconds(500));
            while (rendered.load() < seen + 4 * kBlock) std::this_thread::yield();
            e.noteOff(t, 48 + i % 30);
        }
        const long mark = rendered.load();
        while (rendered.load() < mark + 4096) std::this_thread::yield();
        quit.store(true);
        audio.join();
        e.collectGarbage();
        CHECK_FALSE(bad.load());
        CHECK(e.droppedMessages() == 0);
        e.readPoolStats(stats);
        CHECK(stats.sharedBlocks > 0);
    }
    CHECK(FakeSine::alive.load() == sines);
}

TEST_CASE("threads: taking turns with the system (short stretches, sleeping workers, kept processors) changes no sample") {
    const Heavy h;
    const std::vector<float> base = perform(h, 1, {64});
    // As the Brick Pro runs them, and with stretches so short that every thread must sleep
    // inside a block.
    PoolTuning device = PoolTuning::neighbourly(0);
    PoolTuning tight = PoolTuning::neighbourly(0);
    tight.stretchNs = 60000;
    tight.easeNs = 20000;
    tight.spinNs = 0;
    tight.breathNs = 10000;
    PoolTuning kept = PoolTuning::neighbourly(1);   // every thread on processor 0: they can only take turns
    int n = 0;
    for (const PoolTuning* tuning : {&device, &tight, &kept}) {
        CAPTURE(n++);
        for (int threads : {1, 3, 4}) {
            CAPTURE(threads);
            PoolStats stats;
            const std::vector<float> other = perform(h, threads, {256}, &stats, tuning);
            CHECK(same(other, base));
            if (tuning == &tight) {
                // The limit was really in force: short sleeps were taken.
                uint64_t breaths = 0;
                for (int i = 0; i < PoolStats::kMaxThreads; ++i) breaths += stats.breaths[i];
                CHECK(breaths > 100);
            }
        }
    }
}

TEST_CASE("threads: a list of processors reads and writes") {
    uint64_t m = 99;
    CHECK(parseCpuList("any", m));
    CHECK(m == 0);
    CHECK(parseCpuList("1-3", m));
    CHECK(m == 0xe);
    CHECK(parseCpuList("0,2-3,5", m));
    CHECK(m == 0x2d);
    CHECK(cpuListText(0x2d) == "0,2-3,5");
    CHECK(cpuListText(0xe) == "1-3");
    CHECK(cpuListText(0) == "any");
    CHECK_FALSE(parseCpuList("", m));
    CHECK_FALSE(parseCpuList("3-1", m));
    CHECK_FALSE(parseCpuList("1,,2", m));
    CHECK_FALSE(parseCpuList("x", m));
    CHECK_FALSE(parseCpuList("64", m));
    // On a machine of four or more, the render threads' processors leave out number 0.
    const uint64_t away = RenderPool::cpusAwayFromInterrupts(3);
    if (std::thread::hardware_concurrency() >= 4) {
        CHECK((away & 1) == 0);
        CHECK(away != 0);
    }
}

TEST_CASE("a stream's clock: the highest of the late readings places it; a restart voids it") {
    // A stream whose frame f is at the converter at t = (f - 1000) / 48000. The card reports
    // in steps of 32 and the thread reads the clock up to 3 ms after asking.
    StreamClock c;
    CHECK_FALSE(c.known());
    uint32_t noise = 7;
    for (int i = 0; i < 60; ++i) {
        const double t = 5.0 + i * 0.00533;
        const double frames = 1000.0 + t * 48000.0;
        noise = noise * 1664525u + 1013904223u;
        const double held = (noise >> 8) % 144;               // frames gone by between the asking and the clock
        const double stepped = std::floor(frames / 32.0) * 32.0;
        c.add(stepped, t + held / 48000.0, 48000.0);
        if (i == 6) CHECK_FALSE(c.known());
    }
    REQUIRE(c.known());
    // Never too high, and within a step and the least hold-up of the truth.
    CHECK(c.framesAtZero() <= 1000.0);
    CHECK(c.framesAtZero() > 1000.0 - 48.0);
    CHECK(c.restarts() == 0);
    c.reset();
    CHECK_FALSE(c.known());
    CHECK(c.restarts() == 1);
}

TEST_CASE("the tap: a block for every engine block while the tape plays, placed on the tape and in the output") {
    const Heavy h;
    AudioEngine e(realRegistry());
    e.setThreads(3, ThreadUse::Always);
    e.setSnapshot(makeSnapshot(h.p, h.takes));
    std::vector<float> out((size_t)2 * 1024);
    for (int i = 0; i < 8; ++i) e.render(out.data(), 256, nullptr);   // stopped: nothing is handed out
    TapBlock tb;
    const uint32_t id = e.setTap(1);
    e.render(out.data(), 256, nullptr);
    CHECK_FALSE(e.pollTap(tb));

    e.locate(4800);
    e.play();
    e.noteOn(1, 57, 0.8f);   // something for the tapped track to play
    // Odd callback sizes; the audio thread must not allocate for any of it.
    const long allocs = gAudioAllocs.load(), frees = gAudioFrees.load();
    gWatchEveryThread.store(true);
    const int sizes[5] = {256, 37, 1024, 64, 480};
    for (int i = 0; i < 60; ++i) e.render(out.data(), sizes[i % 5], nullptr);
    gWatchEveryThread.store(false);
    CHECK(gAudioAllocs.load() == allocs);
    CHECK(gAudioFrees.load() == frees);

    int blocks = 0;
    int64_t outFrame = 0;
    double pos = 0.0;
    bool heard = false;
    while (e.pollTap(tb)) {
        CHECK(tb.tap == id);
        CHECK(tb.seq == (uint32_t)blocks);
        REQUIRE(tb.tape.nseg == 1);
        CHECK(tb.tape.rate == 1.0);
        CHECK(tb.tape.first[0] + tb.tape.count[0] == kBlock);
        if (blocks == 0) {
            CHECK(tb.tape.start[0] == 4800.0);   // from where the tape was put
        } else {
            CHECK(tb.outFrame == outFrame + kBlock);
            CHECK(tb.tape.start[0] == pos);
        }
        outFrame = tb.outFrame;
        pos = tb.tape.start[0] + tb.tape.count[0];
        if (tb.hasAudio)
            for (int i = 0; i < kBlock; ++i) heard = heard || std::fabs(tb.l[i]) > 0.001f;
        ++blocks;
    }
    CHECK(blocks > 300);
    CHECK(heard);   // the note on the tapped track

    // A new tap starts its count again and carries its own number; off, nothing more comes.
    const uint32_t id2 = e.setTap(AudioEngine::kTapTiming);
    CHECK(id2 != id);
    for (int i = 0; i < 4; ++i) e.render(out.data(), 256, nullptr);
    REQUIRE(e.pollTap(tb));
    CHECK(tb.tap == id2);
    CHECK(tb.seq == 0);
    CHECK_FALSE(tb.hasAudio);
    while (e.pollTap(tb)) {}
    e.setTap(AudioEngine::kTapOff);
    for (int i = 0; i < 4; ++i) e.render(out.data(), 256, nullptr);
    CHECK_FALSE(e.pollTap(tb));

    // Nobody reading: the queue fills, the engine carries on, and the count shows what was lost.
    const uint32_t id3 = e.setTap(1);
    const int64_t fill = (int64_t)(AudioEngine::tapQueueSeconds() * kSampleRate) + 48000;
    for (int64_t done = 0; done < fill; done += 1024) e.render(out.data(), 1024, nullptr);
    uint32_t got = 0, last = 0;
    while (e.pollTap(tb)) {
        if (tb.tap != id3) continue;
        ++got;
        last = tb.seq;
    }
    CHECK(got > 3000);
    CHECK(last + 1 == got);            // the first blocks are the ones kept, in order
    for (int i = 0; i < 4; ++i) e.render(out.data(), 256, nullptr);
    REQUIRE(e.pollTap(tb));
    CHECK(tb.seq > last + 1);          // and the gap is in the count
}
