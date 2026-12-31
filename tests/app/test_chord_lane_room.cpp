// SPDX-License-Identifier: GPL-3.0-or-later
// Wave 12's chords through the buttons: the lane in TAPE, chords recorded to it, a clip that
// follows it (what is heard, what is recorded over it), the clip's settings on Select + R2, and the
// clock face. The instrument on track 2 is the test ear (fake_ear.h).
#include <algorithm>
#include <string>
#include <vector>

#include "doctest.h"

#include "app/storage.h"
#include "core/slots.h"
#include "fake_drum.h"
#include "fake_ear.h"
#include "harness.h"
#include "model/chord_follow.h"
#include "model/chord_play.h"
#include "model/compare.h"
#include "ui/rooms/notes_room.h"
#include "ui/rooms/tape_room.h"

using namespace nr;
using namespace nrtest;

namespace {

using V = std::vector<int>;
const int64_t kBar = 4 * kPPQ;
const int64_t kBarFrames = kBar * 30;   // at 100 BPM: a bar is 144 driver frames

TapeRoom& toTape(Driver& d) {
    d.chord(Btn::Menu, Btn::Right);
    REQUIRE(d.core().desk().room() == RoomId::Tape);
    return static_cast<TapeRoom&>(d.core().desk().roomAt(RoomId::Tape));
}

void at(Driver& d, int64_t tick) {
    d.studio().locate(d.studio().frameAtTick(tick));
    d.frames(2);
}

void push(Driver& d, bool right, float x, float y) {
    d.stick(right, x, y);
    d.frames(2);
    d.stick(right, 0.f, 0.f);
    d.frames(3);
}

Chord on(int degree) {
    Chord c;
    c.degree = int8_t(degree);
    return c;
}

std::string lane(Driver& d) {
    const Arrangement& a = d.doc().arrangement();
    std::string s;
    char name[32];
    for (const ChordEvent& e : a.chords) {
        if (!s.empty()) s += " ";
        char buf[64];
        std::snprintf(buf, sizeof buf, "%s:%g-%g", fullChordName(e.chord, a.root, a.scale, name, sizeof name),
                      double(e.start) / double(kBar), double(e.start + e.length) / double(kBar));
        s += buf;
    }
    return s;
}

void layChord(Driver& d, int bar, int bars, const Chord& c) {
    ChordEvent e;
    e.start = bar * kBar;
    e.length = bars * kBar;
    e.chord = c;
    REQUIRE(d.doc().commit("chord", insertChordEvent(d.doc().arrangement(), e)));
}

uint32_t layClip(Driver& d, int track, int bar, int bars, const V& pitches) {
    Clip c;
    c.id = d.doc().newId();
    c.start = bar * kBar;
    c.length = bars * kBar;
    for (size_t i = 0; i < pitches.size(); ++i) {
        Note n;
        n.start = int32_t(i) * kPPQ;
        n.length = 400;
        n.pitch = uint8_t(pitches[i]);
        c.notes.push_back(n);
    }
    REQUIRE(d.doc().commit("clip", insertClip(d.doc().arrangement(), track, c, d.doc())));
    return c.id;
}

const Clip& clip(Driver& d, uint32_t id) {
    const ClipHit hit = clipById(d.doc().arrangement(), id);
    REQUIRE(hit);
    return *d.doc().arrangement().tracks[size_t(hit.track)]->clips[size_t(hit.index)];
}

// Track 2, the ear, on the chord surface with fixed voicings; the slider at PLAY.
void chordTrack(Driver& d) {
    d.doc().commit("clean", setMachine(d.doc().arrangement(), "nami.clean"));
    addEar(d, 1);
    d.chord(Btn::Menu, Btn::R1);
    REQUIRE(d.doc().project().focusTrack == 1);
    d.doc().setSoundSurface(1, PlaySurface::Chords);
    PerformSettings p;
    p.lead = false;
    d.doc().setSoundPerform(1, p);
    d.slider(true);
    d.frames(2);
    d.studio().prefs.recordAs = RecordAs::Chords;
    d.core().setOutputLatency(0);
}

V pitchesOn(size_t from = 0) {
    V out;
    for (const EarEvent& e : FakeEar::ons(from)) out.push_back(e.note);
    return out;
}

}  // namespace

