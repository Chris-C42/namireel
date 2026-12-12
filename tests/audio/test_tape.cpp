// SPDX-License-Identifier: GPL-3.0-or-later
// The tape deck: regions at any speed and direction, the cassette machine, and print.
#include <algorithm>
#include <cmath>
#include <vector>

#include "doctest.h"

#include "audio/engine.h"
#include "fakes.h"

using namespace nr;
using namespace nrtest;

namespace {

// Plays a project through a new engine from `from` at `rate`.
std::vector<float> play(const Project& p, const TakeStore& takes, int64_t frames, int64_t from = 0, float rate = 1.f) {
    AudioEngine e(fakeRegistry());
    e.setSnapshot(makeSnapshot(p, takes));
    e.locate(from);
    e.setTapeRate(rate);
    e.play();
    return runEngine(e, frames);
}

inline float pcmL(const TakePtr& t, int64_t frame) { return (float)t->pcm[(size_t)frame * 2] / 32768.f; }
inline float pcmR(const TakePtr& t, int64_t frame) { return (float)t->pcm[(size_t)frame * 2 + 1] / 32768.f; }

const int64_t kStart = 4800, kLength = 30000, kOffset = 1000;

}  // namespace

TEST_CASE("regions: at normal speed on the clean machine the take is copied sample for sample") {
    TakeStore takes;
    const TakeId id = noiseTake(takes, 48000);
    const TakePtr take = takes.get(id);

    SUBCASE("forwards, with a fade at each edge and silence outside") {
        Project p = emptyProject();
        addRegion(p, 0, id, kStart, kLength, kOffset);
        const std::vector<float> out = play(p, takes, 40000);
        int wrong = 0, loud = 0;
        for (int64_t f = 0; f < 40000; ++f) {
            const int64_t k = f - kStart;
            const float l = out[(size_t)f * 2], r = out[(size_t)f * 2 + 1];
            if (k < 0 || k >= kLength) {
                if (l != 0.f || r != 0.f) ++wrong;
            } else if (k < kRegionFadeFrames || k >= kLength - kRegionFadeFrames) {
                if (std::fabs(l) > std::fabs(pcmL(take, kOffset + k)) || std::fabs(r) > std::fabs(pcmR(take, kOffset + k))) ++loud;
            } else if (l != pcmL(take, kOffset + k) || r != pcmR(take, kOffset + k)) {
                ++wrong;
            }
        }
        CHECK(wrong == 0);
        CHECK(loud == 0);
        // The fade really fades: the first frame is far quieter than the take.
        CHECK(std::fabs(out[(size_t)kStart * 2]) <= std::fabs(pcmL(take, kOffset)) * 0.02f);
    }

    SUBCASE("region gain scales it") {
        Project p = emptyProject();
        addRegion(p, 0, id, kStart, kLength, kOffset, 0.5f);
        const std::vector<float> out = play(p, takes, 40000);
        int wrong = 0;
        for (int64_t k = kRegionFadeFrames; k < kLength - kRegionFadeFrames; ++k)
            if (out[(size_t)(kStart + k) * 2] != 0.5f * pcmL(take, kOffset + k)) ++wrong;
        CHECK(wrong == 0);
    }

    SUBCASE("a reversed region plays its samples backwards") {
        Project p = emptyProject();
        addRegion(p, 0, id, kStart, kLength, kOffset, 1.f, true);
        const std::vector<float> out = play(p, takes, 40000);
        int wrong = 0;
        for (int64_t k = kRegionFadeFrames; k < kLength - kRegionFadeFrames; ++k) {
            const int64_t src = kOffset + kLength - 1 - k;
            if (out[(size_t)(kStart + k) * 2] != pcmL(take, src) || out[(size_t)(kStart + k) * 2 + 1] != pcmR(take, src)) ++wrong;
        }
        CHECK(wrong == 0);
    }

    SUBCASE("a negative rate plays the tape backwards") {
        Project p = emptyProject();
        addRegion(p, 0, id, kStart, kLength, kOffset);
        const int64_t from = 30000;
        const std::vector<float> out = play(p, takes, 20000, from, -1.f);
        int wrong = 0, checked = 0;
        for (int64_t i = 0; i < 20000; ++i) {
            const int64_t k = from - i - kStart;   // output frame i is tape frame from - i
            if (k < kRegionFadeFrames || k >= kLength - kRegionFadeFrames) continue;
            ++checked;
            if (out[(size_t)i * 2] != pcmL(take, kOffset + k) || out[(size_t)i * 2 + 1] != pcmR(take, kOffset + k)) ++wrong;
        }
        CHECK(checked > 19000);
        CHECK(wrong == 0);
    }

    SUBCASE("backwards over a reversed region is the take forwards again") {
        Project p = emptyProject();
        addRegion(p, 0, id, kStart, kLength, kOffset, 1.f, true);
        const int64_t from = 30000;
        const std::vector<float> out = play(p, takes, 20000, from, -1.f);
        int wrong = 0;
        for (int64_t i = 0; i < 20000; ++i) {
            const int64_t k = from - i - kStart;
            if (k < kRegionFadeFrames || k >= kLength - kRegionFadeFrames) continue;
            if (out[(size_t)i * 2] != pcmL(take, kOffset + kLength - 1 - k)) ++wrong;
        }
        CHECK(wrong == 0);
    }

    SUBCASE("a region cut in two plays exactly like the whole one") {
        Project whole = emptyProject(), cut = emptyProject();
        addRegion(whole, 0, id, kStart, kLength, kOffset);
        addRegion(cut, 0, id, kStart, 10000, kOffset);
        addRegion(cut, 0, id, kStart + 10000, kLength - 10000, kOffset + 10000);
        CHECK(play(whole, takes, 40000) == play(cut, takes, 40000));
        // Also when the tape runs at another speed and has to interpolate across the cut.
        const std::vector<float> a = play(whole, takes, 40000, 0, 0.77f), b = play(cut, takes, 40000, 0, 0.77f);
        float worst = 0.f;
        for (size_t i = 0; i < a.size(); ++i) worst = std::max(worst, std::fabs(a[i] - b[i]));
        CHECK(worst < 1e-5f);
        CHECK(peakOf(a, 10000, 30000) > 0.1f);
    }

    SUBCASE("a region that asks for more than its take holds is silent there") {
        Project p = emptyProject();
        addRegion(p, 0, id, 0, 20000, 40000);        // the take ends 8000 frames in
        addRegion(p, 1, id, 30000, 2000, -500);      // starts before the take does
        const std::vector<float> out = play(p, takes, 40000);
        CHECK(out[(size_t)4000 * 2] == pcmL(take, 44000));
        CHECK(peakOf(out, 8000, 30500) == 0.f);
        CHECK(out[(size_t)31000 * 2] == pcmL(take, 500));
        for (float v : out) CHECK(std::isfinite(v));
    }

    SUBCASE("coming back to normal speed returns to exact copies") {
        Project p = emptyProject();
        addRegion(p, 0, id, 0, 48000);
        AudioEngine e(fakeRegistry());
        e.setSnapshot(makeSnapshot(p, takes));
        e.setTapeRate(0.37f);
        e.play();
        runEngine(e, 6400);
        e.setTapeRate(1.f);
        const std::vector<float> out = runEngine(e, 6400);
        const int64_t pos = e.tapeFrame();           // after these 100 blocks at rate 1
        int wrong = 0;
        for (int64_t i = 0; i < 6400; ++i)
            if (out[(size_t)i * 2] != pcmL(take, pos - 6400 + i)) ++wrong;
        CHECK(wrong == 0);
    }
}

