// SPDX-License-Identifier: GPL-3.0-or-later
// Every machine in the engine: a change of machine on a playing tape steps no more than the
// sound itself does, the output is the same however the callback is cut, nothing comes out that
// is not a number, and a print and a bounce go through each record stage and land where the
// clean machine's do. Plus what each machine's live stages cost.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <vector>

#include "doctest.h"

#include "audio/engine.h"
#include "audio/tape_render.h"
#include "dsp/denormal.h"
#include "fakes.h"
#include "machine_measure.h"

using namespace nr;
using namespace nrtest;

namespace {

// A tape with a steady tone on a region, and a snapshot of it on any machine.
struct ToneTape {
    TakeStore takes;
    Project p = emptyProject();
    explicit ToneTape(double hz = 220.0, float amp = 0.3f) {
        const TakeId tone = sineTake(takes, hz, 48000 * 30, amp);
        addRegion(p, 0, tone, 0, 48000 * 30);
    }
    SnapshotPtr on(const char* machine) const {
        Project q = p;
        auto arr = std::make_shared<Arrangement>(*p.arrangement);
        arr->machine = machine;
        q.arrangement = arr;
        return makeSnapshot(q, takes);
    }
};

// The largest change from one frame to the next, either channel, over [from, to).
float largestStep(const std::vector<float>& inter, size_t from, size_t to) {
    float worst = 0.f;
    for (size_t i = from + 1; i < to; ++i)
        for (size_t ch = 0; ch < 2; ++ch) worst = std::max(worst, std::fabs(inter[i * 2 + ch] - inter[(i - 1) * 2 + ch]));
    return worst;
}

// A tape with a bit of everything, on a machine.
struct BusyTape {
    TakeStore takes;
    Project p = emptyProject();
    explicit BusyTape(const char* machine) {
        Arrangement& a = arrangementOf(p);
        a.machine = machine;
        a.loop = true;
        a.loopIn = 960;
        a.loopOut = 2997;
        const TakeId tone = sineTake(takes, 440.0, 96000, 0.3f);
        const TakeId noise = noiseTake(takes, 96000, 9000);
        for (int t = 0; t < 3; ++t) {
            giveSine(p, t);
            Clip& c = addClip(p, t, 0, 7680);
            for (int i = 0; i < 32; ++i) c.notes.push_back(note(i * 240 + t * 30, 200, 48 + t * 7 + (i % 5) * 2, 60 + i));
        }
        giveGain(p.master.sendFx[0]);
        p.strips[0].send[0] = 0.5f;
        addRegion(p, 4, tone, 0, 96000);
        addRegion(p, 5, noise, 10000, 50000, 2000, 0.5f, true);
    }
    SnapshotPtr on(const char* machine) const {
        Project q = p;
        auto arr = std::make_shared<Arrangement>(*p.arrangement);
        arr->machine = machine;
        q.arrangement = arr;
        return makeSnapshot(q, takes);
    }
};

// Renders `frames` frames in calls of the sizes given, cycled.
void renderSliced(AudioEngine& e, std::vector<float>& out, int64_t frames, const std::vector<int>& sizes, size_t& turn) {
    const size_t at = out.size();
    out.resize(at + size_t(frames) * 2);
    int64_t done = 0;
    while (done < frames) {
        const int n = int(std::min<int64_t>(sizes[turn++ % sizes.size()], frames - done));
        AudioThreadScope audio;
        e.render(out.data() + at + size_t(done) * 2, n, nullptr);
        done += n;
    }
}

int64_t onset(const TakeData& t, int threshold) {
    for (size_t i = 0; i < t.pcm.size(); ++i)
        if (std::abs(int(t.pcm[i])) > threshold) return int64_t(i / 2);
    return -1;
}

double takeRms(const TakeData& t) {
    double sq = 0.0;
    for (int16_t v : t.pcm) sq += double(v) * v;
    return std::sqrt(sq / double(t.pcm.size() ? t.pcm.size() : 1)) / 32768.0;
}

}  // namespace

