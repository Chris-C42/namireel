// SPDX-License-Identifier: GPL-3.0-or-later
// The phrase looper in the engine (audio/performer_phrase.cpp): recorded from live notes, played by
// each key from its own note on the tape's grid, round loops and through stops, moved by the chord
// lane, let go at once or at its end, and with nothing allocated.
#include <algorithm>
#include <cmath>
#include <vector>

#include "doctest.h"

#include "audio/engine.h"
#include "fakes.h"
#include "model/music.h"
#include "model/phrase.h"

using namespace nr;
using namespace nrtest;

namespace {

constexpr int64_t kFpt = 25;   // frames a tick at 120
constexpr int32_t kBar = 4 * kPPQ;

PhrasePtr phraseOf(std::vector<PlayedPhrase::Note> notes) {
    PlayedPhrase p;
    for (const PlayedPhrase::Note& n : notes) p.notes[p.count++] = n;
    return std::make_shared<Phrase>(makePhrase(p, 0, kScaleMajor, kBar));
}

// Four quarters: C E G E, each an eighth long, played a little unevenly; a bar.
PhrasePtr fourNotes() {
    return phraseOf({{0, 480, 60, 100}, {975, 1450, 64, 90}, {1900, 2400, 67, 80}, {2890, 3300, 64, 70}});
}

struct Rig {
    TakeStore takes;
    Project p = emptyProject();
    AudioEngine e{fakeRegistry()};
    FakeSine* sine = nullptr;

    explicit Rig(PhrasePtr phrase = fourNotes(), bool on = true) {
        giveSine(p, 0);
        p.phrases[0].take[0] = phrase;
        p.sounds[0].perform.phrase = on;
        send();
        runEngine(e, kBlock * 4);
        sine = FakeSine::instances().back();
        drain();
    }
    void send() {
        e.setSnapshot(makeSnapshot(p, takes));
        e.setPerform(0, p.sounds[0].perform);
    }
    void chord(int degree, int64_t start, int64_t length) {
        ChordEvent c;
        c.start = start;
        c.length = length;
        c.chord.degree = int8_t(degree);
        arrangementOf(p).chords.push_back(c);
    }
    std::vector<EngineEvent> drain() {
        std::vector<EngineEvent> out;
        EngineEvent ev;
        while (e.pollEvent(ev)) out.push_back(ev);
        return out;
    }
    std::vector<EngineEvent> ons() {
        std::vector<EngineEvent> out;
        for (const EngineEvent& ev : drain())
            if (ev.type == EngineEventType::NoteOn) out.push_back(ev);
        return out;
    }
    void hold(std::vector<int> notes, bool strike) { e.performNotes(0, notes.data(), int(notes.size()), 0.8f, strike); }
    void letGo() { e.performNotes(0, nullptr, 0, 0.f, false); }
    int sounding() const {
        int on[128] = {};
        for (int i = 0; i < sine->log.count; ++i) {
            if (sine->log.e[i].kind == Logged::On) on[sine->log.e[i].note] = 1;
            if (sine->log.e[i].kind == Logged::Off) on[sine->log.e[i].note] = 0;
        }
        int n = 0;
        for (int v : on) n += v;
        return n;
    }
};

std::vector<int> pitches(const std::vector<EngineEvent>& ons) {
    std::vector<int> out;
    for (const EngineEvent& e : ons) out.push_back(e.note);
    return out;
}

}  // namespace

TEST_CASE("phrase: a key plays it from its own note, over and over, on the tape's grid") {
    Rig rig;
    rig.e.play();
    runEngine(rig.e, 6400);   // tick 256: just past a sixteenth
    rig.drain();
    rig.hold({62}, true);     // D
    runEngine(rig.e, 2 * kBar * kFpt - 3200);
    const std::vector<EngineEvent> ons = rig.ons();
    REQUIRE(ons.size() == 8);
    CHECK(pitches(ons) == std::vector<int>{62, 65, 69, 65, 62, 65, 69, 65});   // D F A F
    CHECK_FALSE(ons[0].onGrid);   // the strike is the player's
    for (size_t i = 1; i < 8; ++i) {
        CAPTURE(i);
        CHECK(ons[i].onGrid);
        CHECK(ons[i].tick == 240 + 960 * (int64_t)i);   // from the sixteenth nearest the strike, snapped
        // Heard no more than a block after it.
        CHECK(ons[i].frame - ons[i].tick * kFpt >= 0);
        CHECK(ons[i].frame - ons[i].tick * kFpt < kBlock);
    }
    rig.letGo();
    runEngine(rig.e, kBlock * 2);
    CHECK(rig.sounding() == 0);
    runEngine(rig.e, kBar * kFpt);
    CHECK(rig.ons().empty());
}