TEST_CASE("rate: half speed halves a region's pitch and drops a clip's instrument an octave") {
    TakeStore takes;
    const TakeId tone = sineTake(takes, 1000.0, 96000);

    SUBCASE("a sine region") {
        Project p = emptyProject();
        addRegion(p, 0, tone, 0, 96000);
        const std::vector<float> half = play(p, takes, 72000, 0, 0.5f);
        CHECK(measureHz(half, 0, 4800, 67200) == doctest::Approx(500.0).epsilon(0.01));
        CHECK(peakOf(half, 4800, 67200) == doctest::Approx(0.4f).epsilon(0.02));
        const std::vector<float> twice = play(p, takes, 40000, 0, 2.f);
        CHECK(measureHz(twice, 0, 2400, 38400) == doctest::Approx(2000.0).epsilon(0.01));
        const std::vector<float> back = play(p, takes, 40000, 90000, -0.5f);
        CHECK(measureHz(back, 0, 2400, 38400) == doctest::Approx(500.0).epsilon(0.01));
        const std::vector<float> odd = play(p, takes, 40000, 0, 1.3333f);
        CHECK(measureHz(odd, 0, 2400, 38400) == doctest::Approx(1333.3).epsilon(0.01));
    }

    SUBCASE("a clip") {
        Project p = emptyProject();
        giveSine(p, 0);
        Clip& c = addClip(p, 0, 0, 3840);
        c.notes.push_back(note(0, 900, 69));      // 440 Hz
        c.notes.push_back(note(960, 900, 69));
        AudioEngine e(fakeRegistry());
        e.setSnapshot(makeSnapshot(p, takes));
        e.setTapeRate(0.5f);
        e.play();
        const std::vector<float> out = runEngine(e, 72000);
        const FakeSine& s = *FakeSine::instances().at(0);
        REQUIRE(s.log.last(Logged::Transpose));
        CHECK(s.log.last(Logged::Transpose)->value == doctest::Approx(-12.f).epsilon(0.001));
        CHECK(measureHz(out, 0, 2000, 40000) == doctest::Approx(220.0).epsilon(0.01));
        // The second note sits at tape frame 24000, which half speed reaches after 48000 frames.
        const int64_t second = firstSound(out, 46000);
        CHECK(second <= 48000);
        CHECK(second > 48000 - 2 * kBlock);

        // Stopped, the instrument is back in tune for playing along.
        e.stop();
        runEngine(e, kBlock);
        CHECK(s.log.last(Logged::Transpose)->value == 0.f);
        e.noteOn(0, 69, 1.f);
        const std::vector<float> live = runEngine(e, 24000);
        CHECK(measureHz(live, 0, 2000, 22000) == doctest::Approx(440.0).epsilon(0.005));

        e.noteOff(0, 69);
        e.locate(0);
        e.setTapeRate(2.f);
        e.play();
        runEngine(e, 4800);
        CHECK(s.log.last(Logged::Transpose)->value == doctest::Approx(12.f).epsilon(0.001));
    }
}