TEST_CASE("chord lane: up from track 1 reaches it; A places the key's chords, green picks them") {
    TempDir dir;
    Driver d(dir.path);
    TapeRoom& room = toTape(d);
    at(d, 0);
    CHECK_FALSE(room.onLane());
    d.tap(Btn::Up);
    CHECK(room.onLane());
    CHECK(d.doc().project().focusTrack == 0);
    d.tap(Btn::Up);
    CHECK(room.onLane());

    d.tap(Btn::A);
    CHECK(lane(d) == "C:0-1");
    CHECK(d.studio().playheadTick() == kBar);   // on past it, ready for the next
    push(d, false, 0.f, 1.f);                   // green: C to Dm
    d.tap(Btn::A);
    CHECK(lane(d) == "C:0-1 Dm:1-2");
    CHECK(std::string(d.doc().undoLabel()) == "place Dm");
    d.tap(Btn::F2);
    CHECK(lane(d) == "C:0-1");
    d.tap(Btn::Down);
    CHECK_FALSE(room.onLane());
    CHECK(d.doc().project().focusTrack == 0);
}

TEST_CASE("chord lane: the kept list goes down in its order, as far as the next chord") {
    TempDir dir;
    Driver d(dir.path);
    d.doc().commit("list", setProgression(d.doc().arrangement(), {on(5), on(3), on(4)}));
    layChord(d, 2, 1, on(0));
    toTape(d);
    d.studio().zoomBars = 4;   // the grid is a beat
    at(d, 0);
    d.tap(Btn::Up);
    d.tap(Btn::A);
    d.tap(Btn::Right);         // a beat on
    d.tap(Btn::A);
    CHECK(lane(d) == "Am:0-1 F:1.25-2 C:2-3");
}

TEST_CASE("chord lane: change, length, split, copy, lift, and drop, each one undo step") {
    TempDir dir;
    Driver d(dir.path);
    layChord(d, 0, 1, on(0));
    layChord(d, 1, 2, on(3));
    TapeRoom& room = toTape(d);
    at(d, kBar);
    d.tap(Btn::Up);

    // A held stick walks the list; the whole turn is one step.
    const int depth = d.doc().undoDepth();
    d.stick(false, 0.f, 1.f);
    d.frames(40);
    d.stick(false, 0.f, 0.f);
    d.frames(3);
    CHECK(lane(d) == "C:0-1 Bdim:1-3");
    CHECK(d.doc().undoDepth() == depth + 1);
    push(d, false, 0.f, -1.f);
    CHECK(lane(d) == "C:0-1 Am:1-3");
    d.tap(Btn::F2);
    d.tap(Btn::F2);
    CHECK(lane(d) == "C:0-1 F:1-3");

    push(d, true, 1.f, 0.f);   // white: a bar longer
    CHECK(lane(d) == "C:0-1 F:1-4");
    push(d, true, -1.f, 0.f);
    push(d, true, -1.f, 0.f);
    CHECK(lane(d) == "C:0-1 F:1-2");
    push(d, true, -1.f, 0.f);  // never less than a grid step
    CHECK(lane(d) == "C:0-1 F:1-2");
    push(d, true, 1.f, 0.f);

    at(d, 2 * kBar);
    d.tap(Btn::X);
    CHECK(lane(d) == "C:0-1 F:1-2 F:2-3");
    d.tap(Btn::Y);
    CHECK(room.chordsInHand().events.size() == 1);
    CHECK(room.clipboard().empty());
    at(d, 0);
    d.chord(Btn::Select, Btn::Y);   // in the way: a tap refuses
    CHECK(lane(d) == "C:0-1 F:1-2 F:2-3");
    d.holdChord(Btn::Select, Btn::Y);
    CHECK(lane(d) == "F:0-1 F:1-2 F:2-3");
    at(d, kBar);
    d.hold(Btn::B);
    CHECK(lane(d) == "F:0-1 F:2-3");
    CHECK(std::string(d.doc().undoLabel()) == "lift F");
}

