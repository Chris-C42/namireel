// SPDX-License-Identifier: GPL-3.0-or-later
// Wave 12's live part in the app: the perform page's second page, the phrase looper from arming to
// the file, the keys that show the lane's chord, and a track that plays the lane.
#include <algorithm>
#include <string>
#include <vector>

#include "doctest.h"

#include "fake_ear.h"
#include "harness.h"
#include "model/edit.h"
#include "model/fs.h"
#include "model/phrase.h"
#include "model/project_io.h"
#include "ui/rooms/desk.h"

using namespace nr;
using namespace nrtest;

namespace {

using V = std::vector<int>;
constexpr int kTrack = 1;   // track 2

const Sound& sound(Driver& d) { return d.doc().project().sounds[kTrack]; }
const PhraseTakes& phrases(Driver& d) { return d.doc().project().phrases[kTrack]; }

// Track 2 with the ear, focused, on the keys, the slider at PLAY, C major at 120 on the clean machine.
void setUp(Driver& d) {
    d.doc().commit("clean", setMachine(d.doc().arrangement(), "nami.clean"));
    d.doc().commit("tempo", setTempo(d.doc().arrangement(), 120.0));
    addEar(d, kTrack);
    d.chord(Btn::Menu, Btn::R1);
    REQUIRE(d.doc().project().focusTrack == kTrack);
    d.slider(true);
    d.frames(2);
    FakeEar::clear();
}

V onNotes() {
    V out;
    for (const EarEvent& e : FakeEar::ons()) out.push_back(e.note);
    return out;
}

// Select held and R2 tapped: the second page. Leaves Select down.
void phrasePage(Driver& d) {
    d.down(Btn::Select);
    d.frame();
    d.tap(Btn::R2);
    d.frame();
}

// One step of a cell: hue 0 blue, 1 green, 2 white, 3 orange.
void step(Driver& d, int hue, float dir) {
    const bool right = hue >= 2;
    if (hue % 2 == 0) d.stick(right, dir, 0.f);
    else d.stick(right, 0.f, dir);
    d.frame();
    d.stick(right, 0.f, 0.f);
    d.frame();
}

void playNote(Driver& d, Btn b, int frames, int rest) {
    d.down(b);
    d.frames(frames);
    d.up(b);
    d.frames(rest);
}

void putChord(Driver& d, int degree, int64_t start, int64_t length) {
    ChordEvent e;
    e.start = start;
    e.length = length;
    e.chord.degree = int8_t(degree);
    d.doc().commit("chord", insertChordEvent(d.doc().arrangement(), e));
    d.frame();
}

// Records C E G as eighths and waits for the rest that ends it.
void recordPhrase(Driver& d) {
    phrasePage(d);
    step(d, 0, 1.f);   // off to record: there is none yet
    d.up(Btn::Select);
    d.frame();
    playNote(d, Btn::Down, 12, 3);
    playNote(d, Btn::Up, 12, 3);
    playNote(d, Btn::B, 12, 3);
    d.frames(130);     // a bar's rest is 120 frames
}

}  // namespace