TEST_CASE("cassette: the pocket machine wobbles, hisses a little, and stays in bounds") {
    TakeStore takes;
    const TakeId tone = sineTake(takes, 1000.0, 240000);
    Project clean = emptyProject();
    addRegion(clean, 0, tone, 0, 240000);
    giveSine(clean, 1);
    addClip(clean, 1, 0, 15360).notes.push_back(note(0, 15000, 57, 60));
    Project pocket = clean;
    {
        auto arr = std::make_shared<Arrangement>(*clean.arrangement);
        arr->machine = "nami.pocket";
        pocket.arrangement = arr;
    }

    std::vector<float> a, b;
    renderMix(clean, takes, fakeRegistry(), 0, 192000, a);
    renderMix(pocket, takes, fakeRegistry(), 0, 192000, b);
    REQUIRE(a.size() == b.size());
    CHECK(a != b);
    float peak = 0.f;
    for (float v : b) {
        REQUIRE(std::isfinite(v));
        peak = std::max(peak, std::fabs(v));
    }
    CHECK(peak < 1.f);
    CHECK(peak > 0.2f);

    SUBCASE("the pitch of a steady tone moves on the cassette and not on the clean machine") {
        // Only the region this time, so the measurement is of one tone.
        Project c2 = emptyProject(), p2 = emptyProject();
        addRegion(c2, 0, tone, 0, 240000);
        addRegion(p2, 0, tone, 0, 240000);
        arrangementOf(p2).machine = "nami.pocket";
        std::vector<float> steady, wobbly;
        renderMix(c2, takes, fakeRegistry(), 0, 192000, steady);
        renderMix(p2, takes, fakeRegistry(), 0, 192000, wobbly);
        double lo[2] = {1e9, 1e9}, hi[2] = {0.0, 0.0};
        for (int64_t at = 4800; at + 4800 <= 192000; at += 4800) {
            const double hz[2] = {measureHz(steady, 0, at, at + 4800), measureHz(wobbly, 0, at, at + 4800)};
            for (int k = 0; k < 2; ++k) {
                lo[k] = std::min(lo[k], hz[k]);
                hi[k] = std::max(hi[k], hz[k]);
            }
        }
        CHECK(hi[0] - lo[0] < 0.05);          // clean: steady
        CHECK(hi[1] - lo[1] > 1.5);           // cassette: more than 0.15 % of movement
        CHECK(hi[1] - lo[1] < 15.0);          // but musical
        CHECK(lo[1] > 990.0);
        CHECK(hi[1] < 1010.0);
    }

    SUBCASE("the tape position drifts from the clock, and instruments follow the wobble") {
        AudioEngine e(fakeRegistry());
        e.setSnapshot(makeSnapshot(pocket, takes));
        e.play();
        bool rateMoves = false;
        for (int i = 0; i < 100; ++i) {
            runEngine(e, 1920);
            LiveView live;
            e.readLive(live);
            CHECK(live.rate == doctest::Approx(1.f).epsilon(0.007));
            if (live.rate != 1.f) rateMoves = true;
        }
        CHECK(rateMoves);
        const int64_t drift = e.tapeFrame() - 192000;
        CHECK(std::llabs(drift) >= 1);
        CHECK(std::llabs(drift) < 1200);
        const FakeSine& s = *FakeSine::instances().at(0);
        CHECK(s.log.countOf(Logged::Transpose) > 2000);   // every block or so
        float lo = 0.f, hi = 0.f;
        for (int i = 0; i < s.log.count; ++i) {
            if (s.log.e[i].kind != Logged::Transpose) continue;
            lo = std::min(lo, s.log.e[i].value);
            hi = std::max(hi, s.log.e[i].value);
        }
        CHECK(hi > 0.01f);
        CHECK(lo < -0.01f);
        CHECK(hi < 0.12f);
        CHECK(lo > -0.12f);
    }

    SUBCASE("hiss while the tape runs, silence when it stops") {
        Project blank = emptyProject();
        arrangementOf(blank).machine = "nami.pocket";
        AudioEngine e(fakeRegistry());
        e.setSnapshot(makeSnapshot(blank, takes));
        CHECK(firstSound(runEngine(e, 4800)) == -1);
        e.play();
        const std::vector<float> out = runEngine(e, 48000);
        double sq = 0.0;
        for (int64_t i = 4800; i < 48000; ++i) sq += (double)out[(size_t)i * 2] * out[(size_t)i * 2];
        const double rms = std::sqrt(sq / 43200.0);
        CHECK(rms == doctest::Approx(findMachine("nami.pocket")->hissLevel).epsilon(0.2));
        CHECK(peakOf(out, 0, 48000) < 0.01f);
        e.stop();
        runEngine(e, 2 * kBlock);
        CHECK(firstSound(runEngine(e, 4800)) == -1);
    }
}

