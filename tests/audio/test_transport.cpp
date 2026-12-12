// SPDX-License-Identifier: GPL-3.0-or-later
// The transport and the clip sequencer: when notes start and stop, the loop, chance, ratchets,
// swing, the ends of the tape, the metronome, and the events sent back.
#include <algorithm>
#include <cmath>
#include <vector>

#include <cstdlib>

#include "doctest.h"

#include "audio/engine.h"
#include "fakes.h"

using namespace nr;
using namespace nrtest;

namespace {

std::vector<EngineEvent> drain(AudioEngine& e) {
    std::vector<EngineEvent> out;
    EngineEvent ev;
    while (e.pollEvent(ev)) out.push_back(ev);
    return out;
}

int64_t lastSound(const std::vector<float>& out) {
    for (int64_t i = (int64_t)out.size() / 2 - 1; i >= 0; --i)
        if (out[(size_t)i * 2] != 0.f || out[(size_t)i * 2 + 1] != 0.f) return i;
    return -1;
}

// The blocks at which the fake was told `kind` for `pitch` (-1: any pitch).
std::vector<long> blocksOf(const FakeSine& s, Logged::Kind kind, int pitch = -1) {
    std::vector<long> out;
    for (int i = 0; i < s.log.count; ++i)
        if (s.log.e[i].kind == kind && (pitch < 0 || s.log.e[i].note == pitch)) out.push_back(s.log.e[i].block);
    return out;
}

// One sine track with one clip from the start of the tape.
struct OneClip {
    Project p = emptyProject();
    TakeStore takes;
    Clip* clip = nullptr;
    explicit OneClip(int64_t length = 4 * 3840, double bpm = 120.0) {
        arrangementOf(p).bpm = bpm;
        giveSine(p, 0);
        clip = &addClip(p, 0, 0, length);
    }
};

}  // namespace

TEST_CASE("timing: a clip note starts at the edge of the block that holds its tick") {
    const double tempos[] = {120.0, 97.3, 201.0};
    const int32_t ticks[] = {0, 1, 137, 1000, 4801};
    for (double bpm : tempos) {
        for (int32_t tick : ticks) {
            OneClip c(9600, bpm);
            c.clip->notes.push_back(note(tick, 240));
            AudioEngine e(fakeRegistry());
            e.setSnapshot(makeSnapshot(c.p, c.takes));
            e.play();
            const int64_t want = ticksToFrames(tick, bpm);
            const int64_t wantOff = ticksToFrames(tick + 240, bpm);
            const std::vector<float> out = runEngine(e, wantOff + 4800);
            const int64_t first = firstSound(out), last = lastSound(out);
            CAPTURE(bpm);
            CAPTURE(tick);
            REQUIRE(first >= 0);
            CHECK(first <= want);
            CHECK(want - first < kBlock);
            CHECK(first % kBlock == 0);
            // The note ends within a block of its length, too.
            CHECK(last < wantOff);
            CHECK(wantOff - last <= kBlock);
        }
    }
}

TEST_CASE("timing: ratchets repeat inside the note and looped clips repeat their first part") {
    {
        OneClip c;
        Note n = note(0, 960, 60);
        n.ratchet = 4;
        c.clip->notes.push_back(n);
        AudioEngine e(fakeRegistry());
        e.setSnapshot(makeSnapshot(c.p, c.takes));
        e.play();
        runEngine(e, 30000);
        const FakeSine& s = *FakeSine::instances().at(0);
        // 240 ticks apart at 120 bpm: frames 0, 6000, 12000, 18000.
        CHECK(blocksOf(s, Logged::On, 60) == std::vector<long>{0, 93, 187, 281});
        CHECK(blocksOf(s, Logged::Off, 60) == std::vector<long>{93, 187, 281, 375});
    }
    {
        OneClip c(3840);
        c.clip->loopLength = 960;
        c.clip->notes.push_back(note(0, 100, 60));
        c.clip->notes.push_back(note(480, 100, 62));
        c.clip->notes.push_back(note(1000, 100, 70));   // outside the looped part: never heard
        AudioEngine e(fakeRegistry());
        e.setSnapshot(makeSnapshot(c.p, c.takes));
        e.play();
        runEngine(e, 96000 + 48000);
        const FakeSine& s = *FakeSine::instances().at(0);
        CHECK(blocksOf(s, Logged::On, 60) == std::vector<long>{0, 375, 750, 1125});
        CHECK(blocksOf(s, Logged::On, 62) == std::vector<long>{187, 562, 937, 1312});
        CHECK(blocksOf(s, Logged::On, 70).empty());
    }
}

