// SPDX-License-Identifier: GPL-3.0-or-later
// Bounce and the piecewise mix (audio/tape_render.h): what goes into a bounce and what stays
// out of it, checked against the takes it was made from to the sample, and a mix rendered in
// pieces of any size against the mix rendered in one go.
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <memory>
#include <vector>

#include "doctest.h"

#include "audio/tape_render.h"
#include "fakes.h"

using namespace nr;
using namespace nrtest;

namespace {

// The largest difference between a take and a stretch of a float mix, in 16-bit steps.
int worstStep(const TakeData& take, int64_t takeFrom, const std::vector<float>& mix, int64_t mixFrom, int64_t frames) {
    int worst = 0;
    for (int64_t i = 0; i < frames; ++i) {
        for (int ch = 0; ch < 2; ++ch) {
            const double want = double(mix[size_t(mixFrom + i) * 2 + size_t(ch)]) * 32768.0;
            const double got = double(take.pcm[size_t(takeFrom + i) * 2 + size_t(ch)]);
            worst = std::max(worst, int(std::ceil(std::fabs(want - got))));
        }
    }
    return worst;
}

// A copy that shares nothing: the builders in fakes.h change an arrangement in place.
Project apart(const Project& p) {
    Project out = p;
    auto arr = std::make_shared<Arrangement>(*p.arrangement);
    for (auto& t : arr->tracks) t = std::make_shared<TrackLane>(*t);
    out.arrangement = arr;
    return out;
}

int loudest(const TakeData& take) {
    int m = 0;
    for (int16_t v : take.pcm) m = std::max(m, std::abs(int(v)));
    return m;
}

}  // namespace

TEST_CASE("bounce: one region bounced alone is the same audio, sample for sample") {
    TakeStore takes;
    Project p = emptyProject();
    const TakeId noise = noiseTake(takes, 60000);
    addRegion(p, 0, noise, 0, 60000);
    // A range that starts and ends off the block grid.
    const int64_t from = 1000, to = 31001;
    CHECK(bounceSources(p, 3, from, to) == 1u);

    const TakeId id = bounceRange(p, takes, fakeRegistry(), 3, from, to, takes);
    REQUIRE(id != 0);
    const TakePtr got = takes.get(id), src = takes.get(noise);
    REQUIRE(got->frames() == to - from);
    // Unity strip, centre pan, flat master, a quiet limiter: only the dither is between them.
    int worst = 0;
    for (int64_t i = 0; i < to - from - 240; ++i)
        for (int ch = 0; ch < 2; ++ch)
            worst = std::max(worst, std::abs(int(got->pcm[size_t(i) * 2 + size_t(ch)]) - int(src->pcm[size_t(from + i) * 2 + size_t(ch)])));
    CHECK(worst <= 2);
    CHECK(loudest(*got) > 5000);
    // It ends in a fade, as a print does.
    CHECK(std::abs(int(got->pcm[size_t(to - from - 1) * 2])) <= 40);
    CHECK(FakeSine::alive.load() == 0);
}

TEST_CASE("bounce: it is the mix of the other tracks as they are heard, and never of the track it goes to") {
    TakeStore takes;
    Project p = emptyProject();
    const TakeId tone = sineTake(takes, 330.0, 96000, 0.2f);
    addRegion(p, 0, tone, 0, 96000);
    giveSine(p, 1);
    Clip& c = addClip(p, 1, 0, 3840);
    c.notes.push_back(note(480, 900, 60));
    c.notes.push_back(note(1920, 900, 67));
    giveGain(p.sounds[1].fx[0], 0.25f);   // half level: effect slots are in the bounce
    p.strips[0].level = 0.6f;
    p.strips[1].pan = 0.2f;
    // The target has something loud on it already, and is soloed.
    const TakeId own = steadyTake(takes, 12000, 96000);
    addRegion(p, 2, own, 0, 96000);
    p.strips[2].solo = true;

    const int64_t from = 9600, to = 86400;
    CHECK(bounceSources(p, 2, from, to) == 3u);
    const TakeId id = bounceRange(p, takes, fakeRegistry(), 2, from, to, takes);
    REQUIRE(id != 0);
    const TakePtr got = takes.get(id);
    REQUIRE(got->frames() == to - from);

    // Against the mix of the same tape without the target track, from the block before the range.
    Project others = apart(p);
    laneOf(others, 2).regions.clear();
    others.strips[2].solo = false;
    const int64_t aligned = from - from % kBlock;
    std::vector<float> mix;
    renderMix(others, takes, fakeRegistry(), aligned, to, mix);
    CHECK(worstStep(*got, 0, mix, from - aligned, to - from - 240) <= 2);
    CHECK(loudest(*got) > 3000);
    CHECK(loudest(*got) < 11000);   // nothing of the target's own steady 12000

    // Mutes and solos count: a muted source is not in it, a soloed one is alone in it.
    Project muted = p;
    muted.strips[0].mute = true;
    CHECK(bounceSources(muted, 2, from, to) == 2u);
    const TakeId onlySynth = bounceRange(muted, takes, fakeRegistry(), 2, from, to, takes);
    REQUIRE(onlySynth != 0);
    Project soloed = p;
    soloed.strips[1].solo = true;
    CHECK(bounceSources(soloed, 2, from, to) == 2u);
    const TakeId soloSynth = bounceRange(soloed, takes, fakeRegistry(), 2, from, to, takes);
    REQUIRE(soloSynth != 0);
    CHECK(takes.get(onlySynth)->pcm == takes.get(soloSynth)->pcm);
    CHECK(takes.get(onlySynth)->pcm != got->pcm);

    // The loop does not bend the range: the bounce runs straight through it.
    Project looped = apart(p);
    arrangementOf(looped).loop = true;
    arrangementOf(looped).loopIn = 0;
    arrangementOf(looped).loopOut = 1920;
    const TakeId straight = bounceRange(looped, takes, fakeRegistry(), 2, from, to, takes);
    REQUIRE(straight != 0);
    CHECK(takes.get(straight)->pcm == got->pcm);
}