TEST_CASE("chord lane: a selection takes the lane and the tracks together") {
    TempDir dir;
    Driver d(dir.path);
    layChord(d, 0, 1, on(0));
    layChord(d, 1, 1, on(3));
    layClip(d, 0, 0, 2, {60, 62, 64, 65, 67});
    TapeRoom& room = toTape(d);
    at(d, 0);
    d.tap(Btn::Up);
    d.down(Btn::Select);
    d.frame();
    d.tap(Btn::Right);
    d.tap(Btn::Right);
    CHECK(d.studio().tapeSel.on);
    CHECK(d.studio().tapeSel.chords);
    CHECK_FALSE(d.studio().tapeSel.tracks());
    d.tap(Btn::Down);
    CHECK(d.studio().tapeSel.chords);
    CHECK(d.studio().tapeSel.tracks());
    CHECK(d.studio().tapeSel.trackTo == 0);
    d.up(Btn::Select);
    d.frame();
    d.tap(Btn::Y);
    CHECK(room.clipboard().pieces() == 1);
    CHECK(room.chordsInHand().events.size() == 2);
    at(d, 4 * kBar);
    d.chord(Btn::Select, Btn::Y);
    CHECK(lane(d) == "C:0-1 F:1-2 C:4-5 F:5-6");
    CHECK(d.doc().arrangement().tracks[0]->clips.size() == 2);
    d.tap(Btn::F2);   // one step for both
    CHECK(lane(d) == "C:0-1 F:1-2");
    CHECK(d.doc().arrangement().tracks[0]->clips.size() == 1);

    // The lane alone: A places over the selection, and over chords only when held.
    d.chord(Btn::Select, Btn::Left);
    d.tap(Btn::Select);
    CHECK_FALSE(d.studio().tapeSel.on);
    at(d, 0);
    d.tap(Btn::Up);
    d.down(Btn::Select);
    d.frame();
    d.tap(Btn::Right);
    d.tap(Btn::Right);
    d.up(Btn::Select);
    d.frame();
    d.tap(Btn::A);
    CHECK(lane(d) == "C:0-1 F:1-2");
    d.hold(Btn::A);
    CHECK(lane(d) == "C:0-2");
    d.hold(Btn::B);
    CHECK(lane(d) == "");
    CHECK(d.doc().arrangement().tracks[0]->clips.size() == 1);
}

TEST_CASE("follow: Select + R2 sets every selected clip at once, pads left alone") {
    TempDir dir;
    Driver d(dir.path);
    const uint32_t one = layClip(d, 0, 0, 1, {60}), two = layClip(d, 1, 0, 1, {60}), pads = layClip(d, 2, 0, 1, {36});
    addFakes(d);
    ModuleState drum;
    drum.id = "test.drum";
    d.doc().setModule(2, kSlotInstrument, drum);
    layChord(d, 0, 1, on(4));
    toTape(d);
    at(d, 0);
    d.down(Btn::Select);
    d.frame();
    d.tap(Btn::Down);
    d.tap(Btn::Down);
    d.up(Btn::Select);
    d.frame();
    REQUIRE(d.studio().tapeSel.on);
    const int depth = d.doc().undoDepth();
    d.down(Btn::Select);
    d.down(Btn::R2);
    d.frames(2);
    push(d, false, 1.f, 0.f);
    CHECK(clip(d, one).follow == FollowMode::Root);
    push(d, false, 1.f, 0.f);
    d.up(Btn::R2);
    d.up(Btn::Select);
    d.frames(2);
    CHECK(clip(d, one).follow == FollowMode::Close);
    CHECK(clip(d, two).follow == FollowMode::Close);
    CHECK(clip(d, two).written.chord.degree == 4);
    CHECK(clip(d, pads).follow == FollowMode::Off);
    CHECK(d.doc().undoDepth() == depth + 2);
    CHECK(d.studio().tapeSel.on);   // it was no tap of Select
    d.tap(Btn::F2);
    d.tap(Btn::F2);
    CHECK(clip(d, one).follow == FollowMode::Off);
}