TEST_CASE("timing: swing delays the off-beat sixteenths and micro timing shifts single notes") {
    OneClip c;
    arrangementOf(c.p).swing = 0.5f;   // 60 ticks
    for (int i = 0; i < 4; ++i) c.clip->notes.push_back(note(i * 240, 60, 60 + i));
    Note early = note(1920, 60, 80);
    early.micro = -100;
    Note late = note(2400, 60, 81);
    late.micro = 50;
    c.clip->notes.push_back(early);
    c.clip->notes.push_back(late);
    AudioEngine e(fakeRegistry());
    e.setSnapshot(makeSnapshot(c.p, c.takes));
    e.play();
    runEngine(e, 72000);
    const FakeSine& s = *FakeSine::instances().at(0);
    auto blockOfTick = [](double tick) { return (long)(std::llround(tick * 25.0) / kBlock); };
    CHECK(blocksOf(s, Logged::On, 60) == std::vector<long>{blockOfTick(0)});
    CHECK(blocksOf(s, Logged::On, 61) == std::vector<long>{blockOfTick(300)});   // 240 + 60
    CHECK(blocksOf(s, Logged::On, 62) == std::vector<long>{blockOfTick(480)});
    CHECK(blocksOf(s, Logged::On, 63) == std::vector<long>{blockOfTick(780)});
    CHECK(blocksOf(s, Logged::On, 80) == std::vector<long>{blockOfTick(1820)});
    CHECK(blocksOf(s, Logged::On, 81) == std::vector<long>{blockOfTick(2450)});
}

TEST_CASE("timing: overlapping, gliding, and over-long notes end when they should") {
    {
        // The same pitch twice, overlapping: the first note's end must not cut the second.
        OneClip c;
        c.clip->notes.push_back(note(0, 960, 60));
        c.clip->notes.push_back(note(480, 960, 60));
        AudioEngine e(fakeRegistry());
        e.setSnapshot(makeSnapshot(c.p, c.takes));
        e.play();
        runEngine(e, 48000);
        const FakeSine& s = *FakeSine::instances().at(0);
        CHECK(blocksOf(s, Logged::On, 60) == std::vector<long>{0, 187});
        CHECK(blocksOf(s, Logged::Off, 60) == std::vector<long>{187, 562});
    }
    {
        // A gliding note is held a little past the start of the next.
        OneClip c;
        Note a = note(0, 480, 60);
        a.glide = true;
        c.clip->notes.push_back(a);
        c.clip->notes.push_back(note(480, 480, 67));
        AudioEngine e(fakeRegistry());
        e.setSnapshot(makeSnapshot(c.p, c.takes));
        e.play();
        runEngine(e, 48000);
        const FakeSine& s = *FakeSine::instances().at(0);
        REQUIRE(blocksOf(s, Logged::On, 67).size() == 1);
        REQUIRE(blocksOf(s, Logged::Off, 60).size() == 1);
        CHECK(blocksOf(s, Logged::Off, 60)[0] > blocksOf(s, Logged::On, 67)[0]);
        CHECK(blocksOf(s, Logged::Off, 60)[0] <= blocksOf(s, Logged::On, 67)[0] + 3);
    }
    {
        // A note longer than its clip ends with the clip.
        OneClip c(480);
        c.clip->notes.push_back(note(240, 5000, 60));
        AudioEngine e(fakeRegistry());
        e.setSnapshot(makeSnapshot(c.p, c.takes));
        e.play();
        runEngine(e, 48000);
        const FakeSine& s = *FakeSine::instances().at(0);
        CHECK(blocksOf(s, Logged::On, 60) == std::vector<long>{93});
        CHECK(blocksOf(s, Logged::Off, 60) == std::vector<long>{187});
    }
}

