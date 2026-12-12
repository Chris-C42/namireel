// SPDX-License-Identifier: GPL-3.0-or-later
// The building blocks: machines and their stages, the limiter, the queue, and snapshots.
#include <cmath>
#include <cstring>
#include <thread>
#include <vector>

#include "doctest.h"

#include "audio/limiter.h"
#include "audio/machine.h"
#include "audio/snapshot.h"
#include "audio/spsc.h"
#include "fakes.h"

using namespace nr;
using namespace nrtest;

TEST_CASE("machines: the list has a clean machine and a cassette") {
    REQUIRE(machineCount() >= 2);
    CHECK(std::strcmp(machineAt(0).id, "nami.clean") == 0);
    const MachineSpec* clean = findMachine("nami.clean");
    const MachineSpec* pocket = findMachine("nami.pocket");
    REQUIRE(clean);
    REQUIRE(pocket);
    CHECK(findMachine("nami.nowhere") == nullptr);
    CHECK(findMachine(nullptr) == nullptr);
    CHECK(&machineAt(-3) == &machineAt(0));
    CHECK(&machineAt(99) == &machineAt(machineCount() - 1));
    for (int i = 0; i < machineCount(); ++i) {
        const MachineSpec& m = machineAt(i);
        CHECK(findMachine(m.id) == &m);
        CHECK(std::strlen(m.name) > 0);
        CHECK(std::strlen(m.blurb) > 0);
    }
    CHECK(clean->recDrive == 0.f);
    CHECK(clean->wowDepth == 0.f);
    CHECK(clean->hissLevel == 0.f);
    CHECK(pocket->recDrive > 0.f);
    CHECK(pocket->recHighCutHz == doctest::Approx(12000.f));
    CHECK(pocket->wowDepth > 0.f);
    CHECK(pocket->flutterDepth > 0.f);
    CHECK(pocket->hissLevel > 0.f);
}

TEST_CASE("machines: the clean machine's stages do nothing at all") {
    const MachineSpec& clean = *findMachine("nami.clean");
    TapeRecordStage rec;
    rec.configure(clean);
    TapePlaybackStage play;
    play.configure(clean);
    TapeHiss hiss;
    hiss.configure(clean);
    TapeWobble wobble;
    wobble.configure(clean);
    CHECK_FALSE(rec.active());
    CHECK_FALSE(play.active());
    CHECK_FALSE(hiss.active());
    CHECK_FALSE(wobble.active());

    float l[256], r[256], wantL[256], wantR[256];
    for (int i = 0; i < 256; ++i) {
        wantL[i] = l[i] = 0.9f * std::sin(0.31f * (float)i);
        wantR[i] = r[i] = 0.7f * std::cos(0.17f * (float)i);
    }
    rec.process(l, r, 256);
    play.process(l, r, 256);
    hiss.process(l, r, 256, 1.f, 1.f);
    CHECK(std::memcmp(l, wantL, sizeof l) == 0);
    CHECK(std::memcmp(r, wantR, sizeof r) == 0);
    for (int i = 0; i < 1000; ++i) {
        CHECK(wobble.next() == 0.f);
        CHECK(wobble.gain() == 1.f);
    }
}

TEST_CASE("machines: cassette wobble is bounded, moving, and repeatable") {
    const MachineSpec& pocket = *findMachine("nami.pocket");
    const float bound = pocket.wowDepth + pocket.flutterDepth + pocket.drift + 1e-6f;
    TapeWobble a, b, c;
    a.configure(pocket);
    b.configure(pocket);
    c.configure(pocket);
    a.reset(7);
    b.reset(7);
    c.reset(8);
    float lo = 1.f, hi = -1.f, minGain = 1.f;
    bool same = true, differs = false;
    double sum = 0.0;
    const int blocks = 750 * 60;   // a minute of tape
    for (int i = 0; i < blocks; ++i) {
        const float va = a.next(), vb = b.next(), vc = c.next();
        if (va != vb) same = false;
        if (va != vc) differs = true;
        lo = std::min(lo, va);
        hi = std::max(hi, va);
        sum += va;
        minGain = std::min(minGain, a.gain());
        CHECK(a.gain() <= 1.f);
    }
    CHECK(same);
    CHECK(differs);
    CHECK(hi <= bound);
    CHECK(lo >= -bound);
    CHECK(hi > 0.5f * pocket.wowDepth);
    CHECK(lo < -0.5f * pocket.wowDepth);
    CHECK(std::fabs(sum / blocks) < 0.001);       // no steady speed error
    CHECK(minGain >= 1.f - pocket.dropouts - 1e-6f);
    CHECK(minGain < 1.f);                         // a minute holds at least one dropout
}