TEST_CASE("machines: changing machine on a playing tape steps no more than either machine's own sound") {
    const ToneTape tape;
    float worstRatio = 0.f;
    const char* worstPair[2] = {"", ""};
    for (int a = 0; a < machineCount(); ++a) {
        for (int b = 0; b < machineCount(); ++b) {
            if (a == b) continue;
            const MachineSpec& A = machineAt(a);
            const MachineSpec& B = machineAt(b);
            CAPTURE(A.id);
            CAPTURE(B.id);
            AudioEngine e(fakeRegistry());
            e.setSnapshot(tape.on(A.id));
            e.play();
            std::vector<float> out = runEngine(e, 24000);
            e.setSnapshot(tape.on(B.id));   // takes effect at the next block
            const std::vector<float> after = runEngine(e, 48000);
            out.insert(out.end(), after.begin(), after.end());
            for (float v : out) REQUIRE(std::isfinite(v));
            const float stepA = largestStep(out, 9600, 24000);
            const float stepB = largestStep(out, 36000, 72000);
            const float stepSwitch = largestStep(out, 24000 - 64, 24000 + 2048 + 64);
            const float bound = 1.25f * std::max(stepA, stepB) + 0.002f;
            CHECK(stepSwitch <= bound);
            const float ratio = stepSwitch / std::max(stepA, stepB);
            if (ratio > worstRatio) {
                worstRatio = ratio;
                worstPair[0] = A.id;
                worstPair[1] = B.id;
            }
        }
    }
    std::printf("machine changes: the largest step across a change is %.2f times the larger machine's own (%s to %s)\n",
                double(worstRatio), worstPair[0], worstPair[1]);
}

TEST_CASE("machines: after a change the new machine's live stage is wholly in charge within 21 ms") {
    const Stereo in = ordinary(48000);
    for (int a = 0; a < machineCount(); ++a) {
        for (int b = 0; b < machineCount(); ++b) {
            const MachineSpec& A = machineAt(a);
            const MachineSpec& B = machineAt(b);
            if (A.kind == B.kind) continue;
            CAPTURE(A.id);
            CAPTURE(B.id);
            // One stage that changes from A to B part way, and a fresh B that starts there.
            TapeColour changed, fresh;
            changed.configure(A, false);
            Stereo s = in, t = in;
            const size_t at = 64 * 100;
            for (size_t f = 0; f < s.frames(); f += kBlock) {
                if (f == at) {
                    changed.configure(B, true);
                    fresh.configure(B, false);
                }
                changed.process(s.l.data() + f, s.r.data() + f, kBlock, 1.f, 1.f, 1.f);
                if (f >= at) fresh.process(t.l.data() + f, t.r.data() + f, kBlock, 1.f, 1.f, 1.f);
            }
            const size_t done = at + size_t(TapeColour::kFadeBlocks) * kBlock;
            bool same = true;
            for (size_t f = done; f < s.frames(); ++f) same = same && s.l[f] == t.l[f] && s.r[f] == t.r[f];
            CHECK(same);
            CHECK(changed.voice().kind == B.kind);
        }
    }
}