TEST_CASE("timing: a tape running backwards plays the notes of a clip in reverse order") {
    // 120 bpm: 25 frames per tick. Two notes: 60 at ticks 960..1440, 64 at ticks 1920..2400.
    OneClip c;
    c.clip->notes.push_back(note(960, 480, 60));
    c.clip->notes.push_back(note(1920, 480, 64));
    AudioEngine e(fakeRegistry());
    e.setSnapshot(makeSnapshot(c.p, c.takes));
    e.locate(3000 * 25);                       // past both notes
    e.setTapeRate(-1.f);
    e.play();
    const std::vector<float> back = runEngine(e, 3000 * 25);   // back to the start of the tape
    const FakeSine& s = *FakeSine::instances().at(0);
    const std::vector<long> on64 = blocksOf(s, Logged::On, 64), off64 = blocksOf(s, Logged::Off, 64);
    const std::vector<long> on60 = blocksOf(s, Logged::On, 60), off60 = blocksOf(s, Logged::Off, 60);
    REQUIRE(on64.size() == 1);
    REQUIRE(off64.size() == 1);
    REQUIRE(on60.size() == 1);
    REQUIRE(off60.size() == 1);
    // The later note comes first, entered at its end (tick 2400) and let go at its start (1920).
    const long b2400 = (3000 - 2400) * 25 / kBlock, b1920 = (3000 - 1920) * 25 / kBlock;
    const long b1440 = (3000 - 1440) * 25 / kBlock, b960 = (3000 - 960) * 25 / kBlock;
    CHECK(std::labs(on64[0] - b2400) <= 1);
    CHECK(std::labs(off64[0] - b1920) <= 1);
    CHECK(std::labs(on60[0] - b1440) <= 1);
    CHECK(std::labs(off60[0] - b960) <= 1);
    CHECK(on64[0] < on60[0]);
    CHECK(firstSound(back) >= 0);
}

TEST_CASE("timing: stop and locate release sounding clip notes, and a tape entered backwards mid-note stays quiet") {
    OneClip c;
    c.clip->notes.push_back(note(0, 9000, 60));
    AudioEngine e(fakeRegistry());
    e.setSnapshot(makeSnapshot(c.p, c.takes));
    e.play();
    runEngine(e, 100 * kBlock);
    const FakeSine& s = *FakeSine::instances().at(0);
    CHECK(blocksOf(s, Logged::On, 60) == std::vector<long>{0});
    CHECK(blocksOf(s, Logged::Off, 60).empty());
    e.stop();
    runEngine(e, 10 * kBlock);
    CHECK(blocksOf(s, Logged::Off, 60) == std::vector<long>{100});

    // Locate while playing: the note at tick 0 starts again from the top and is released by the jump.
    e.locate(0);
    e.play();
    runEngine(e, 50 * kBlock);
    e.locate(96000);
    runEngine(e, 10 * kBlock);
    CHECK(blocksOf(s, Logged::On, 60) == std::vector<long>{0, 110});
    CHECK(blocksOf(s, Logged::Off, 60) == std::vector<long>{100, 160});

    // Backwards over the note's start: nothing sounds.
    e.stop();
    e.locate(4800);
    e.setTapeRate(-1.f);
    e.play();
    const std::vector<float> back = runEngine(e, 9600);
    CHECK(blocksOf(s, Logged::On, 60).size() == 2);
    CHECK(firstSound(back) == -1);

    // Turning the tape round mid-note releases it.
    e.stop();
    e.locate(0);
    e.setTapeRate(1.f);
    e.play();
    runEngine(e, 20 * kBlock);
    CHECK(blocksOf(s, Logged::On, 60).size() == 3);
    const size_t offsBefore = blocksOf(s, Logged::Off, 60).size();
    e.setTapeRate(-0.5f);
    runEngine(e, 2 * kBlock);
    CHECK(blocksOf(s, Logged::Off, 60).size() == offsBefore + 1);
}