TEST_CASE("machines: the cassette record stage rounds off peaks and removes the top octave") {
    const MachineSpec& pocket = *findMachine("nami.pocket");
    TapeRecordStage rec;
    rec.configure(pocket);
    REQUIRE(rec.active());

    auto gainAt = [&](double hz, float amp) {
        rec.reset();
        const int n = 24000;
        std::vector<float> l((size_t)n), r((size_t)n);
        for (int i = 0; i < n; ++i) l[(size_t)i] = r[(size_t)i] = amp * (float)std::sin(6.283185307179586 * hz * i / kSampleRate);
        rec.process(l.data(), r.data(), n);
        float pk = 0.f;
        for (int i = n / 2; i < n; ++i) pk = std::max(pk, std::fabs(l[(size_t)i]));
        return pk / amp;
    };
    CHECK(gainAt(1000.0, 0.01f) == doctest::Approx(1.0).epsilon(0.03));   // quiet mid-range passes as it is
    CHECK(gainAt(1000.0, 1.0f) < 0.8f);                                    // loud peaks are squeezed
    CHECK(gainAt(1000.0, 1.0f) > 0.4f);
    CHECK(gainAt(20000.0, 0.01f) < 0.25f);                                 // well above 12 kHz: mostly gone
    CHECK(gainAt(12000.0, 0.01f) == doctest::Approx(0.707).epsilon(0.08)); // the corner
    CHECK(gainAt(5.0, 0.01f) < 0.2f);                                      // rumble is cut

    // Never out of range, whatever goes in.
    rec.reset();
    float l[512], r[512];
    for (int i = 0; i < 512; ++i) l[i] = r[i] = (i % 7 < 3) ? 4.f : -4.f;
    rec.process(l, r, 512);
    for (int i = 0; i < 512; ++i) CHECK(std::fabs(l[i]) < 1.5f);
}

TEST_CASE("machines: bit depth and sample-rate reduction are available to machines that want them") {
    MachineSpec crunchy = *findMachine("nami.clean");
    crunchy.recBits = 4;
    crunchy.recSampleRate = 6000.f;
    TapeRecordStage rec;
    rec.configure(crunchy);
    REQUIRE(rec.active());
    float l[480], r[480];
    for (int i = 0; i < 480; ++i) l[i] = r[i] = 0.9f * std::sin(0.02f * (float)i);
    rec.process(l, r, 480);
    int changes = 0;
    for (int i = 0; i < 480; ++i) {
        const float steps = l[i] * 8.f;
        CHECK(std::fabs(steps - std::round(steps)) < 1e-4f);   // 4 bits: 8 steps each way
        if (i > 0 && l[i] != l[i - 1]) ++changes;
    }
    CHECK(changes <= 60);   // held for 8 frames at a time
}

TEST_CASE("machines: playback loss dulls the top and hiss is quiet and repeatable") {
    const MachineSpec& pocket = *findMachine("nami.pocket");
    TapePlaybackStage play;
    play.configure(pocket);
    REQUIRE(play.active());
    auto gainAt = [&](double hz) {
        play.reset();
        float pk = 0.f;
        float l[64], r[64];
        for (int b = 0; b < 100; ++b) {
            for (int i = 0; i < 64; ++i) l[i] = r[i] = (float)std::sin(6.283185307179586 * hz * (b * 64 + i) / kSampleRate);
            play.process(l, r, 64);
            if (b > 50)
                for (int i = 0; i < 64; ++i) pk = std::max(pk, std::fabs(l[i]));
        }
        return pk;
    };
    CHECK(gainAt(500.0) > 0.98f);
    CHECK(gainAt(18000.0) < 0.9f);
    CHECK(gainAt(18000.0) < gainAt(6000.0));

    TapeHiss a, b;
    a.configure(pocket);
    b.configure(pocket);
    a.reset(3);
    b.reset(3);
    std::vector<float> l((size_t)48000, 0.f), r((size_t)48000, 0.f), l2((size_t)48000, 0.f), r2((size_t)48000, 0.f);
    for (int i = 0; i < 48000; i += 64) {
        a.process(l.data() + i, r.data() + i, 64, 1.f, 1.f);
        b.process(l2.data() + i, r2.data() + i, 64, 1.f, 1.f);
    }
    CHECK(l == l2);
    CHECK(r == r2);
    CHECK(l != r);   // the two channels are not the same noise
    double sq = 0.0;
    float pk = 0.f;
    for (float v : l) {
        sq += (double)v * v;
        pk = std::max(pk, std::fabs(v));
    }
    const double rms = std::sqrt(sq / 48000.0);
    CHECK(rms == doctest::Approx(pocket.hissLevel).epsilon(0.15));
    CHECK(pk < 0.01f);
}