TEST_CASE("machines: every machine gives the same output whatever the callback size, through a change of machine") {
    const std::vector<std::vector<int>> shapes = {{64}, {100}, {512}, {1, 37, 64, 255, 480, 1024, 3}};
    for (int k = 0; k < machineCount(); ++k) {
        const MachineSpec& m = machineAt(k);
        const MachineSpec& next = machineAt((k + 3) % machineCount());
        CAPTURE(m.id);
        const BusyTape tape(m.id);
        std::vector<float> base;
        for (size_t s = 0; s < shapes.size(); ++s) {
            AudioEngine e(fakeRegistry());
            e.setSnapshot(tape.on(m.id));
            e.setTapeRate(0.83f);
            e.locate(1000);
            e.noteOn(0, 72, 0.7f);
            e.play();
            std::vector<float> out;
            size_t turn = 0;
            renderSliced(e, out, 25600, shapes[s], turn);
            e.setSnapshot(tape.on(next.id));
            renderSliced(e, out, 25600, shapes[s], turn);
            e.setSnapshot(tape.on(m.id));
            e.setTapeRate(-1.1f);
            renderSliced(e, out, 25600, shapes[s], turn);
            e.stop();
            e.scrub(3.f);
            renderSliced(e, out, 25600, shapes[s], turn);
            if (s == 0) {
                base = out;
                for (float v : base) REQUIRE(std::isfinite(v));
                CHECK(peakOf(base, 0, 25600 * 4) > 0.1f);
            } else {
                CAPTURE(shapes[s][0]);
                REQUIRE(out.size() == base.size());
                CHECK(std::memcmp(out.data(), base.data(), base.size() * sizeof(float)) == 0);
            }
        }
        // And the mix rendered offline is what the engine plays after locate and play.
        AudioEngine e(fakeRegistry());
        e.setSnapshot(tape.on(m.id));
        e.locate(3000);
        e.play();
        const std::vector<float> realtime = runEngine(e, 48000, 480);
        std::vector<float> offline;
        renderMix(tape.p, tape.takes, fakeRegistry(), 3000, 3000 + 48000, offline);
        REQUIRE(offline.size() == realtime.size());
        CHECK(std::memcmp(offline.data(), realtime.data(), realtime.size() * sizeof(float)) == 0);
    }
}

TEST_CASE("machines: nothing comes out that is not a number, however hard the tape is pushed") {
    for (int k = 0; k < machineCount(); ++k) {
        const MachineSpec& m = machineAt(k);
        CAPTURE(m.id);
        // The stages on their own, fed far more than full scale and then next to nothing.
        Stereo s = ordinary(24000);
        for (size_t i = 0; i < s.frames(); ++i) {
            const float k2 = i < 12000 ? 1e5f : 1e-30f;
            s.l[i] *= k2;
            s.r[i] *= -k2;
        }
        Stereo rec = recorded(m, s), live = s;
        runLive(m, live, -2.f, 1.f);
        for (size_t i = 0; i < s.frames(); ++i) {
            REQUIRE(std::isfinite(rec.l[i]));
            REQUIRE(std::isfinite(rec.r[i]));
            REQUIRE(std::isfinite(live.l[i]));
            REQUIRE(std::isfinite(live.r[i]));
        }
        // The engine, pushed: every speed, scrubbed hard both ways, every strip at the top. The
        // master stays at unity, so the limiter is the last word.
        BusyTape tape(m.id);
        for (Strip& st : tape.p.strips) st.level = 1.f;
        AudioEngine e(fakeRegistry());
        e.setSnapshot(makeSnapshot(tape.p, tape.takes));
        e.play();
        std::vector<float> out;
        size_t turn = 0;
        const std::vector<int> sizes = {256};
        for (float rate : {2.f, -2.f, 0.13f, -0.05f, 1.f}) {
            e.setTapeRate(rate);
            renderSliced(e, out, 9600, sizes, turn);
        }
        e.stop();
        for (float scrub : {256.f, -200.f, 0.3f, 0.f}) {
            e.scrub(scrub);
            renderSliced(e, out, 9600, sizes, turn);
        }
        e.panic();
        e.play();
        renderSliced(e, out, 9600, sizes, turn);
        for (float v : out) {
            REQUIRE(std::isfinite(v));
            REQUIRE(std::fabs(v) <= 1.f);
        }
    }
}