TEST_CASE("loop: the tape wraps from loop out to loop in at the right frame") {
    TakeStore takes;
    const TakeId take = noiseTake(takes, 48000);
    Project p = emptyProject();
    Arrangement& a = arrangementOf(p);
    a.bpm = 123.0;
    a.loop = true;
    a.loopIn = 480;
    a.loopOut = 1440;
    addRegion(p, 1, take, 0, 48000);
    const int64_t li = ticksToFrames(480, 123.0), lo = ticksToFrames(1440, 123.0);
    REQUIRE(li == 11707);
    REQUIRE(lo == 35122);
    REQUIRE((lo - li) % kBlock != 0);   // the wrap falls inside a block, not on its edge

    AudioEngine e(fakeRegistry());
    e.setSnapshot(makeSnapshot(p, takes));
    e.play();
    const TakePtr data = takes.get(take);
    int64_t pos = 0;   // where the next sample should come from
    int wraps = 0;
    bool positionsRight = true, samplesRight = true;
    const int blocks = 2000;
    for (int b = 0; b < blocks; ++b) {
        const std::vector<float> out = runEngine(e, kBlock);
        for (int i = 0; i < kBlock; ++i) {
            if (pos >= lo) {
                pos -= lo - li;
                ++wraps;
            }
            // Outside the fade at the very start of the region, the tape is copied exactly.
            if (pos >= kRegionFadeFrames && out[(size_t)i * 2] != (float)data->pcm[(size_t)pos * 2] / 32768.f)
                samplesRight = false;
            ++pos;
        }
        if (pos >= lo) {
            pos -= lo - li;
            ++wraps;
        }
        if (e.tapeFrame() != pos) positionsRight = false;
    }
    CHECK(positionsRight);
    CHECK(samplesRight);
    CHECK(wraps == 4);   // 128000 frames: 35122 to the first wrap, then every 23415

    int wrapEvents = 0;
    for (const EngineEvent& ev : drain(e)) {
        if (ev.type != EngineEventType::LoopWrapped) continue;
        ++wrapEvents;
        CHECK(ev.frame == li);
        CHECK(ev.tick == 480);
    }
    CHECK(wrapEvents == wraps);
    LiveView live;
    e.readLive(live);
    CHECK(live.loopPass == (uint32_t)wraps);
    CHECK(live.playing);

    // Backwards, the tape wraps from loop in to loop out.
    e.stop();
    e.locate(li + 1000);
    e.setTapeRate(-1.f);
    e.play();
    runEngine(e, 2000);   // 31 blocks of 64 and a bit: the engine has rendered 32 blocks
    const int64_t want = li + 1000 - 32 * kBlock + (lo - li);
    CHECK(e.tapeFrame() == want);
    bool sawWrap = false;
    for (const EngineEvent& ev : drain(e))
        if (ev.type == EngineEventType::LoopWrapped && ev.frame == lo) sawWrap = true;
    CHECK(sawWrap);

    // A playhead that starts after the loop never wraps.
    e.stop();
    e.locate(lo + 500);
    e.setTapeRate(1.f);
    e.play();
    runEngine(e, 6400);
    CHECK(e.tapeFrame() == lo + 500 + 6400);
}

TEST_CASE("loop: sounding clip notes are released at the wrap and start again on the next pass") {
    Project p = emptyProject();
    TakeStore takes;
    Arrangement& a = arrangementOf(p);
    a.bpm = 123.0;
    a.loop = true;
    a.loopIn = 480;
    a.loopOut = 1440;
    giveSine(p, 0);
    addClip(p, 0, 0, 3840).notes.push_back(note(600, 3000, 60));   // rings past loop out

    AudioEngine e(fakeRegistry());
    e.setSnapshot(makeSnapshot(p, takes));
    e.play();
    const int64_t li = ticksToFrames(480, 123.0), lo = ticksToFrames(1440, 123.0);
    std::vector<long> wrapBlocks;
    int64_t pos = 0;
    for (int b = 0; b < 2000; ++b) {
        runEngine(e, kBlock);
        pos += kBlock;
        if (pos >= lo) {
            pos -= lo - li;
            wrapBlocks.push_back(b);
        }
    }
    const FakeSine& s = *FakeSine::instances().at(0);
    REQUIRE(wrapBlocks.size() == 4);
    CHECK(blocksOf(s, Logged::Off, 60) == wrapBlocks);     // each release is in a wrap block
    const std::vector<long> ons = blocksOf(s, Logged::On, 60);
    REQUIRE(ons.size() == 5);                              // once per pass
    CHECK(ons[0] == ticksToFrames(600, 123.0) / kBlock);
    for (size_t i = 1; i < ons.size(); ++i) {
        CHECK(ons[i] > wrapBlocks[i - 1]);
        if (i < wrapBlocks.size()) CHECK(ons[i] < wrapBlocks[i]);
    }
}