TEST_CASE("follow: NOTES sets the clip under the cursor, and step entry writes what will play") {
    TempDir dir;
    Driver d(dir.path);
    d.doc().commit("clean", setMachine(d.doc().arrangement(), "nami.clean"));
    addEar(d, 1);
    d.chord(Btn::Menu, Btn::R1);
    const uint32_t id = layClip(d, 1, 0, 2, {60});
    layChord(d, 0, 1, on(0));
    layChord(d, 1, 1, on(3));
    d.chord(Btn::Menu, Btn::Left);
    NotesRoom& room = static_cast<NotesRoom&>(d.core().desk().current());
    room.setCursor(d.studio(), 0, 60);
    d.down(Btn::Select);
    d.down(Btn::R2);
    d.frames(2);
    push(d, false, 1.f, 0.f);
    CHECK(clip(d, id).follow == FollowMode::Root);
    push(d, false, 0.f, 1.f);   // green: written on the next chord, Dm
    CHECK(clip(d, id).written.chord.degree == 1);
    push(d, false, 0.f, -1.f);
    CHECK(clip(d, id).written.chord.degree == 0);
    d.up(Btn::R2);
    d.up(Btn::Select);
    d.frames(2);

    // Over the F, the second key (D) sounds D: written so that it plays a D there.
    room.setCursor(d.studio(), kBar, 60);
    d.slider(true);
    d.frames(2);
    FakeEar::clear();
    d.tap(Btn::Left);
    CHECK(pitchesOn() == V{62});
    const Clip& c = clip(d, id);
    REQUIRE(c.notes.size() == 2);
    ClipFollower f(d.doc().arrangement(), c);
    CHECK(f.pitch(c.notes[1], kBar) == 62);
    CHECK(c.notes[1].pitch != 62);

    // Placed with A, a note is heard as it will play.
    d.slider(false);
    room.setCursor(d.studio(), kBar + kPPQ, 60);
    FakeEar::clear();
    d.tap(Btn::A);
    CHECK(pitchesOn() == V{65});
}

TEST_CASE("follow: what is overdubbed on a following clip is what plays back") {
    TempDir dir;
    Driver d(dir.path);
    d.doc().commit("clean", setMachine(d.doc().arrangement(), "nami.clean"));
    d.core().setOutputLatency(0);
    addEar(d, 1);
    d.chord(Btn::Menu, Btn::R1);
    const uint32_t id = layClip(d, 1, 0, 2, {});
    layChord(d, 0, 2, on(4));   // over G
    ChordRef ref;
    d.doc().commit("follow", setFollow(d.doc().arrangement(), {id}, FollowMode::Close));
    d.doc().commit("written", setWrittenChord(d.doc().arrangement(), {id}, ref));
    d.studio().prefs.recordMode = RecordMode::Overdub;
    d.slider(true);
    at(d, 0);
    FakeEar::clear();
    d.tap(Btn::F1);
    d.frames(20);
    for (Btn b : {Btn::Down, Btn::Left, Btn::Up, Btn::Right, Btn::B, Btn::Y, Btn::X, Btn::A}) d.tap(b, 12);
    d.tap(Btn::F1);
    d.frames(4);
    d.tap(Btn::Start);
    d.frames(4);
    const V played = pitchesOn();
    REQUIRE(played.size() == 8);
    CHECK(clip(d, id).notes.size() == 8);
    CHECK(clip(d, id).follow == FollowMode::Close);
    at(d, 0);
    FakeEar::clear();
    d.tap(Btn::Start);
    d.seconds(3.0);
    d.tap(Btn::Start);
    CHECK(pitchesOn() == played);
}

TEST_CASE("record as chords: each chord on its beat, lasting until the next, one undo step") {
    TempDir dir;
    Driver d(dir.path);
    chordTrack(d);
    at(d, 0);
    d.tap(Btn::F1);
    REQUIRE(d.studio().rec.on);
    CHECK(d.studio().rec.chordLane);
    d.frames(3);
    d.down(Btn::Down);          // C, a shade late
    d.frames(130);
    d.up(Btn::Down);
    d.frames(5);
    d.down(Btn::B);             // G, a shade early for bar 2
    d.frames(80);
    d.up(Btn::B);
    d.down(Btn::Y);             // Am, near beat 3 of bar 2
    d.frames(60);
    CHECK(d.studio().rec.chords.size() == 3);
    d.up(Btn::Y);
    d.tap(Btn::F1);
    d.frames(4);
    CHECK(lane(d) == "C:0-1 G:1-1.5 Am:1.5-2");
    CHECK(d.doc().arrangement().tracks[1]->clips.empty());   // no notes
    CHECK(std::string(d.doc().undoLabel()) == "record chords");
    d.tap(Btn::Start);
    d.tap(Btn::F2);
    CHECK(lane(d) == "");
}