TEST_CASE("bounce: the master and the machine's transport stay out; the record stage goes in") {
    TakeStore takes;
    Project p = emptyProject();
    const TakeId tone = sineTake(takes, 440.0, 96000, 0.5f);
    addRegion(p, 0, tone, 0, 96000);
    const TakeId plain = bounceRange(p, takes, fakeRegistry(), 4, 0, 48000, takes);
    REQUIRE(plain != 0);

    // The master's level and effect: the take will play back through them, once.
    Project mastered = p;
    mastered.master.level = 0.3f;
    giveGain(mastered.master.fx, 0.1f);
    mastered.master.eq[0] = 1.f;      // the low shelf up 12 dB
    mastered.master.eq[2] = 0.f;      // the high shelf down 12 dB
    mastered.master.drive = 1.f;
    mastered.master.comp[0] = 0.2f;   // a low threshold
    mastered.master.comp[1] = 1.f;    // at the highest ratio
    mastered.master.comp[4] = 1.f;    // with all the make-up gain
    const TakeId same = bounceRange(mastered, takes, fakeRegistry(), 4, 0, 48000, takes);
    REQUIRE(same != 0);
    CHECK(takes.get(same)->pcm == takes.get(plain)->pcm);
    // ... but a send effect belongs to the tracks' sound and stays in.
    Project sent = p;
    giveGain(sent.master.sendFx[0], 0.5f);
    sent.strips[0].send[0] = 1.f;
    const TakeId wet = bounceRange(sent, takes, fakeRegistry(), 4, 0, 48000, takes);
    REQUIRE(wet != 0);
    CHECK(takes.get(wet)->pcm != takes.get(plain)->pcm);
    CHECK(loudest(*takes.get(wet)) > loudest(*takes.get(plain)) + 2000);

    // The cassette: its record stage colours the take; its hiss and wobble are not in it.
    Project pocket = apart(p);
    arrangementOf(pocket).machine = "nami.pocket";
    const TakeId taped = bounceRange(pocket, takes, fakeRegistry(), 4, 0, 48000, takes);
    REQUIRE(taped != 0);
    CHECK(takes.get(taped)->pcm != takes.get(plain)->pcm);
    // No hiss: where the sources are silent, a bounce on the cassette finds nothing.
    Project late = emptyProject();
    arrangementOf(late).machine = "nami.pocket";
    addRegion(late, 0, tone, 96000, 48000);
    CHECK(bounceRange(late, takes, fakeRegistry(), 4, 0, 48000, takes) == 0);
    // No wobble: the tone keeps its pitch through the whole second.
    Project replay = emptyProject();
    addRegion(replay, 0, taped, 0, 48000);
    std::vector<float> heard;
    renderMix(replay, takes, fakeRegistry(), 0, 48000, heard);
    double lo = 1e9, hi = 0.0;
    for (int64_t at = 4800; at + 4800 <= 43200; at += 4800) {
        const double hz = measureHz(heard, 0, at, at + 4800);
        lo = std::min(lo, hz);
        hi = std::max(hi, hz);
    }
    CHECK(hi - lo < 0.05);
    CHECK(lo == doctest::Approx(440.0).epsilon(0.001));
}