TEST_CASE("phrase: on a tape that stands still, and through its start and stop") {
    Rig rig;
    rig.hold({60}, true);
    runEngine(rig.e, 960 * kFpt + kBlock);
    CHECK(pitches(rig.ons()) == std::vector<int>{60, 64});
    rig.e.play();   // the rest goes on, on the tape's grid now
    runEngine(rig.e, 3 * 960 * kFpt + 3200);
    std::vector<EngineEvent> ons = rig.ons();
    REQUIRE(ons.size() >= 3);
    CHECK(ons[0].note == 67);
    CHECK(ons[1].note == 64);
    CHECK(ons[2].note == 60);
    for (const EngineEvent& e : ons) {
        CHECK(e.onGrid);
        CHECK(e.tick % 240 == 0);
    }
    rig.e.stop();
    runEngine(rig.e, 2 * 960 * kFpt);
    ons = rig.ons();
    CHECK(ons.size() == 2);
    CHECK_FALSE(ons[0].onGrid);
    rig.letGo();
    runEngine(rig.e, kBlock);
    CHECK(rig.sounding() == 0);
}

TEST_CASE("phrase: round a loop it goes on without a stumble") {
    Rig rig;
    Arrangement& a = arrangementOf(rig.p);
    a.loop = true;
    a.loopOut = kBar;
    rig.send();
    rig.e.play();
    rig.hold({60}, true);
    runEngine(rig.e, 6 * kBar * kFpt - 3200);
    const std::vector<EngineEvent> ons = rig.ons();
    REQUIRE(ons.size() == 24);
    for (size_t i = 0; i < ons.size(); ++i) {
        CAPTURE(i);
        CHECK(ons[i].tick == (int64_t)(i % 4) * 960);
        if (i) CHECK(ons[i].onGrid);
    }
    CHECK(rig.sounding() <= 1);
    // A jump: on, from the new place, on the grid.
    rig.e.locate(100 * kFpt);
    runEngine(rig.e, 2 * 960 * kFpt);
    for (const EngineEvent& e : rig.ons()) CHECK(e.tick % 240 == 0);
    rig.letGo();
    runEngine(rig.e, kBlock * 2);
    CHECK(rig.sounding() == 0);
}

TEST_CASE("phrase: several keys each play their own; a chord plays it once, from its root") {
    Rig rig;
    rig.e.play();
    rig.hold({60}, true);
    runEngine(rig.e, 960 * kFpt);
    rig.hold({60, 67}, false);
    runEngine(rig.e, 960 * kFpt);
    std::vector<int> got = pitches(rig.ons());
    std::sort(got.begin(), got.end());
    CHECK(got == std::vector<int>{60, 64, 67});   // C, its E, and G
    rig.hold({67}, false);   // C let go: G goes on alone
    runEngine(rig.e, 960 * kFpt);
    CHECK(pitches(rig.ons()) == std::vector<int>{71});
    rig.letGo();
    runEngine(rig.e, kBlock);
    CHECK(rig.sounding() == 0);
    rig.drain();
    // F major over C, as a voice-led chord comes: from F.
    rig.hold({60, 65, 69}, true);
    runEngine(rig.e, 2 * 960 * kFpt);
    got = pitches(rig.ons());
    REQUIRE(got.size() >= 2);
    CHECK(got[0] == 65);
    CHECK(got[1] == 69);
    rig.letGo();
    runEngine(rig.e, kBlock);
    CHECK(rig.sounding() == 0);
}

TEST_CASE("phrase: it moves with the chord lane by steps of the scale") {
    Rig rig;
    rig.chord(0, 0, 2 * kPPQ);          // I for half a bar
    rig.chord(3, 2 * kPPQ, 2 * kPPQ);   // IV: three steps up
    rig.chord(4, kBar, kBar);           // V: three down
    rig.send();
    rig.e.play();
    rig.hold({60}, true);
    runEngine(rig.e, 2 * kBar * kFpt - 3200);
    //                                              C   E  | C  A (F up three, and E's)  | V: G below
    CHECK(pitches(rig.ons()) == std::vector<int>{60, 64, 72, 69, 55, 59, 62, 59});
    rig.letGo();
    runEngine(rig.e, kBlock);
    CHECK(rig.sounding() == 0);
}

TEST_CASE("phrase: let go to play to its end, and a length and snap of its own") {
    Rig rig;
    rig.p.sounds[0].perform.phraseFinish = true;
    rig.send();
    rig.e.play();
    rig.hold({60}, true);
    runEngine(rig.e, 200 * kFpt);
    rig.letGo();
    runEngine(rig.e, 2 * kBar * kFpt);
    CHECK(pitches(rig.ons()) == std::vector<int>{60, 64, 67, 64});
    CHECK(rig.sounding() == 0);
    // Three beats long: the last note is not in it.
    rig.p.sounds[0].perform.phraseFinish = false;
    rig.p.sounds[0].perform.phraseLength = 3;
    rig.p.sounds[0].perform.phraseSnap = 0;   // as it was played
    rig.send();
    rig.e.locate(0);
    runEngine(rig.e, kBlock);
    rig.drain();
    rig.hold({60}, true);
    runEngine(rig.e, 6 * 960 * kFpt - 3200);
    const std::vector<EngineEvent> ons = rig.ons();
    CHECK(pitches(ons) == std::vector<int>{60, 64, 67, 60, 64, 67});
    if (ons.size() == 6) {
        CHECK(ons[2].tick - ons[1].tick == 925);
        CHECK(ons[4].tick - ons[1].tick == 3 * 960);
    }
    rig.letGo();
    runEngine(rig.e, kBlock);
    CHECK(rig.sounding() == 0);
}