TEST_CASE("print: a printed clip played back from tape matches the clip played live") {
    const int64_t starts[2] = {1920, 1000};   // frame 48000, on the block grid, and 25000, off it
    for (int64_t clipStart : starts) {
        CAPTURE(clipStart);
        TakeStore takes;
        Project p = emptyProject();
        giveSine(p, 0);
        Clip& c = addClip(p, 0, clipStart, 1920);
        c.notes.push_back(note(0, 480, 60));
        c.notes.push_back(note(480, 480, 64));
        c.notes.push_back(note(960, 960, 67));          // rings to the clip's last tick
        const int64_t from = ticksToFrames(clipStart, 120.0), to = ticksToFrames(clipStart + 1920, 120.0);

        std::vector<float> live;
        renderMix(p, takes, fakeRegistry(), 0, to + 9600, live);

        const TakeId id = printRange(p, takes, fakeRegistry(), 0, clipStart, clipStart + 1920, takes);
        REQUIRE(id != 0);
        const TakePtr take = takes.get(id);
        REQUIRE(take.get() != nullptr);
        REQUIRE(take->frames() == to - from);

        Project q = emptyProject();
        addRegion(q, 0, id, from, to - from);
        std::vector<float> tape;
        renderMix(q, takes, fakeRegistry(), 0, to + 9600, tape);

        REQUIRE(live.size() == tape.size());
        float worst = 0.f;
        // Leave out the region's 2 ms fade-in and the print's 5 ms fade at the end.
        for (int64_t f = from + kRegionFadeFrames; f < to - 240 - kRegionFadeFrames; ++f)
            for (int ch = 0; ch < 2; ++ch)
                worst = std::max(worst, std::fabs(live[(size_t)f * 2 + (size_t)ch] - tape[(size_t)f * 2 + (size_t)ch]));
        CHECK(worst < 1e-4f);                            // 16 bits and dither
        CHECK(peakOf(live, from, to) > 0.15f);
        CHECK(peakOf(tape, 0, from) == 0.f);
        CHECK(peakOf(tape, to, to + 9600) == 0.f);
        // The print ends in a fade, not a cliff.
        CHECK(std::abs((int)take->pcm[(size_t)(to - from - 1) * 2]) <= 40);
        CHECK(std::abs((int)take->pcm[(size_t)(to - from - 400) * 2]) + std::abs((int)take->pcm[(size_t)(to - from - 430) * 2]) > 500);
    }
}