TEST_CASE("machines: a print and a bounce through each record stage land where the clean machine's do") {
    TakeStore takes;
    Project p = emptyProject();
    giveSine(p, 0);
    Clip& c = addClip(p, 0, 0, 7680);
    c.notes.push_back(note(960, 1900, 69, 100));
    c.notes.push_back(note(3840, 1900, 64, 100));
    const TakeId tone = sineTake(takes, 330.0, 96000, 0.2f);
    addRegion(p, 1, tone, 0, 96000);
    p.strips[1].level = 0.6f;

    auto on = [&](const char* id) {
        Project q = p;
        auto arr = std::make_shared<Arrangement>(*p.arrangement);
        arr->machine = id;
        q.arrangement = arr;
        return q;
    };
    TakeStore out;
    const Project cleanTape = on("nami.clean");
    const TakeId cleanPrint = printRange(cleanTape, takes, fakeRegistry(), 0, 480, 7680, out);
    const TakeId cleanBounce = bounceRange(cleanTape, takes, fakeRegistry(), 7, 2000, 70000, out);
    REQUIRE(cleanPrint != 0);
    REQUIRE(cleanBounce != 0);
    const TakePtr cp = out.get(cleanPrint), cb = out.get(cleanBounce);
    const int64_t printOnset = onset(*cp, 600), bounceOnset = onset(*cb, 600);
    REQUIRE(printOnset > 0);
    REQUIRE(bounceOnset >= 0);

    for (int k = 2; k < machineCount(); ++k) {
        const MachineSpec& m = machineAt(k);
        CAPTURE(m.id);
        const Project tape = on(m.id);
        const TakeId printed = printRange(tape, takes, fakeRegistry(), 0, 480, 7680, out);
        const TakeId bounced = bounceRange(tape, takes, fakeRegistry(), 7, 2000, 70000, out);
        REQUIRE(printed != 0);
        REQUIRE(bounced != 0);
        const TakePtr tp = out.get(printed), tb = out.get(bounced);
        CHECK(tp->frames() == cp->frames());
        CHECK(tb->frames() == cb->frames());
        const int64_t po = onset(*tp, 600), bo = onset(*tb, 600);
        std::printf("%-12s print starts %+lld frames from the clean one's, %+.1f dB; bounce %+lld frames, %+.1f dB\n", m.id,
                    (long long)(po - printOnset), db(takeRms(*tp) / takeRms(*cp)), (long long)(bo - bounceOnset),
                    db(takeRms(*tb) / takeRms(*cb)));
        CHECK(std::llabs(po - printOnset) <= 2);
        CHECK(std::llabs(bo - bounceOnset) <= 2);
        // Within a few dB of the clean machine's: the dictaphone's gain control pulls a tone
        // towards its own level, and the band limits take what is outside them.
        CHECK(std::fabs(db(takeRms(*tp) / takeRms(*cp))) < 4.0);
        CHECK(std::fabs(db(takeRms(*tb) / takeRms(*cb))) < 4.0);
        // The print ends in its fade, as every print does.
        CHECK(std::abs(int(tp->pcm[tp->pcm.size() - 2])) <= 40);
    }
}