TEST_CASE("bounce: with nothing to mix there is no take") {
    TakeStore takes;
    Project p = emptyProject();
    const TakeId tone = sineTake(takes, 440.0, 48000);
    addRegion(p, 0, tone, 0, 48000);
    const size_t before = takes.ids().size();
    CHECK(bounceRange(p, takes, fakeRegistry(), 1, 48000, 96000, takes) == 0);   // silence
    CHECK(bounceRange(p, takes, fakeRegistry(), 1, 100, 100, takes) == 0);       // an empty range
    CHECK(bounceRange(p, takes, fakeRegistry(), 1, 200, 100, takes) == 0);
    CHECK(bounceRange(p, takes, fakeRegistry(), 8, 0, 48000, takes) == 0);       // no such track
    CHECK(bounceRange(p, takes, fakeRegistry(), 0, 0, 48000, takes) == 0);       // only the target itself
    Project muted = p;
    muted.strips[0].mute = true;
    CHECK(bounceRange(muted, takes, fakeRegistry(), 1, 0, 48000, takes) == 0);
    CHECK(takes.ids().size() == before);

    CHECK(bounceSources(p, 1, 48000, 96000) == 0u);
    CHECK(bounceSources(p, 0, 0, 48000) == 0u);
    CHECK(bounceSources(muted, 1, 0, 48000) == 0u);
    CHECK(bounceSources(p, 1, 47999, 96000) == 1u);
    // A clip counts by where its ticks fall at the tempo.
    Project clips = emptyProject();
    giveSine(clips, 5);
    addClip(clips, 5, 3840, 3840);   // frames 96000 to 192000 at 120
    CHECK(bounceSources(clips, 0, 0, 96000) == 0u);
    CHECK(bounceSources(clips, 0, 0, 96001) == (1u << 5));
    CHECK(bounceSources(clips, 0, 191999, 300000) == (1u << 5));
    CHECK(bounceSources(clips, 0, 192000, 300000) == 0u);
}

TEST_CASE("mix pass: pieces of any size, set end to end, are the mix rendered in one go") {
    TakeStore takes;
    Project p = emptyProject();
    const TakeId tone = sineTake(takes, 500.0, 60000, 0.3f);
    addRegion(p, 0, tone, 3000, 50000);
    giveSine(p, 1);
    Clip& c = addClip(p, 1, 0, 3840);
    for (int i = 0; i < 8; ++i) c.notes.push_back(note(i * 480, 300, 60 + i));
    arrangementOf(p).machine = "nami.pocket";   // wobble and hiss too

    const int64_t from = 777, frames = 40000;
    std::vector<float> whole;
    renderMix(p, takes, fakeRegistry(), from, from + frames, whole);
    REQUIRE(whole.size() == size_t(frames) * 2);

    const int sizes[] = {1, 63, 64, 100, 4096, 40000};
    for (int size : sizes) {
        CAPTURE(size);
        MixPass pass(p, takes, fakeRegistry(), from);
        std::vector<float> pieces(size_t(frames) * 2, -9.f);
        int64_t done = 0;
        int turn = 0;
        while (done < frames) {
            // Sizes that vary from call to call, the last one cut to fit.
            const int64_t n = std::min<int64_t>(frames - done, size + (turn++ % 3 == 2 ? size / 2 : 0));
            pass.render(pieces.data() + done * 2, n);
            done += n;
        }
        CHECK(pieces == whole);
    }
    CHECK(FakeSine::alive.load() == 0);
}

TEST_CASE("mix pass: 16-bit conversion, one track alone, and which tracks are heard") {
    const float in[6] = {0.f, 0.5f, -0.5f, 2.f, -2.f, std::nanf("")};
    int16_t out[6];
    uint32_t noise = 1;
    floatToPcm16(in, 6, out, noise);
    CHECK(std::abs(int(out[0])) <= 1);
    CHECK(std::abs(int(out[1]) - 16384) <= 1);
    CHECK(std::abs(int(out[2]) + 16384) <= 1);
    CHECK(out[3] == 32767);
    CHECK(out[4] == -32768);
    CHECK(std::abs(int(out[5])) <= 1);
    CHECK(noise != 1u);

    TakeStore takes;
    Project p = emptyProject();
    const TakeId tone = sineTake(takes, 440.0, 4800);
    addRegion(p, 1, tone, 0, 4800);
    addRegion(p, 4, tone, 0, 4800);
    giveSine(p, 6);
    addClip(p, 6, 0, 960);
    CHECK(heardTracks(p) == ((1u << 1) | (1u << 4) | (1u << 6)));
    p.strips[4].mute = true;
    CHECK(heardTracks(p) == ((1u << 1) | (1u << 6)));
    p.strips[6].solo = true;
    CHECK(heardTracks(p) == (1u << 6));
    p.strips[2].solo = true;   // soloed, with nothing on it
    CHECK(heardTracks(p) == (1u << 6));

    const Project one = soloedProject(p, 1);
    for (int t = 0; t < kTracks; ++t) {
        CHECK_FALSE(one.strips[size_t(t)].solo);
        CHECK(one.strips[size_t(t)].mute == (t != 1));
    }
    CHECK(heardTracks(one) == (1u << 1));
}