TEST_CASE("record as chords: bends count when they last, not as a stick is let go") {
    TempDir dir;
    Driver d(dir.path);
    chordTrack(d);
    at(d, 0);
    d.tap(Btn::F1);
    d.frames(2);
    d.stick(true, 1.f, 0.f);    // the right stick: a dominant seventh
    d.frames(6);
    d.down(Btn::Down);
    d.frames(136);
    d.stick(true, 0.f, 0.f);    // let go a moment before the button
    d.frames(5);
    d.up(Btn::Down);
    d.frames(4);
    d.down(Btn::Right);         // F at bar 2 ...
    d.frames(70);
    d.down(Btn::R1);            // ... and a seventh on it from beat 3
    d.frames(60);
    d.up(Btn::Right);
    d.up(Btn::R1);
    d.tap(Btn::F1);
    d.frames(4);
    CHECK(lane(d) == "C7:0-1 F:1-1.5 F7:1.5-2");
    d.tap(Btn::Start);
}

TEST_CASE("record as chords: loop passes layer into one step; overdub and replace") {
    TempDir dir;
    Driver d(dir.path);
    chordTrack(d);
    layChord(d, 0, 2, on(1));
    layChord(d, 2, 1, on(6));
    d.doc().commit("loop", setLoop(d.doc().arrangement(), true, 0, 2 * kBar));
    at(d, 0);
    d.tap(Btn::F1);
    d.frames(140);
    d.tap(Btn::Right, 20);      // F at bar 2, in the first pass
    d.frames(150);              // round
    CHECK(lane(d) == "Dm:0-1 F:1-2 Bdim:2-3");
    d.tap(Btn::B, 20);          // G somewhere in the second pass's first bar
    d.frames(290);
    d.tap(Btn::F1);
    d.frames(4);
    d.tap(Btn::Start);
    const std::string after = lane(d);
    CHECK(after.find("G:") != std::string::npos);
    CHECK(after.find("F:1-2") != std::string::npos);   // the first pass's chord is still there
    CHECK(after.find("Bdim:2-3") != std::string::npos);
    d.tap(Btn::F2);
    CHECK(lane(d) == "Dm:0-2 Bdim:2-3");
}

TEST_CASE("record as chords: a track of keys says so, and the choice is remembered") {
    TempDir dir;
    {
        Driver d(dir.path);
        d.studio().prefs.recordAs = RecordAs::Chords;
        d.studio().host.prefsChanged();
        d.tap(Btn::F1);
        CHECK_FALSE(d.studio().rec.on);
        CHECK(d.studio().flash.find("chords") != std::string::npos);
        CHECK(std::string(recordAsName(RecordAs::Chords)) == "chords");
    }
    Driver d(dir.path);
    d.frame();
    CHECK(d.studio().prefs.recordAs == RecordAs::Chords);
}