TEST_CASE("benchmark: each machine's live stages, and eight tracks on each machine") {
    enableFlushToZero();
    const double kBlockNs = 1e9 * double(kBlock) / double(kSampleRate);
    auto best = [](auto&& block, int blocks) {
        for (int i = 0; i < blocks / 4; ++i) block();
        double out = 1e30;
        for (int run = 0; run < 5; ++run) {
            const auto t0 = std::chrono::steady_clock::now();
            for (int i = 0; i < blocks; ++i) block();
            const auto t1 = std::chrono::steady_clock::now();
            out = std::min(out, double(std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count()) / blocks);
        }
        return out;
    };
    // The live stages alone, as the renderer runs them each block: the wobble, the machine's
    // own stage on the master, the hiss, and the per-track loss on eight tracks of tape.
    const Stereo noise = ordinary(size_t(kBlock) * 64);
    std::printf("\n-- each machine's live stages per 64-frame block (8 tracks of tape), best of 5 --\n");
    double pocketNs = 0.0;
    std::vector<double> ns((size_t)machineCount());
    float sink = 0.f;
    for (int k = 0; k < machineCount(); ++k) {
        const MachineSpec& m = machineAt(k);
        TapeWobble wobble;
        TapeHiss hiss;
        TapeColour colour;
        TapePlaybackStage tracks[kTracks];
        wobble.configure(m);
        hiss.configure(m);
        colour.configure(m, false);
        for (TapePlaybackStage& t : tracks) t.configure(m);
        float ml[kBlock], mr[kBlock], tl[kBlock], tr[kBlock];
        size_t at = 0;
        ns[(size_t)k] = best(
            [&] {
                std::memcpy(ml, noise.l.data() + at, sizeof ml);
                std::memcpy(mr, noise.r.data() + at, sizeof mr);
                at = (at + kBlock) % (noise.frames() - kBlock);
                const float dev = wobble.next();
                for (TapePlaybackStage& t : tracks) {
                    if (!t.active()) break;
                    std::memcpy(tl, ml, sizeof tl);
                    std::memcpy(tr, mr, sizeof tr);
                    t.process(tl, tr, kBlock);
                    sink += tl[3];
                }
                colour.process(ml, mr, kBlock, 1.f + dev, 1.f, 1.f);
                hiss.process(ml, mr, kBlock, 1.f, 1.f);
                sink += ml[7] + wobble.gain();
            },
            20000);
        if (k == 1) pocketNs = ns[(size_t)k];
    }
    for (int k = 0; k < machineCount(); ++k) {
        std::printf("%-12s %8.0f ns/block  %6.3f%% of real time  (%.2f x the cassette)\n", machineAt(k).id, ns[(size_t)k],
                    100.0 * ns[(size_t)k] / kBlockNs, ns[(size_t)k] / pocketNs);
        CHECK(ns[(size_t)k] < kBlockNs);
    }

    // Eight tracks of instrument, tape, and effects on each machine, as test_realtime.cpp times
    // the first two.
    const int seconds = 10;
    const int64_t frames = int64_t(seconds) * kSampleRate;
    std::printf("\n-- eight tracks of instrument, tape, and effects at speed 1 --\n");
    for (int k = 0; k < machineCount(); ++k) {
        const MachineSpec& m = machineAt(k);
        TakeStore takes;
        Project p = emptyProject();
        arrangementOf(p).machine = m.id;
        const TakeId tone = sineTake(takes, 330.0, frames + kSampleRate, 0.3f);
        for (int t = 0; t < kTracks; ++t) {
            giveSine(p, t);
            p.sounds[size_t(t)].instrument.params[0] = 0.2f;
            giveGain(p.sounds[size_t(t)].fx[0]);
            Clip& clip = addClip(p, t, 0, int64_t(seconds + 1) * 2 * kPPQ);
            for (int beat = 0; beat < (seconds + 1) * 2; ++beat)
                for (int v = 0; v < 3; ++v) clip.notes.push_back(note(beat * kPPQ, kPPQ - 20, 40 + t * 3 + v * 4));
            addRegion(p, t, tone, 0, frames + kSampleRate, 0, 0.2f);
            p.strips[size_t(t)].pan = float(t) / 7.f;
            p.strips[size_t(t)].send[0] = 0.3f;
        }
        giveGain(p.master.sendFx[0]);
        giveGain(p.master.fx);
        AudioEngine e(fakeRegistry());
        e.setSnapshot(makeSnapshot(p, takes));
        e.play();
        std::vector<float> buf(size_t(512) * 2);
        const auto began = std::chrono::steady_clock::now();
        for (int64_t done = 0; done < frames; done += 512) {
            AudioThreadScope audio;
            e.render(buf.data(), 512, nullptr);
            sink += buf[0];
        }
        const std::chrono::duration<double> took = std::chrono::steady_clock::now() - began;
        std::printf("%-12s %.2f%% of real time\n", m.id, 100.0 * took.count() / seconds);
        CHECK(took.count() < double(seconds));
    }
    std::printf("\n");
    CHECK(sink == sink);
}