TEST_CASE("live: a tap of R2 turns the perform page, a hold shows its second row, letting Select go turns it back") {
    TempDir dir;
    Driver d(dir.path);
    setUp(d);
    d.down(Btn::Select);
    d.frame();
    step(d, 0, 1.f);
    CHECK(sound(d).perform.strum == StrumMode::Up);
    d.down(Btn::R2);   // held: the arpeggio's row, and no turning when it is let go
    d.frames(30);
    d.up(Btn::R2);
    d.frame();
    step(d, 0, 1.f);
    CHECK(sound(d).perform.strum == StrumMode::Down);
    d.down(Btn::R2);   // brief, but a cell was moved
    d.frame();
    step(d, 1, 1.f);
    d.up(Btn::R2);
    d.frame();
    step(d, 0, 1.f);
    CHECK(sound(d).perform.strum == StrumMode::Alternate);
    d.tap(Btn::R2);    // a tap: the second page
    d.frame();
    step(d, 2, 1.f);
    CHECK(sound(d).perform.playLane);
    step(d, 3, -1.f);
    CHECK_FALSE(sound(d).perform.marks);
    step(d, 1, 1.f);
    CHECK(sound(d).perform.phraseFinish);
    d.down(Btn::R2);
    d.frame();
    step(d, 1, 1.f);
    step(d, 2, 1.f);
    d.up(Btn::R2);
    d.frame();
    CHECK(sound(d).perform.phraseLength == 1);
    CHECK(sound(d).perform.phraseSnap == 4);
    d.up(Btn::Select);
    d.frames(2);
    d.down(Btn::Select);
    d.frame();
    step(d, 0, -1.f);
    CHECK(sound(d).perform.strum == StrumMode::Down);   // the first page again
    d.up(Btn::Select);
    d.frame();
}

TEST_CASE("live: a phrase recorded from the keys plays from each key, on one track, and is saved") {
    TempDir dir;
    Driver d(dir.path);
    setUp(d);
    recordPhrase(d);
    REQUIRE(bool(phrases(d).current()));
    CHECK(phrases(d).current()->count == 3);
    CHECK(phrases(d).current()->length == 4 * kPPQ);
    CHECK(sound(d).perform.phrase);
    CHECK(d.studio().flash == "phrase A: 1 bar, 3 notes");
    CHECK(FakeEar::held().empty());
    // D held: D F A.
    FakeEar::clear();
    d.down(Btn::Left);
    d.frames(50);
    CHECK(onNotes() == V{62, 65, 69});
    d.up(Btn::Left);
    d.frames(3);
    CHECK(FakeEar::held().empty());

    // A second one goes beside it; the first is a step away.
    phrasePage(d);
    step(d, 0, 1.f);
    d.up(Btn::Select);
    d.frame();
    playNote(d, Btn::A, 10, 2);
    d.frames(130);
    CHECK(phrases(d).now == 1);
    CHECK(phrases(d).current()->count == 1);
    phrasePage(d);
    d.down(Btn::R2);
    d.frame();
    step(d, 0, -1.f);
    d.up(Btn::R2);
    d.frame();
    CHECK(phrases(d).now == 0);
    CHECK(phrases(d).current()->count == 3);

    // Thrown away and begun again at once: the first one's notes do not come in for the second's.
    step(d, 0, 1.f);
    step(d, 0, -1.f);
    step(d, 0, -1.f);
    step(d, 0, 1.f);
    step(d, 0, 1.f);
    CHECK(d.core().desk().performPage().listening() == kTrack);
    d.frames(10);
    CHECK(d.core().desk().performPage().listening() == kTrack);
    step(d, 0, -1.f);
    d.frames(4);
    CHECK(phrases(d).now == 0);

    // Thrown away half way: nothing changes.
    step(d, 0, 1.f);
    d.up(Btn::Select);
    d.frame();
    playNote(d, Btn::Down, 10, 2);
    phrasePage(d);
    step(d, 0, -1.f);
    d.frames(2);
    step(d, 0, -1.f);
    d.frames(4);
    CHECK(bool(phrases(d).take[1]));
    CHECK_FALSE(sound(d).perform.phrase);
    d.up(Btn::Select);
    d.frame();
    d.core().saveNow();
    Project loaded;
    std::string text, error;
    REQUIRE(fs::readFile(fs::join(d.core().tapeDir(), kProjectFileName), &text));
    REQUIRE(projectFromJson(text, &loaded, &error));
    CHECK(samePhrases(loaded.phrases[kTrack], phrases(d)));
}