TEST_CASE("limiter: untouched below the threshold, bounded above it") {
    SoftLimiter lim;
    float l[512], r[512], wantL[512], wantR[512];
    for (int i = 0; i < 512; ++i) {
        wantL[i] = l[i] = 0.7f * std::sin(0.05f * (float)i);
        wantR[i] = r[i] = 0.69f * std::cos(0.03f * (float)i);
    }
    lim.process(l, r, 512);
    CHECK(std::memcmp(l, wantL, sizeof l) == 0);
    CHECK(std::memcmp(r, wantR, sizeof r) == 0);
    CHECK(lim.gain() == 1.f);

    float pk = 0.f;
    for (int b = 0; b < 200; ++b) {
        for (int i = 0; i < 512; ++i) {
            l[i] = 6.f * std::sin(0.05f * (float)(b * 512 + i));
            r[i] = 0.5f * l[i];
        }
        lim.process(l, r, 512);
        for (int i = 0; i < 512; ++i) {
            pk = std::max(pk, std::fabs(l[i]));
            CHECK(r[i] == doctest::Approx(0.5f * l[i]).epsilon(1e-4));   // both channels get one gain
        }
    }
    CHECK(pk < 1.f);
    CHECK(pk > kLimiterThreshold);
    CHECK(lim.gain() < 1.f);
}

TEST_CASE("queue: keeps order, reports full and empty, and survives two threads") {
    SpscQueue<int> q(8);
    CHECK(q.capacity() == 8);
    CHECK(q.front() == nullptr);
    int v = 0;
    CHECK_FALSE(q.pop(v));
    for (int i = 0; i < 8; ++i) CHECK(q.push(i));
    CHECK(q.full());
    CHECK_FALSE(q.push(99));
    for (int i = 0; i < 8; ++i) {
        REQUIRE(q.pop(v));
        CHECK(v == i);
    }
    CHECK_FALSE(q.pop(v));
    CHECK(SpscQueue<int>(100).capacity() == 128);

    SpscQueue<int> busy(64);
    const int total = 200000;
    std::thread writer([&] {
        for (int i = 0; i < total;) {
            if (busy.push(i)) ++i;
            else std::this_thread::yield();
        }
    });
    int next = 0;
    bool ordered = true;
    while (next < total) {
        int got = 0;
        if (busy.pop(got)) {
            if (got != next) ordered = false;
            ++next;
        } else {
            std::this_thread::yield();
        }
    }
    writer.join();
    CHECK(ordered);
    CHECK(busy.front() == nullptr);
}