TEST_CASE("print: only the instrument is printed, and nothing is printed when there is nothing") {
    TakeStore takes;
    Project p = emptyProject();
    giveSine(p, 2);
    addClip(p, 2, 0, 1920).notes.push_back(note(0, 960, 60));

    const TakeId plain = printRange(p, takes, fakeRegistry(), 2, 0, 1920, takes);
    REQUIRE(plain != 0);
    CHECK(FakeSine::alive.load() == 0);                  // print cleans up its instances

    // Effects, the strip, other tracks, the loop, and regions on the track leave the print alone.
    Project busy = p;
    giveGain(busy.sounds[2].fx[0], 0.05f);
    busy.strips[2].level = 0.1f;
    busy.strips[2].pan = 0.f;
    busy.strips[2].mute = true;
    {
        auto arr = std::make_shared<Arrangement>(*p.arrangement);
        arr->loop = true;
        arr->loopIn = 0;
        arr->loopOut = 480;
        auto lane = std::make_shared<TrackLane>(*arr->tracks[2]);
        Region r;
        r.take = plain;
        r.start = 0;
        r.length = 24000;
        lane->regions.push_back(r);
        arr->tracks[2] = lane;
        busy.arrangement = arr;
    }
    giveSine(busy, 3);
    const TakeId again = printRange(busy, takes, fakeRegistry(), 2, 0, 1920, takes);
    REQUIRE(again != 0);
    CHECK(takes.get(again)->pcm == takes.get(plain)->pcm);
    CHECK(takes.get(plain)->frames() == 48000);
    int loudest = 0;
    for (int16_t v : takes.get(plain)->pcm) loudest = std::max(loudest, std::abs((int)v));
    CHECK(loudest > 5000);

    // Only notes that start inside the range are printed; with none, there is no take.
    const size_t before = takes.ids().size();
    CHECK(printRange(p, takes, fakeRegistry(), 2, 240, 1920, takes) == 0);
    CHECK(takes.ids().size() == before);

    CHECK(printRange(p, takes, fakeRegistry(), 1, 0, 1920, takes) == 0);        // empty track
    CHECK(printRange(p, takes, fakeRegistry(), 2, 1920, 3840, takes) == 0);     // no clip there
    CHECK(printRange(p, takes, fakeRegistry(), 2, 960, 960, takes) == 0);       // empty range
    CHECK(printRange(p, takes, fakeRegistry(), 9, 0, 1920, takes) == 0);        // no such track
    Project lost = p;
    lost.sounds[2].instrument.id = "nami.not-installed";
    CHECK(printRange(lost, takes, fakeRegistry(), 2, 0, 1920, takes) == 0);     // no instrument to play it
    Project off = p;
    off.sounds[2].instrument.on = false;
    CHECK(printRange(off, takes, fakeRegistry(), 2, 0, 1920, takes) == 0);
}

TEST_CASE("print: the machine's record stage is baked into the take") {
    TakeStore takes;
    Project p = emptyProject();
    giveSine(p, 0);
    p.sounds[0].instrument.params[0] = 1.f;              // loud, to reach the saturation
    Clip& c = addClip(p, 0, 0, 1920);
    c.notes.push_back(note(0, 1900, 45, 127));
    c.notes.push_back(note(0, 1900, 52, 127));
    Project cassette = p;
    {
        auto arr = std::make_shared<Arrangement>(*p.arrangement);
        arr->machine = "nami.pocket";
        cassette.arrangement = arr;
    }
    const TakeId a = printRange(p, takes, fakeRegistry(), 0, 0, 1920, takes);
    const TakeId b = printRange(cassette, takes, fakeRegistry(), 0, 0, 1920, takes);
    REQUIRE(a != 0);
    REQUIRE(b != 0);
    const TakePtr ta = takes.get(a), tb = takes.get(b);
    REQUIRE(ta->frames() == tb->frames());
    CHECK(ta->pcm != tb->pcm);
    int peakA = 0, peakB = 0;
    for (int16_t v : ta->pcm) peakA = std::max(peakA, std::abs((int)v));
    for (int16_t v : tb->pcm) peakB = std::max(peakB, std::abs((int)v));
    CHECK(peakA > 30000);                                // two full-level voices
    CHECK(peakB < peakA);                                // rounded off by the tape
    CHECK(peakB > 8000);

    // Printing is repeatable.
    const TakeId b2 = printRange(cassette, takes, fakeRegistry(), 0, 0, 1920, takes);
    CHECK(takes.get(b2)->pcm == tb->pcm);
}