TEST_CASE("phrase: recorded from what is played, on a still tape and a running one") {
    for (bool running : {false, true}) {
        CAPTURE(running);
        Rig rig(nullptr, false);
        if (running) rig.e.play();
        runEngine(rig.e, 7 * kBlock);
        rig.e.recordPhrase(0);
        runEngine(rig.e, 48000);   // waiting costs nothing: it begins with the first note
        const int notes[3] = {62, 65, 69};
        for (int i = 0; i < 3; ++i) {
            rig.e.noteOn(0, notes[i], 0.8f);
            runEngine(rig.e, 480 * kFpt);
            rig.e.noteOff(0, notes[i]);
            runEngine(rig.e, 480 * kFpt);
        }
        PlayedPhrase out;
        CHECK_FALSE(rig.e.pollPhrase(out));
        runEngine(rig.e, kBar * kFpt);   // a bar of rest ends it
        REQUIRE(rig.e.pollPhrase(out));
        CHECK(out.track == 0);
        REQUIRE(out.count == 3);
        for (int i = 0; i < 3; ++i) {
            CHECK(std::abs(out.notes[i].start - 960 * i) <= 3);   // to the block
            CHECK(std::abs(out.notes[i].end - 960 * i - 480) <= 3);
            CHECK(out.notes[i].pitch == notes[i]);
            CHECK(out.notes[i].velocity == 102);
        }
        CHECK_FALSE(rig.e.pollPhrase(out));
        // Ended by hand, with a note still down.
        rig.e.recordPhrase(0);
        rig.e.noteOn(0, 60, 0.8f);
        runEngine(rig.e, 480 * kFpt);
        rig.e.recordPhrase(-1);
        runEngine(rig.e, kBlock);
        REQUIRE(rig.e.pollPhrase(out));
        CHECK(out.count == 1);
        CHECK(std::abs(out.notes[0].end - 480) <= 3);
        // Four bars at the most.
        rig.e.recordPhrase(0);
        rig.e.noteOn(0, 61, 0.8f);
        runEngine(rig.e, 4 * kBar * kFpt + kBlock);
        CHECK(rig.e.pollPhrase(out));
    }
}

TEST_CASE("phrase: turned on and off under held keys, a new take under a held key, and the arpeggio") {
    Rig rig;
    rig.e.play();
    rig.hold({60}, true);
    runEngine(rig.e, 960 * kFpt);
    rig.p.sounds[0].perform.phrase = false;
    rig.send();
    runEngine(rig.e, kBlock * 2);
    CHECK(rig.sounding() == 1);   // the key itself
    rig.p.sounds[0].perform.arp = ArpMode::Up;
    rig.send();
    runEngine(rig.e, 960 * kFpt);
    rig.p.sounds[0].perform.arp = ArpMode::Off;
    rig.p.sounds[0].perform.phrase = true;
    rig.send();
    runEngine(rig.e, 960 * kFpt);
    rig.drain();
    // A shorter phrase arrives while it runs.
    rig.p.phrases[0].take[1] = phraseOf({{0, 100, 60, 100}});
    rig.p.phrases[0].now = 1;
    rig.send();
    runEngine(rig.e, 2 * kBar * kFpt);
    for (int n : pitches(rig.ons())) CHECK((n == 60 || n == 64 || n == 67));
    rig.p.phrases[0] = PhraseTakes();   // and then none
    rig.send();
    runEngine(rig.e, kBlock * 2);
    rig.letGo();
    runEngine(rig.e, kBlock * 2);
    CHECK(rig.sounding() == 0);
}

TEST_CASE("phrase: nothing on the audio thread allocates, with slop and every key down") {
    Rig rig;
    rig.p.sounds[0].perform.slop = 100;
    rig.chord(0, 0, kBar);
    rig.chord(3, kBar, kBar);
    rig.send();
    rig.e.play();
    std::vector<float> out((size_t)48000 * 4 * 2);
    rig.hold({60}, true);
    rig.hold({60, 62, 64, 65, 67, 69, 71, 72}, false);
    runEngine(rig.e, kBlock);
    const long allocs = gAudioAllocs.load(), frees = gAudioFrees.load();
    {
        AudioThreadScope audio;
        rig.e.render(out.data(), 48000 * 4, nullptr);
    }
    CHECK(gAudioAllocs.load() == allocs);
    CHECK(gAudioFrees.load() == frees);
    rig.letGo();
    runEngine(rig.e, kBlock * 2);
    CHECK(rig.sounding() == 0);
}