TEST_CASE("snapshot: carries tempo, loop, machine, sounds, strips, and resolved takes") {
    TakeStore takes;
    const TakeId take = noiseTake(takes, 10000);
    Project p = emptyProject();
    Arrangement& a = arrangementOf(p);
    a.bpm = 90.0;
    a.sigNum = 3;
    a.swing = 0.4f;
    a.machine = "nami.pocket";
    a.loop = true;
    a.loopIn = 960;
    a.loopOut = 4800;
    giveSine(p, 2);
    giveGain(p.sounds[2].fx[1], 0.25f);
    giveGain(p.master.sendFx[0]);
    p.sounds[2].instrument.params[0] = 7.f;        // out of range: must be clamped
    p.strips[5].level = 0.3f;
    p.strips[5].mute = true;
    p.master.level = 0.6f;
    addClip(p, 2, 0, 3840).notes.push_back(note(0, 240));
    addRegion(p, 4, take, 5000, 4000, 1000);
    addRegion(p, 4, 999, 20000, 4000);             // a take that does not exist
    addRegion(p, 4, take, 30000, 0);               // nothing to play

    const SnapshotPtr s = makeSnapshot(p, takes);
    REQUIRE(s.get() != nullptr);
    CHECK(s->arrangement.get() == p.arrangement.get());
    CHECK(s->bpm == 90.0);
    CHECK(s->framesPerTick == doctest::Approx(framesPerTick(90.0)));
    CHECK(s->sigNum == 3);
    CHECK(s->swing == doctest::Approx(0.4f));
    CHECK(s->loop);
    CHECK(s->loopValid);
    CHECK(s->loopInFrame == ticksToFrames(960, 90.0));
    CHECK(s->loopOutFrame == ticksToFrames(4800, 90.0));
    CHECK(std::strcmp(s->machine.id, "nami.pocket") == 0);
    CHECK(s->tracks[2].instrument.id == "test.sine");
    CHECK(s->tracks[2].instrument.params[0] == 1.f);
    CHECK(s->tracks[2].fx[1].id == "test.gain");
    CHECK(s->tracks[2].fx[1].params[0] == 0.25f);
    CHECK(s->tracks[2].fx[0].id.empty());
    CHECK(s->master.sendFx[0].id == "test.gain");
    CHECK(s->master.level == doctest::Approx(0.6f));
    CHECK(s->tracks[5].strip.level == doctest::Approx(0.3f));
    CHECK(s->tracks[5].strip.mute);
    CHECK(s->tracks[2].lane.get() == p.arrangement->tracks[2].get());
    REQUIRE(s->tracks[2].clips.size() == 1);
    CHECK(s->tracks[2].clips[0].content == 3840);

    REQUIRE(s->tracks[4].regions.size() == 1);
    const RegionPlay& r = s->tracks[4].regions[0];
    CHECK(r.take.get() == takes.get(take).get());
    CHECK(r.pcm == takes.get(take)->pcm.data());
    CHECK(r.start == 5000);
    CHECK(r.end == 9000);
    CHECK(r.fadeIn == kRegionFadeFrames);
    CHECK(r.fadeOut == kRegionFadeFrames);
    CHECK(r.plainFrom == 5000 + kRegionFadeFrames);
    CHECK(r.plainTo == 9000 - kRegionFadeFrames);

    // An unknown machine falls back to the clean one; a short loop is not played.
    a.machine = "nami.gone";
    a.loopOut = 961;
    const SnapshotPtr s2 = makeSnapshot(p, takes);
    CHECK(std::strcmp(s2->machine.id, "nami.clean") == 0);
    CHECK(s2->loop);
    CHECK_FALSE(s2->loopValid);

    const SnapshotPtr blank = makeEmptySnapshot();
    REQUIRE(blank.get() != nullptr);
    for (const TrackSnap& t : blank->tracks) {
        REQUIRE(t.lane.get() != nullptr);
        CHECK(t.regions.empty());
    }
}

TEST_CASE("snapshot: a region cut in two has no fade at the cut") {
    TakeStore takes;
    const TakeId take = noiseTake(takes, 10000);
    Project p = emptyProject();
    addRegion(p, 0, take, 1000, 3000, 0);
    addRegion(p, 0, take, 4000, 2000, 3000);       // carries straight on
    addRegion(p, 0, take, 6000, 1000, 9000);       // touches, but jumps in the take
    const SnapshotPtr s = makeSnapshot(p, takes);
    const std::vector<RegionPlay>& r = s->tracks[0].regions;
    REQUIRE(r.size() == 3);
    CHECK(r[0].fadeIn == kRegionFadeFrames);
    CHECK(r[0].fadeOut == 0);
    CHECK(r[1].fadeIn == 0);
    CHECK(r[1].fadeOut == kRegionFadeFrames);
    CHECK(r[2].fadeIn == kRegionFadeFrames);
    CHECK(r[2].fadeOut == kRegionFadeFrames);
}