TEST_CASE("chance: 0 never plays, 100 always plays, and in between is decided once per pass") {
    auto build = [](Project& p) {
        Arrangement& a = arrangementOf(p);
        a.loop = true;
        a.loopIn = 0;
        a.loopOut = 3840;
        const int chance[3] = {0, 100, 50};
        for (int t = 0; t < 3; ++t) {
            giveSine(p, t);
            Clip& c = addClip(p, t, 0, 3840);
            for (int i = 0; i < 16; ++i) {
                Note n = note(i * 240, 120, 60 + i);
                n.chance = (uint8_t)chance[t];
                c.notes.push_back(n);
            }
        }
    };
    const int passes = 8;
    std::vector<int> played[2];   // track 2's note-ons as (pass * 16 + step), for two separate runs
    for (int run = 0; run < 2; ++run) {
        Project p = emptyProject();
        TakeStore takes;
        build(p);
        AudioEngine e(fakeRegistry());
        e.setSnapshot(makeSnapshot(p, takes));
        e.play();
        runEngine(e, passes * 96000);
        REQUIRE(FakeSine::instances().size() == 3);
        CHECK(FakeSine::instances()[0]->log.countOf(Logged::On) == 0);
        CHECK(FakeSine::instances()[1]->log.countOf(Logged::On) == 16 * passes);
        const FakeSine& maybe = *FakeSine::instances()[2];
        for (int i = 0; i < maybe.log.count; ++i) {
            const Logged& l = maybe.log.e[i];
            if (l.kind != Logged::On) continue;
            const int pass = (int)(l.block * kBlock / 96000);
            played[run].push_back(pass * 16 + (l.note - 60));
        }
    }
    CHECK(played[0] == played[1]);                         // the same dice every time
    const int total = (int)played[0].size();
    CHECK(total > 16 * passes / 4);
    CHECK(total < 16 * passes * 3 / 4);
    // Not the same pattern on every pass of the loop.
    bool differs = false;
    for (int pass = 1; pass < passes; ++pass) {
        for (int step = 0; step < 16; ++step) {
            const bool inFirst = std::find(played[0].begin(), played[0].end(), step) != played[0].end();
            const bool inThis = std::find(played[0].begin(), played[0].end(), pass * 16 + step) != played[0].end();
            if (inFirst != inThis) differs = true;
        }
    }
    CHECK(differs);
}

TEST_CASE("events: live notes are echoed with the track and the block's tape position") {
    Project p = emptyProject();
    TakeStore takes;
    arrangementOf(p).bpm = 110.0;
    giveSine(p, 3);
    AudioEngine e(fakeRegistry());
    e.setSnapshot(makeSnapshot(p, takes));
    e.locate(10000);
    e.play();
    runEngine(e, 10 * kBlock);
    {
        const std::vector<EngineEvent> evs = drain(e);
        REQUIRE(evs.size() == 1);
        CHECK(evs[0].type == EngineEventType::Started);
        CHECK(evs[0].frame == 10000);
    }

    e.noteOn(3, 64, 0.8f);
    e.noteOn(5, 40, 0.3f);    // a track with no instrument still echoes, so it can be recorded
    runEngine(e, kBlock);     // applied at the block that starts at 10640
    std::vector<EngineEvent> evs = drain(e);
    REQUIRE(evs.size() == 2);
    CHECK(evs[0].type == EngineEventType::NoteOn);
    CHECK(evs[0].track == 3);
    CHECK(evs[0].note == 64);
    CHECK(evs[0].velocity == doctest::Approx(0.8f));
    CHECK(evs[0].frame >= 10640);
    CHECK(evs[0].frame < 10640 + kBlock);
    CHECK(evs[0].tick == framesToTicks(evs[0].frame, 110.0));
    CHECK(evs[1].track == 5);
    CHECK(evs[1].note == 40);

    runEngine(e, 5 * kBlock + 20);   // 6 more blocks rendered; the next one starts at 10640 + 7 * 64
    e.noteOff(3, 64);
    runEngine(e, 100);
    evs = drain(e);
    REQUIRE(evs.size() == 1);
    CHECK(evs[0].type == EngineEventType::NoteOff);
    CHECK(evs[0].track == 3);
    CHECK(evs[0].note == 64);
    CHECK(evs[0].frame == 10640 + 7 * kBlock);

    const FakeSine& s = *FakeSine::instances().at(0);
    CHECK(s.log.countOf(Logged::On) == 1);
    CHECK(s.log.countOf(Logged::Off) == 1);
    CHECK(s.log.first(Logged::On)->value == doctest::Approx(0.8f));

    // Stopped: the echo carries the resting position.
    e.stop();
    runEngine(e, kBlock);
    const int64_t rest = e.tapeFrame();
    drain(e);
    e.noteOn(3, 70, 1.f);
    runEngine(e, 3 * kBlock);
    evs = drain(e);
    REQUIRE(evs.size() == 1);
    CHECK(evs[0].frame == rest);
    CHECK(e.tapeFrame() == rest);

    // Bend and modulation reach the instrument.
    e.setBend(3, 2.f);
    e.setMod(3, 0.5f);
    runEngine(e, kBlock);
    CHECK(s.log.last(Logged::Bend)->value == doctest::Approx(2.f));
    CHECK(s.log.last(Logged::Mod)->value == doctest::Approx(0.5f));
}