TEST_CASE("clock: A on a lane chord; voices turn by stick and by D-pad; the riff follows") {
    TempDir dir;
    Driver d(dir.path);
    const uint32_t id = layClip(d, 0, 0, 1, {60, 64, 67});
    d.doc().commit("follow", setFollow(d.doc().arrangement(), {id}, FollowMode::Close));
    layChord(d, 0, 1, on(0));
    toTape(d);
    at(d, 0);
    d.tap(Btn::Up);
    d.tap(Btn::A);
    ChordClock& clock = d.core().desk().clock();
    REQUIRE(clock.isOpen());
    d.frames(3);
    const int depth = d.doc().undoDepth();
    push(d, true, 1.f, 0.f);    // white: G to G sharp
    CHECK(lane(d) == "Caug:0-1");
    d.stick(true, 1.f, 0.f);    // held: it goes on
    d.frames(2);
    d.stick(true, 0.f, 0.f);
    d.frames(3);
    CHECK(lane(d) == "Am/C:0-1");
    CHECK(d.doc().undoDepth() == depth + 2);
    ClipFollower f(d.doc().arrangement(), clip(d, id));
    CHECK(f.pitch(67, 0) == 69);

    d.down(Btn::X);             // green held: an octave up, a semitone up
    d.frames(2);
    d.tap(Btn::Up);
    d.tap(Btn::Right);
    d.up(Btn::X);
    d.frames(2);
    CHECK(d.doc().arrangement().chords[0].chord.nudge[1] == 13);
    CHECK(d.doc().undoDepth() == depth + 3);
    d.chord(Btn::Select, Btn::X);
    CHECK(d.doc().arrangement().chords[0].chord.nudge[1] == 0);
    CHECK(clock.isOpen());
    // A triad has no fourth voice.
    push(d, true, 0.f, 1.f);
    CHECK(d.doc().arrangement().chords[0].chord.nudge[3] == 0);

    d.tap(Btn::Y);              // duplicate onto the empty lane after it
    CHECK(lane(d) == "Am/C:0-1 Am/C:1-2");
    push(d, true, -1.f, 0.f);
    CHECK(lane(d) == "Am/C:0-1 Caug:1-2");
    d.tap(Btn::B);
    CHECK_FALSE(clock.isOpen());
    CHECK(d.core().desk().room() == RoomId::Tape);
    CHECK(static_cast<TapeRoom&>(d.core().desk().current()).clipboard().empty());   // the clock kept its buttons
}

TEST_CASE("clock: from the kept list, Select + Up held; a tap is list mode; undo can close it") {
    TempDir dir;
    Driver d(dir.path);
    chordTrack(d);
    d.tap(Btn::Down);
    d.chord(Btn::Select, Btn::A);
    REQUIRE(d.doc().arrangement().progression.size() == 1);
    d.chord(Btn::Select, Btn::Up);
    CHECK(d.core().desk().chords().listMode());
    d.chord(Btn::Select, Btn::Up);
    CHECK_FALSE(d.core().desk().chords().listMode());
    d.holdChord(Btn::Select, Btn::Up, 40);
    ChordClock& clock = d.core().desk().clock();
    REQUIRE(clock.isOpen());
    CHECK_FALSE(d.core().desk().chords().listMode());
    d.tap(Btn::Y);
    REQUIRE(d.doc().arrangement().progression.size() == 2);
    push(d, false, 0.f, 1.f);   // green: E to F
    CHECK(chordName(d.doc().arrangement().progression[1], 0, kScaleMajor) == "Csus4");
    CHECK(chordName(d.doc().arrangement().progression[0], 0, kScaleMajor) == "C");
    CHECK(d.core().desk().chords().place() == 1);
    d.tap(Btn::Left);
    CHECK(clock.at().at == 0);
    d.tap(Btn::Right);
    d.tap(Btn::F2);
    d.tap(Btn::F2);             // the duplicate goes, and the clock with it
    CHECK(d.doc().arrangement().progression.size() == 1);
    CHECK_FALSE(clock.isOpen());

    // It plays as it was shaped, and a voicing step keeps the shape.
    Chord shaped = on(0);
    shaped.nudge[1] = 1;
    d.doc().commit("list", setProgression(d.doc().arrangement(), {shaped}));
    d.frames(2);
    FakeEar::clear();
    d.down(Btn::Select);
    d.down(Btn::Down);
    d.frames(4);
    CHECK(FakeEar::held() == V{60, 65, 67});
    d.up(Btn::Down);
    d.up(Btn::Select);
    d.frames(3);
    d.tap(Btn::R3);
    CHECK(chordName(d.core().desk().chords().chord(), 0, kScaleMajor) == "Csus4");
}

TEST_CASE("clock: another room closes it") {
    TempDir dir;
    Driver d(dir.path);
    layChord(d, 0, 1, on(0));
    toTape(d);
    at(d, 0);
    d.tap(Btn::Up);
    d.tap(Btn::A);
    REQUIRE(d.core().desk().clock().isOpen());
    d.chord(Btn::Menu, Btn::Down);
    CHECK(d.core().desk().room() == RoomId::Mix);
    CHECK_FALSE(d.core().desk().clock().isOpen());
}