TEST_CASE("live: the phrase and the arpeggio, one at a time") {
    TempDir dir;
    Driver d(dir.path);
    setUp(d);
    recordPhrase(d);
    REQUIRE(sound(d).perform.phrase);
    d.chord(Btn::Select, Btn::L2);
    CHECK(sound(d).perform.arp == ArpMode::Up);
    CHECK_FALSE(sound(d).perform.phrase);
    phrasePage(d);
    step(d, 0, 1.f);
    d.up(Btn::Select);
    d.frame();
    CHECK(sound(d).perform.phrase);
    CHECK(sound(d).perform.arp == ArpMode::Off);
    CHECK(sound(d).perform.arpLast == ArpMode::Up);
}

TEST_CASE("live: F1 records what the phrase plays, as plain notes on the grid") {
    TempDir dir;
    Driver d(dir.path);
    setUp(d);
    recordPhrase(d);
    REQUIRE(sound(d).perform.phrase);
    d.tap(Btn::F1);
    d.frames(130);   // the count-in, if there is one, and a little
    d.down(Btn::Down);
    d.frames(150);
    d.up(Btn::Down);
    d.frames(3);
    d.tap(Btn::F1);
    d.frames(5);
    int notes = 0, onGrid = 0;
    for (const auto& c : d.doc().arrangement().tracks[kTrack]->clips) {
        for (const Note& n : c->notes) {
            ++notes;
            onGrid += (c->start + n.start) % 240 == 0 ? 1 : 0;
        }
    }
    CHECK(notes >= 4);
    CHECK(onGrid >= notes - 1);   // all but the strike
}

TEST_CASE("live: the keys show the notes of the lane's chord as the tape moves, unless told not to") {
    TempDir dir;
    Driver d(dir.path);
    setUp(d);
    const KeySurface& keys = d.core().desk().keys();
    uint8_t marks[8];
    auto marked = [&]() {
        keys.chordMarks(d.studio(), marks);
        V out;
        for (int k = 0; k < 8; ++k)
            if (marks[k]) out.push_back(k * 10 + marks[k]);
        return out;
    };
    CHECK(marked().empty());
    putChord(d, 0, 0, 4 * kPPQ);
    putChord(d, 3, 4 * kPPQ, 4 * kPPQ);
    // The keys are C D E F, G A B C: C major lights 1 3 5 8, its root twice.
    CHECK(marked() == V{2, 21, 41, 72});
    d.studio().locate(d.studio().frameAtTick(5 * kPPQ));
    d.frames(5);
    CHECK(marked() == V{1, 32, 51, 71});   // F A C
    d.studio().locate(d.studio().frameAtTick(9 * kPPQ));
    d.frames(5);
    CHECK(marked().empty());
    d.studio().locate(0);
    d.frames(5);
    d.tap(Btn::Start);
    d.frames(130);
    CHECK(marked() == V{1, 32, 51, 71});   // it follows the tape
    d.tap(Btn::Start);
    PerformSettings p = sound(d).perform;
    p.marks = false;
    d.doc().setSoundPerform(kTrack, p);
    d.frame();
    CHECK(marked().empty());
}

TEST_CASE("live: a track set to play the lane does, and the export reaches the lane's end") {
    TempDir dir;
    Driver d(dir.path);
    setUp(d);
    putChord(d, 0, 0, 4 * kPPQ);
    putChord(d, 4, 4 * kPPQ, 4 * kPPQ);
    phrasePage(d);
    step(d, 2, 1.f);
    d.up(Btn::Select);
    d.frame();
    REQUIRE(sound(d).perform.playLane);
    FakeEar::clear();
    d.tap(Btn::Start);
    d.frames(20);
    V held = FakeEar::held();
    std::sort(held.begin(), held.end());
    CHECK(held == V{60, 64, 67});
    d.frames(120);
    held = FakeEar::held();
    CHECK(held.size() == 3);
    CHECK(std::find(held.begin(), held.end(), 67) != held.end());
    d.tap(Btn::Start);
    d.frames(3);
    CHECK(FakeEar::held().empty());
    CHECK(projectFormatFor(d.doc().project()) == 5);
}