TEST_CASE("events: the transport stops at both ends of the tape and says so") {
    Project p = emptyProject();
    TakeStore takes;
    AudioEngine e(fakeRegistry());
    e.setSnapshot(makeSnapshot(p, takes));
    e.locate(kTapeFrames - 1000);
    e.play();
    runEngine(e, 3000);
    CHECK(e.tapeFrame() == kTapeFrames);
    CHECK_FALSE(e.playing());
    std::vector<EngineEvent> evs = drain(e);
    REQUIRE(evs.size() == 3);
    CHECK(evs[0].type == EngineEventType::Started);
    CHECK(evs[1].type == EngineEventType::ReachedEnd);
    CHECK(evs[1].frame == kTapeFrames);
    CHECK(evs[2].type == EngineEventType::Stopped);

    e.locate(500);
    e.setTapeRate(-2.f);
    e.play();
    runEngine(e, 3000);
    CHECK(e.tapeFrame() == 0);
    CHECK_FALSE(e.playing());
    evs = drain(e);
    REQUIRE(evs.size() == 3);
    CHECK(evs[1].type == EngineEventType::ReachedEnd);
    CHECK(evs[1].frame == 0);
    CHECK(evs[2].type == EngineEventType::Stopped);

    // stop() is reported once; a second stop is not news.
    e.setTapeRate(1.f);
    e.play();
    runEngine(e, kBlock);
    e.stop();
    e.stop();
    runEngine(e, kBlock);
    evs = drain(e);
    REQUIRE(evs.size() == 2);
    CHECK(evs[0].type == EngineEventType::Started);
    CHECK(evs[1].type == EngineEventType::Stopped);
    CHECK(evs[1].frame == kBlock);

    // Locating outside the tape lands on its nearest end.
    e.locate(-50);
    runEngine(e, kBlock);
    CHECK(e.tapeFrame() == 0);
    e.locate(kTapeFrames + 9);
    runEngine(e, kBlock);
    CHECK(e.tapeFrame() == kTapeFrames);
}

TEST_CASE("metronome: a click on each beat while playing, higher on the first beat of the bar") {
    Project p = emptyProject();
    TakeStore takes;
    arrangementOf(p).sigNum = 3;
    AudioEngine e(fakeRegistry());
    e.setSnapshot(makeSnapshot(p, takes));
    e.setMetronome(1.f);
    const std::vector<float> idle = runEngine(e, 4800);
    CHECK(firstSound(idle) == -1);                         // not while stopped

    e.play();
    const std::vector<float> out = runEngine(e, 4 * 24000 + 4800);
    for (int beat = 0; beat <= 4; ++beat) {
        const int64_t at = (int64_t)beat * 24000;
        CAPTURE(beat);
        CHECK(peakOf(out, at, at + 200) > 0.2f);
        CHECK(peakOf(out, at + 2000, at + 4800) == 0.f);   // short
        if (beat > 0) CHECK(peakOf(out, at - 4800, at - 1) == 0.f);
        const double hz = measureHz(out, 0, at, at + 400);
        CHECK(hz == doctest::Approx(beat % 3 == 0 ? 1760.0 : 880.0).epsilon(0.03));
    }

    e.setMetronome(0.f);
    runEngine(e, 4800);
    const std::vector<float> quiet = runEngine(e, 48000);
    CHECK(firstSound(quiet) == -1);
}

TEST_CASE("clock: modules are told the tempo, the beat, and the tape rate") {
    OneClip c;
    arrangementOf(c.p).bpm = 150.0;
    AudioEngine e(fakeRegistry());
    e.setSnapshot(makeSnapshot(c.p, c.takes));
    runEngine(e, kBlock);
    const FakeSine& s = *FakeSine::instances().at(0);
    CHECK_FALSE(s.lastClock.playing);
    e.setTapeRate(0.5f);
    e.play();
    runEngine(e, 100 * kBlock);
    CHECK(s.lastClock.playing);
    CHECK(s.lastClock.bpm == 150.0);
    CHECK(s.lastClock.tapeRate == 0.5f);
    // The last block began at tape frame 99 * 32; a beat is 19200 frames at 150 bpm.
    CHECK(s.lastClock.beat == doctest::Approx(99.0 * 32.0 / 19200.0));
}
