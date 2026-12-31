// SPDX-License-Identifier: GPL-3.0-or-later
// The chord surface, the perform page, the performer's strums and arpeggios, and the
// progression list, through a real App and the harness. The instrument on the track is the
// test ear (fake_ear.h), which writes down every note it is given.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "doctest.h"

#include "core/slots.h"
#include "fake_drum.h"
#include "fake_ear.h"
#include "harness.h"
#include "model/chord_play.h"
#include "model/edit.h"
#include "model/fs.h"
#include "model/project_io.h"

using namespace nr;
using namespace nrtest;

namespace {

using V = std::vector<int>;

const int kTrack = 1;   // track 2

// A canvas that keeps every string drawn.
class TextCanvas : public NullCanvas {
public:
    void text(float x, float y, const char* s, Font f, float size, Color c, int align, float spacing) override {
        NullCanvas::text(x, y, s, f, size, c, align, spacing);
        texts.push_back(s ? s : "");
    }
    bool drew(const std::string& s) const { return std::find(texts.begin(), texts.end(), s) != texts.end(); }
    std::vector<std::string> texts;
};

ChordSurface& chords(Driver& d) { return d.core().desk().chords(); }
const Sound& sound(Driver& d) { return d.doc().project().sounds[kTrack]; }

void setPerform(Driver& d, const PerformSettings& p) {
    d.doc().setSoundPerform(kTrack, p);
    d.frame();
}

// Track 2 with the ear, focused, on the chord surface, the slider at PLAY. Voice leading is
// off unless asked for, so every chord is in root position and its notes are easy to check.
void setUp(Driver& d, bool lead = false) {
    // The clean machine: no wobble, so the tape's grid falls on exact frames.
    d.doc().commit("clean", setMachine(d.doc().arrangement(), "nami.clean"));
    addEar(d, kTrack);
    d.chord(Btn::Menu, Btn::R1);
    REQUIRE(d.doc().project().focusTrack == kTrack);
    d.slider(true);
    d.frame();
    d.chord(Btn::Select, Btn::R1);
    REQUIRE(sound(d).surface == PlaySurface::Chords);
    PerformSettings p;
    p.lead = lead;
    setPerform(d, p);
    d.frames(2);
    FakeEar::clear();
}

// Press a button, let a few frames pass, and give back the notes the ear holds.
V pressAndHear(Driver& d, Btn b, int frames = 4) {
    d.down(b);
    d.frames(frames);
    return FakeEar::held();
}

void letGo(Driver& d, Btn b) {
    d.up(b);
    d.frames(3);
}

std::string soundingName(Driver& d) {
    return chordName(chords(d).chord(), d.doc().arrangement().root, d.doc().arrangement().scale);
}

const Btn kButtons[8] = {Btn::Down, Btn::Left, Btn::Up, Btn::Right, Btn::B, Btn::Y, Btn::X, Btn::A};

// Frames of the tape per tick at the tape's tempo.
double framesPerTick(Driver& d) { return nr::framesPerTick(d.doc().arrangement().bpm); }

}  // namespace

TEST_CASE("chords: Select + L1 / R1 switches the focused track between keys and chords, and it is saved") {
    TempDir dir;
    {
        Driver d(dir.path);
        addEar(d, kTrack);
        d.chord(Btn::Menu, Btn::R1);
        d.slider(true);
        d.frame();
        CHECK(sound(d).surface == PlaySurface::Keys);
        const int undo = d.doc().undoDepth();
        d.chord(Btn::Select, Btn::R1);
        CHECK(sound(d).surface == PlaySurface::Chords);
        CHECK(d.studio().flash == "track 2: chords");
        CHECK(ChordSurface::on(d.studio()));
        d.chord(Btn::Select, Btn::L1);
        CHECK(sound(d).surface == PlaySurface::Keys);
        CHECK(d.studio().flash == "track 2: keys");
        CHECK(sound(d).octave == 0);   // the shoulders with Select do not move the octave
        d.chord(Btn::Select, Btn::L1);
        CHECK(sound(d).surface == PlaySurface::Chords);
        CHECK(d.doc().undoDepth() == undo);   // like the octave, not an undo step
        CHECK(d.doc().project().sounds[0].surface == PlaySurface::Keys);   // only the focused track
        d.core().saveNow();
    }
    {
        Driver d(dir.path);
        CHECK(d.doc().project().sounds[kTrack].surface == PlaySurface::Chords);
        CHECK(d.doc().project().sounds[0].surface == PlaySurface::Keys);
    }
}

TEST_CASE("chords: drum tracks keep their pads whatever the surface says") {
    TempDir dir;
    Driver d(dir.path);
    addFakes(d);
    ModuleState m;
    m.id = "test.drum";
    d.doc().setModule(kTrack, kSlotInstrument, m);
    d.doc().setSoundSurface(kTrack, PlaySurface::Chords);
    d.chord(Btn::Menu, Btn::R1);
    d.slider(true);
    d.frames(2);
    CHECK_FALSE(ChordSurface::on(d.studio()));
    FakeDrum::clearHits();
    d.tap(Btn::Down);
    REQUIRE(FakeDrum::hits().size() == 1);
    CHECK(FakeDrum::hits()[0] == 36);   // pad 1
    // Select + R1 is still the second bank there.
    d.chord(Btn::Select, Btn::R1);
    CHECK(d.core().desk().keys().padBank(kTrack) == 1);
    CHECK(d.doc().project().sounds[kTrack].surface == PlaySurface::Chords);
}

TEST_CASE("chords: each button plays its chord, in several keys and scales") {
    TempDir dir;
    Driver d(dir.path);
    setUp(d);
    struct Key {
        int root, scale;
        V roots;    // each button's root note (octave 4)
        const char* names[8];
    };
    const Key keys[] = {
        {0, kScaleMajor, {60, 62, 64, 65, 67, 69, 71, 72}, {"C", "Dm", "Em", "F", "G", "Am", "Bdim", "C"}},
        {2, kScaleMajor, {62, 64, 66, 67, 69, 71, 73, 74}, {"D", "Em", "F#m", "G", "A", "Bm", "C#dim", "D"}},
        {9, kScaleNaturalMinor, {69, 71, 72, 74, 76, 77, 79, 81}, {"Am", "Bdim", "C", "Dm", "Em", "F", "G", "Am"}},
        {9, kScaleHarmonicMinor, {69, 71, 72, 74, 76, 77, 80, 81}, {"Am", "Bdim", "Caug", "Dm", "E", "F", "G#dim", "Am"}},
    };
    for (const Key& k : keys) {
        d.doc().commit("key", setKey(d.doc().arrangement(), k.root, k.scale));
        d.frame();
        for (int b = 0; b < 8; ++b) {
            CAPTURE(k.root);
            CAPTURE(k.scale);
            CAPTURE(b);
            const V heard = pressAndHear(d, kButtons[b]);
            const Chord want = playedChord(chordButtonDegree(b, 7), ChordBend::None, 0, k.root, k.scale);
            int notes[kMaxChordNotes];
            const int n = chordNotes(want, k.root, k.scale, notes);
            CHECK(heard == V(notes, notes + n));
            CHECK(heard.front() == k.roots[size_t(b)]);
            CHECK(soundingName(d) == k.names[b]);
            CHECK(chords(d).sounding());
            letGo(d, kButtons[b]);
            CHECK(FakeEar::held().empty());
            CHECK_FALSE(chords(d).sounding());
        }
    }
}

TEST_CASE("chords: the free thumb's stick bends the chord in eight directions") {
    TempDir dir;
    Driver d(dir.path);
    setUp(d);
    const char* fromDpad[8] = {"Dm7", "Dm9", "D7", "Daug", "D", "Ddim", "Dsus4", "Dsus2"};   // button 2 (Left)
    const char* fromFace[8] = {"G7", "G9", "G7", "Gaug", "Gm", "Gdim", "Gsus4", "G6"};      // button 5 (B)
    for (int dir8 = 0; dir8 < 8; ++dir8) {
        const float a = float(dir8) * 0.7853982f;
        const float x = std::sin(a), y = std::cos(a);
        CAPTURE(dir8);
        // A D-pad chord reads the right stick.
        d.stick(true, x, y);
        d.frames(6);   // settled
        CHECK(chords(d).bend(1) == bendOfDirection(dir8));
        pressAndHear(d, Btn::Left);
        CHECK(soundingName(d) == fromDpad[dir8]);
        letGo(d, Btn::Left);
        d.stick(true, 0.f, 0.f);
        // A face-button chord reads the left one.
        d.stick(false, x, y);
        d.frames(6);
        const V heard = pressAndHear(d, Btn::B);
        CHECK(soundingName(d) == fromFace[dir8]);
        int notes[kMaxChordNotes];
        const int n = chordNotes(chords(d).chord(), 0, kScaleMajor, notes);
        CHECK(heard == V(notes, notes + n));
        letGo(d, Btn::B);
        d.stick(false, 0.f, 0.f);
        d.frames(6);
    }
    // The stick under the thumb that presses does not bend: the left stick on a D-pad chord.
    d.stick(false, 0.f, 1.f);
    d.frames(6);
    pressAndHear(d, Btn::Left);
    CHECK(soundingName(d) == "Dm");
    letGo(d, Btn::Left);
    d.stick(false, 0.f, 0.f);
    d.frames(6);
}

TEST_CASE("chords: a press while the stick is still moving waits for it to settle, and a held chord follows it") {
    TempDir dir;
    Driver d(dir.path);
    setUp(d);
    // Pushed and pressed in the same frame: the chord waits for the stick (about 60 ms).
    d.stick(true, 1.f, 0.f);
    d.down(Btn::Down);
    d.frame();
    CHECK(chords(d).waiting());
    CHECK(FakeEar::held().empty());
    d.frames(4);
    CHECK_FALSE(chords(d).waiting());
    CHECK(soundingName(d) == "C7");
    // Held, it follows the stick once the stick has settled somewhere new.
    const size_t mark = FakeEar::log().size();
    d.stick(true, 0.f, -1.f);
    d.frames(6);
    CHECK(soundingName(d) == "Cm");
    CHECK(FakeEar::held() == V({60, 63, 67}));
    // Only what changed was struck: E and Bb went, Eb came.
    CHECK(FakeEar::ons(mark).size() == 1);
    letGo(d, Btn::Down);
    d.stick(true, 0.f, 0.f);
    d.frames(6);
    // A stick that only passes through a direction does nothing to a held chord.
    pressAndHear(d, Btn::Down);
    d.stick(true, 0.f, 1.f);
    d.frame();
    d.stick(true, 0.f, 0.f);
    d.frames(6);
    CHECK(soundingName(d) == "C");
    letGo(d, Btn::Down);
}

TEST_CASE("chords: the shoulders add a 6, a 7, a major 7, and a 9, alone and together") {
    TempDir dir;
    Driver d(dir.path);
    setUp(d);
    const Btn shoulders[4] = {Btn::L1, Btn::R1, Btn::L2, Btn::R2};
    const int above[4] = {9, 10, 11, 14};
    for (int mask = 0; mask < 16; ++mask) {
        CAPTURE(mask);
        for (int i = 0; i < 4; ++i)
            if (mask & (1 << i)) d.down(shoulders[i]);
        d.frame();
        const V heard = pressAndHear(d, Btn::Up);   // E minor
        V want = {64, 67, 71};
        for (int i = 0; i < 4; ++i)
            if (mask & (1 << i)) want.push_back(64 + above[i]);
        std::sort(want.begin(), want.end());
        CHECK(heard == want);
        CHECK(chords(d).chord().extensions == shoulderExtensions(mask & 1, mask & 2, mask & 4, mask & 8));
        letGo(d, Btn::Up);
        for (int i = 0; i < 4; ++i)
            if (mask & (1 << i)) d.up(shoulders[i]);
        d.frame();
    }
    CHECK(d.studio().play);   // R2 never borrowed EDIT on the chord surface
    // Added to a chord already held, and taken off again.
    pressAndHear(d, Btn::Right);   // F
    d.down(Btn::R1);
    d.frame();
    CHECK(FakeEar::held() == V({65, 69, 72, 75}));
    CHECK(soundingName(d) == "F7");
    d.up(Btn::R1);
    d.frame();
    CHECK(FakeEar::held() == V({65, 69, 72}));
    letGo(d, Btn::Right);
    // L2 held to borrow PLAY from EDIT is not a major seventh.
    d.slider(false);
    d.frame();
    d.down(Btn::L2);
    d.frame();
    REQUIRE(d.studio().play);
    pressAndHear(d, Btn::Down);
    CHECK(FakeEar::held() == V({60, 64, 67}));
    letGo(d, Btn::Down);
    d.up(Btn::L2);
    d.frame();
}

TEST_CASE("chords: voice leading picks the closest inversion, and L3 / R3 step the voicing") {
    TempDir dir;
    Driver d(dir.path);
    setUp(d, true);
    CHECK(pressAndHear(d, Btn::Down) == V({60, 64, 67}));   // nothing before it: root position
    letGo(d, Btn::Down);
    CHECK(pressAndHear(d, Btn::Right) == V({60, 65, 69}));  // F led from C: C F A
    letGo(d, Btn::Right);
    CHECK(pressAndHear(d, Btn::B) == V({59, 62, 67}));      // G led from F: B D G
    letGo(d, Btn::B);
    CHECK(pressAndHear(d, Btn::Down) == V({60, 64, 67}));
    // R3 moves the sounding chord up a step, and the next chord leads from there.
    d.tap(Btn::R3);
    CHECK(FakeEar::held() == V({64, 67, 72}));
    d.tap(Btn::R3);
    CHECK(FakeEar::held() == V({67, 72, 76}));
    letGo(d, Btn::Down);
    CHECK(pressAndHear(d, Btn::Right) == V({69, 72, 77}));  // F near G C E: A C F
    letGo(d, Btn::Right);
    // With nothing sounding, L3 moves the last chord down: the next leads from lower.
    d.tap(Btn::L3);
    d.tap(Btn::L3);
    CHECK(pressAndHear(d, Btn::Right) == V({60, 65, 69}));
    letGo(d, Btn::Right);
    // Select + R3 / L3: the octave, kept in the sound like the keys' octave.
    d.chord(Btn::Select, Btn::R3);
    CHECK(sound(d).octave == 1);
    CHECK(pressAndHear(d, Btn::Right) == V({72, 77, 81}));
    letGo(d, Btn::Right);
    d.chord(Btn::Select, Btn::L3);
    CHECK(sound(d).octave == 0);

    // Leading off: every chord takes the voicing the clicks set, root position at first.
    PerformSettings p = sound(d).perform;
    p.lead = false;
    setPerform(d, p);
    CHECK(pressAndHear(d, Btn::B) == V({67, 71, 74}));
    letGo(d, Btn::B);
}

TEST_CASE("chords: latch holds the chord after the button is let go, until the next") {
    TempDir dir;
    Driver d(dir.path);
    setUp(d);
    d.chord(Btn::Select, Btn::Y);
    CHECK(sound(d).perform.latch);
    CHECK(d.studio().flash == "latch: on");
    d.tap(Btn::Down);
    d.frames(10);
    CHECK(FakeEar::held() == V({60, 64, 67}));
    CHECK(chords(d).latched());
    d.tap(Btn::Up);
    d.frames(2);
    CHECK(FakeEar::held() == V({64, 67, 71}));
    // The same button again strikes it again.
    const size_t mark = FakeEar::log().size();
    d.tap(Btn::Up);
    d.frames(2);
    CHECK(FakeEar::ons(mark).size() == 3);
    CHECK(FakeEar::held() == V({64, 67, 71}));
    // Latch off lets it go.
    d.chord(Btn::Select, Btn::Y);
    d.frames(2);
    CHECK_FALSE(sound(d).perform.latch);
    CHECK(FakeEar::held().empty());
    // Leaving PLAY lets a latched chord go too.
    d.chord(Btn::Select, Btn::Y);
    d.tap(Btn::Down);
    d.slider(false);
    d.frames(2);
    CHECK(FakeEar::held().empty());
}

TEST_CASE("chords: a strum starts the notes one after another, at its speed and in its direction") {
    TempDir dir;
    Driver d(dir.path);
    setUp(d);
    PerformSettings p = sound(d).perform;
    p.strum = StrumMode::Up;
    p.strumMs = 30;
    setPerform(d, p);
    const int64_t gap = 30 * kSampleRate / 1000;
    auto strummed = [&](Btn b) {
        const size_t mark = FakeEar::log().size();
        d.down(b);
        d.frames(20);
        const std::vector<EarEvent> ons = FakeEar::ons(mark);
        d.up(b);
        d.frames(3);
        return ons;
    };
    std::vector<EarEvent> ons = strummed(Btn::Down);
    REQUIRE(ons.size() == 3);
    CHECK(ons[0].note == 60);
    CHECK(ons[1].note == 64);
    CHECK(ons[2].note == 67);
    for (int i = 1; i < 3; ++i) CHECK(std::llabs(ons[size_t(i)].frame - ons[size_t(i) - 1].frame - gap) <= kBlock);

    p.strum = StrumMode::Down;
    p.strumMs = 80;
    setPerform(d, p);
    d.down(Btn::R1);
    d.frame();
    ons = strummed(Btn::B);   // G7, from the top
    d.up(Btn::R1);
    d.frame();
    REQUIRE(ons.size() == 4);
    CHECK(ons[0].note == 77);
    CHECK(ons[3].note == 67);
    for (int i = 1; i < 4; ++i)
        CHECK(std::llabs(ons[size_t(i)].frame - ons[size_t(i) - 1].frame - 80 * kSampleRate / 1000) <= kBlock);

    p.strum = StrumMode::Alternate;
    setPerform(d, p);
    ons = strummed(Btn::Down);
    REQUIRE(ons.size() == 3);
    CHECK(ons[0].note == 60);   // up first ...
    ons = strummed(Btn::Down);
    REQUIRE(ons.size() == 3);
    CHECK(ons[0].note == 67);   // ... then down

    // Let go before the strum has finished: the notes still to come never start.
    p.strum = StrumMode::Up;
    p.strumMs = 120;
    setPerform(d, p);
    const size_t mark = FakeEar::log().size();
    d.down(Btn::Down);
    d.frames(2);
    d.up(Btn::Down);
    d.frames(30);
    CHECK(FakeEar::ons(mark).size() < 3);
    CHECK(FakeEar::held().empty());
}

TEST_CASE("chords: slop makes notes a little late and a little louder or softer, the same every run") {
    std::vector<EarEvent> runs[2];
    for (int r = 0; r < 2; ++r) {
        TempDir dir;
        Driver d(dir.path);
        setUp(d);
        PerformSettings p = sound(d).perform;
        p.slop = 100;
        setPerform(d, p);
        const size_t mark = FakeEar::log().size();
        for (int i = 0; i < 4; ++i) {
            d.down(Btn::Down);
            d.frames(6);
            d.up(Btn::Down);
            d.frames(4);
        }
        runs[r] = FakeEar::ons(mark);
    }
    REQUIRE(runs[0].size() == 12);
    REQUIRE(runs[1].size() == 12);
    bool someLate = false, someVelocity = false;
    for (size_t i = 0; i < 12; ++i) {
        // The ear's clock runs on across apps, so compare from each run's first note.
        CHECK(runs[0][i].frame - runs[0][0].frame == runs[1][i].frame - runs[1][0].frame);
        CHECK(runs[0][i].velocity == runs[1][i].velocity);
        CHECK(std::fabs(runs[0][i].velocity - ChordSurface::kVelocity) <= 0.2f + 1e-4f);
        someVelocity = someVelocity || std::fabs(runs[0][i].velocity - ChordSurface::kVelocity) > 0.01f;
        if (i % 3 > 0) someLate = someLate || runs[0][i].frame != runs[0][i - (i % 3)].frame;
    }
    CHECK(someLate);
    CHECK(someVelocity);
}

TEST_CASE("chords: the arpeggio follows the tape's tempo, in each pattern") {
    TempDir dir;
    Driver d(dir.path);
    setUp(d);
    PerformSettings p = sound(d).perform;
    p.arp = ArpMode::Up;
    p.arpRate = 3;   // 1/16
    p.arpGate = 50;
    setPerform(d, p);
    const double step = 240.0 * framesPerTick(d);   // a sixteenth, in frames

    auto run = [&](Btn b, int frames) {
        const size_t mark = FakeEar::log().size();
        d.down(b);
        d.frames(frames);
        const std::vector<EarEvent> ons = FakeEar::ons(mark);
        d.up(b);
        d.frames(3);
        CHECK(FakeEar::held().empty());
        return ons;
    };
    auto notesOf = [](const std::vector<EarEvent>& ons) {
        V out;
        for (const EarEvent& e : ons) out.push_back(e.note);
        return out;
    };

    // Tape stopped: on a clock of its own at the tempo.
    std::vector<EarEvent> ons = run(Btn::Down, 60);
    REQUIRE(ons.size() >= 6);
    const int up[3] = {60, 64, 67};
    for (size_t i = 0; i < ons.size(); ++i) CHECK(ons[i].note == up[i % 3]);
    for (size_t i = 1; i < ons.size(); ++i) CHECK(std::fabs(double(ons[i].frame - ons[i - 1].frame) - step) <= kBlock);
    // The gate: each note ends half a step after it starts.
    {
        bool sawOff = false;
        for (size_t i = 0; i + 1 < FakeEar::log().size(); ++i) {
            const EarEvent& e = FakeEar::log()[i];
            if (!e.on || e.note != 64) continue;
            for (size_t j = i + 1; j < FakeEar::log().size(); ++j) {
                const EarEvent& f = FakeEar::log()[j];
                if (f.on || f.note != 64) continue;
                CHECK(std::fabs(double(f.frame - e.frame) - step * 0.5) <= kBlock);
                sawOff = true;
                break;
            }
            break;
        }
        CHECK(sawOff);
    }

    p.arp = ArpMode::Down;
    setPerform(d, p);
    CHECK(notesOf(run(Btn::Down, 40)).front() == 67);
    p.arp = ArpMode::UpDown;
    setPerform(d, p);
    ons = run(Btn::Down, 60);
    REQUIRE(ons.size() >= 7);
    CHECK(notesOf(ons)[0] == 60);
    CHECK(notesOf(ons)[1] == 64);
    CHECK(notesOf(ons)[2] == 67);
    CHECK(notesOf(ons)[3] == 64);
    CHECK(notesOf(ons)[4] == 60);
    CHECK(notesOf(ons)[5] == 64);
    p.arp = ArpMode::Random;
    setPerform(d, p);
    ons = run(Btn::Down, 120);
    REQUIRE(ons.size() >= 12);
    for (size_t i = 1; i < ons.size(); ++i) CHECK(ons[i].note != ons[i - 1].note);
    for (const EarEvent& e : ons) CHECK((e.note == 60 || e.note == 64 || e.note == 67));
    // Two octaves: the pattern goes on up into the next.
    p.arp = ArpMode::Up;
    p.arpOctaves = 2;
    setPerform(d, p);
    ons = run(Btn::Down, 90);
    REQUIRE(ons.size() >= 6);
    CHECK(notesOf(ons)[3] == 72);
    CHECK(notesOf(ons)[5] == 79);
    p.arpOctaves = 1;

    // Another rate and another tempo: an eighth at 90 BPM.
    d.doc().commit("tempo", setTempo(d.doc().arrangement(), 90.0));
    p.arpRate = 1;
    setPerform(d, p);
    ons = run(Btn::Down, 90);
    REQUIRE(ons.size() >= 3);
    for (size_t i = 1; i < ons.size(); ++i)
        CHECK(std::fabs(double(ons[i].frame - ons[i - 1].frame) - 480.0 * framesPerTick(d)) <= kBlock);

    // Tape running: on the tape's grid, at the tempo.
    d.tap(Btn::Start);
    d.frames(5);
    ons = run(Btn::Down, 120);
    REQUIRE(ons.size() >= 5);
    for (size_t i = 2; i < ons.size(); ++i)
        CHECK(std::fabs(double(ons[i].frame - ons[i - 1].frame) - 480.0 * framesPerTick(d)) <= kBlock);
    d.tap(Btn::Start);
}

TEST_CASE("chords: the arpeggio takes held keys on the keys surface, in the order they were played") {
    TempDir dir;
    Driver d(dir.path);
    setUp(d);
    d.chord(Btn::Select, Btn::L1);
    REQUIRE(sound(d).surface == PlaySurface::Keys);
    PerformSettings p = sound(d).perform;
    p.arp = ArpMode::AsPlayed;
    setPerform(d, p);
    const size_t mark = FakeEar::log().size();
    d.down(Btn::B);   // G4
    d.frame();
    d.down(Btn::Down);   // C4
    d.frames(80);
    const std::vector<EarEvent> ons = FakeEar::ons(mark);
    d.up(Btn::B);
    d.up(Btn::Down);
    d.frames(4);
    REQUIRE(ons.size() >= 4);
    CHECK(ons[0].note == 67);
    CHECK(ons[1].note == 60);
    CHECK(ons[2].note == 67);
    CHECK(ons[3].note == 60);
    CHECK(FakeEar::held().empty());
}

TEST_CASE("chords: recording with the arpeggio on keeps the notes heard, on the grid") {
    TempDir dir;
    Driver d(dir.path);
    setUp(d);
    d.doc().commit("clean", setMachine(d.doc().arrangement(), "nami.clean"));
    PerformSettings p = sound(d).perform;
    p.arp = ArpMode::UpDown;
    p.arpRate = 3;   // 1/16: 240 ticks
    p.arpGate = 50;
    setPerform(d, p);

    d.tap(Btn::F1);   // record from the start of the tape
    REQUIRE(d.core().recorder().on());
    d.frames(20);
    const size_t mark = FakeEar::log().size();
    d.down(Btn::Up);   // E minor: E G B
    d.frames(150);
    d.up(Btn::Up);
    d.frames(20);
    const std::vector<EarEvent> heard = FakeEar::ons(mark);
    d.tap(Btn::F1);
    REQUIRE_FALSE(d.core().recorder().on());
    d.tap(Btn::Start);   // stop the tape

    const TrackLane& lane = *d.doc().arrangement().tracks[kTrack];
    REQUIRE(lane.clips.size() == 1);
    const Clip& clip = *lane.clips[0];
    REQUIRE(clip.notes.size() == heard.size());
    REQUIRE(heard.size() >= 8);
    for (size_t i = 0; i < heard.size(); ++i) {
        CAPTURE(i);
        CHECK(clip.notes[i].pitch == heard[i].note);
        if (i == 0) continue;   // the strike itself is timed by the player
        // Every step after the strike is exactly on the sixteenth grid, half a step long.
        CHECK((clip.start + clip.notes[i].start) % 240 == 0);
        if (i + 1 < heard.size()) CHECK(clip.notes[i].length == 120);   // the last is cut by the release
        if (i >= 2) CHECK(clip.notes[i].start - clip.notes[i - 1].start == 240);
    }
    CHECK(std::string(d.doc().undoLabel()) == "record");

    // Played back with the arpeggio off and nobody at the buttons, it is what was heard.
    p.arp = ArpMode::Off;
    setPerform(d, p);
    d.slider(false);
    d.studio().locate(0);
    d.frames(3);
    const size_t back = FakeEar::log().size();
    d.tap(Btn::Start);
    d.frames(220);
    d.tap(Btn::Start);
    const std::vector<EarEvent> played = FakeEar::ons(back);
    REQUIRE(played.size() == heard.size());
    for (size_t i = 0; i < played.size(); ++i) CHECK(played[i].note == heard[i].note);
    for (size_t i = 2; i < played.size(); ++i)
        CHECK(std::llabs((played[i].frame - played[i - 1].frame) - (heard[i].frame - heard[i - 1].frame)) <= kBlock);
}

TEST_CASE("keep: capture, step, replace, and delete in the progression list, each one undo step") {
    TempDir dir;
    Driver d(dir.path);
    setUp(d);
    CHECK(d.doc().arrangement().progression.empty());

    d.chord(Btn::Select, Btn::A);   // nothing played yet
    CHECK(d.studio().flash == "play a chord first");
    CHECK(d.doc().arrangement().progression.empty());

    // A sounding chord, kept while it sounds (and while Select is held, the shoulders do not
    // change it).
    d.down(Btn::R1);
    d.down(Btn::Left);
    d.frames(3);
    d.chord(Btn::Select, Btn::A);
    CHECK(std::string(d.doc().undoLabel()) == "keep Dm7");
    REQUIRE(d.doc().arrangement().progression.size() == 1);
    CHECK(chordName(d.doc().arrangement().progression[0], 0, kScaleMajor) == "Dm7");
    d.up(Btn::Left);
    d.up(Btn::R1);
    d.frames(2);
    // The last chord, kept after it was let go; it goes after the place, which moves to it.
    d.tap(Btn::B);   // G
    d.chord(Btn::Select, Btn::A);
    d.tap(Btn::Down);   // C
    d.chord(Btn::Select, Btn::A);
    REQUIRE(d.doc().arrangement().progression.size() == 3);
    CHECK(chords(d).place() == 2);
    auto names = [&]() {
        std::string s;
        for (const Chord& c : d.doc().arrangement().progression) s += chordName(c, 0, kScaleMajor) + " ";
        return s;
    };
    CHECK(names() == "Dm7 G C ");

    // Step back and forth: it stops at the ends.
    d.chord(Btn::Select, Btn::Left);
    CHECK(chords(d).place() == 1);
    d.chord(Btn::Select, Btn::Left);
    d.chord(Btn::Select, Btn::Left);
    CHECK(chords(d).place() == 0);
    d.chord(Btn::Select, Btn::Right);
    CHECK(chords(d).place() == 1);

    // Play the chord at the place: Select + Down, while held.
    d.down(Btn::Select);
    d.frame();
    d.down(Btn::Down);
    d.frames(3);
    CHECK(FakeEar::held() == V({67, 71, 74}));
    d.up(Btn::Down);
    d.frames(2);
    CHECK(FakeEar::held().empty());
    d.up(Btn::Select);
    d.frame();

    // Replace the place's chord (G) with the one just played (F).
    d.tap(Btn::Right);
    d.chord(Btn::Select, Btn::X);
    CHECK(std::string(d.doc().undoLabel()) == "replace with F");
    CHECK(names() == "Dm7 F C ");

    // Delete needs the hold: a tap deletes nothing.
    d.chord(Btn::Select, Btn::B);
    CHECK(d.studio().flash == "hold to delete");
    CHECK(d.doc().arrangement().progression.size() == 3);
    d.holdChord(Btn::Select, Btn::B);
    CHECK(std::string(d.doc().undoLabel()) == "delete F");
    CHECK(names() == "Dm7 C ");
    CHECK(chords(d).place() == 1);

    // Each was one undo step, and redo puts them back.
    d.tap(Btn::F2);
    CHECK(names() == "Dm7 F C ");
    d.tap(Btn::F2);
    CHECK(names() == "Dm7 G C ");
    d.tap(Btn::F2);
    CHECK(names() == "Dm7 G ");
    d.tap(Btn::F2);
    d.tap(Btn::F2);
    CHECK(d.doc().arrangement().progression.empty());
    CHECK(chords(d).place() == 0);
    d.chord(Btn::Select, Btn::F2);
    d.chord(Btn::Select, Btn::F2);
    CHECK(names() == "Dm7 G ");
}

TEST_CASE("keep: list mode plays the list in order from any button, and a kept chord keeps its voicing and key") {
    TempDir dir;
    Driver d(dir.path);
    setUp(d, true);
    // Keep C, F (led: C F A), G (led: B D G).
    for (Btn b : {Btn::Down, Btn::Right, Btn::B}) {
        d.tap(b);
        d.chord(Btn::Select, Btn::A);
    }
    REQUIRE(d.doc().arrangement().progression.size() == 3);
    d.chord(Btn::Select, Btn::Left);
    d.chord(Btn::Select, Btn::Left);
    CHECK(chords(d).place() == 0);
    d.chord(Btn::Select, Btn::Up);
    CHECK(chords(d).listMode());
    const V want[4] = {{60, 64, 67}, {60, 65, 69}, {59, 62, 67}, {60, 64, 67}};
    const Btn any[4] = {Btn::A, Btn::Y, Btn::Down, Btn::X};
    for (int i = 0; i < 4; ++i) {
        CAPTURE(i);
        CHECK(pressAndHear(d, any[i]) == want[i]);
        CHECK(chords(d).place() == i % 3);
        letGo(d, any[i]);
    }
    // In another key the list follows: F major's I, IV, V with the same voicings.
    d.doc().commit("key", setKey(d.doc().arrangement(), 5, kScaleMajor));
    d.frame();
    d.chord(Btn::Select, Btn::Left);   // back to the start (the place is the last played)
    CHECK(pressAndHear(d, Btn::A) == V({65, 69, 72}));
    letGo(d, Btn::A);
    d.chord(Btn::Select, Btn::Up);
    CHECK_FALSE(chords(d).listMode());
    CHECK(pressAndHear(d, Btn::Left) != V({65, 69, 72}));   // a plain chord again: G minor, led
    letGo(d, Btn::Left);
}

TEST_CASE("perform page: Select held shows the track's settings, the sticks set them, R2 the second row") {
    TempDir dir;
    Driver d(dir.path);
    setUp(d);
    Desk& desk = d.core().desk();
    const int undo = d.doc().undoDepth();
    CHECK_FALSE(desk.performShowing());
    d.down(Btn::Select);
    d.frame();
    CHECK(desk.performShowing());
    // Blue (left stick, left / right) steps the strum.
    d.stick(false, 1.f, 0.f);
    d.frame();
    d.stick(false, 0.f, 0.f);
    d.frame();
    CHECK(sound(d).perform.strum == StrumMode::Up);
    // Green (left stick, up / down) moves the speed at a rate.
    d.stick(false, 0.f, 1.f);
    d.frames(30);
    d.stick(false, 0.f, 0.f);
    d.frame();
    CHECK(sound(d).perform.strumMs > 50);
    // R2 too: the arpeggio's row.
    d.down(Btn::R2);
    d.frame();
    CHECK(d.studio().play);   // R2 with Select borrows nothing
    d.stick(false, 1.f, 0.f);
    d.frame();
    d.stick(false, 0.f, 0.f);
    d.stick(true, 1.f, 0.f);   // white: octaves
    d.frame();
    d.stick(true, 0.f, 0.f);
    d.frame();
    CHECK(sound(d).perform.arp == ArpMode::Up);
    CHECK(sound(d).perform.arpOctaves == 2);
    d.up(Btn::R2);
    d.up(Btn::Select);
    d.frame();
    CHECK_FALSE(desk.performShowing());
    CHECK(d.doc().undoDepth() == undo);   // like knobs: no undo steps

    // The settings travel with the tape.
    d.core().saveNow();
    Project loaded;
    std::string text, error;
    REQUIRE(fs::readFile(fs::join(d.core().tapeDir(), kProjectFileName), &text));
    REQUIRE(projectFromJson(text, &loaded, &error));
    CHECK(loaded.sounds[kTrack].perform.arp == ArpMode::Up);
    CHECK(loaded.sounds[kTrack].perform.arpOctaves == 2);
    CHECK(loaded.sounds[kTrack].perform.strum == StrumMode::Up);
}

TEST_CASE("perform page: Select + L2 turns the arpeggio on and off, keeping its pattern, on both surfaces") {
    TempDir dir;
    Driver d(dir.path);
    setUp(d);
    REQUIRE(sound(d).perform.arp == ArpMode::Off);
    const int undo = d.doc().undoDepth();

    // Off, the rest of the arpeggio's row is drawn without its colour; the blue cell says off.
    PerformPage page;
    CHECK(page.text(d.studio(), 0, 1, 0) == "off");
    CHECK(page.cell(d.studio(), 0, 1, 1).inactive);
    CHECK(page.cell(d.studio(), 0, 1, 3).inactive);
    CHECK_FALSE(page.cell(d.studio(), 0, 1, 0).inactive);
    CHECK_FALSE(page.cell(d.studio(), 0, 0, 0).inactive);

    // The hints say what both shoulders do.
    d.down(Btn::Select);
    d.frame();
    std::vector<kit::Hint> hints;
    d.core().desk().hints(hints);
    bool l2 = false, r2 = false;
    for (const kit::Hint& h : hints) {
        if (h.keys[0].name == "L2" && h.caption == "arp on/off") l2 = !h.lit;
        if (h.keys[0].name == "R2" && h.caption == "more") r2 = true;   // a tap turns the perform page, as on the keys
    }
    CHECK(l2);
    CHECK(r2);

    // On with "up" at first, and off again.
    d.tap(Btn::L2);
    CHECK(sound(d).perform.arp == ArpMode::Up);
    CHECK(d.studio().flash == "arp up");
    CHECK_FALSE(page.cell(d.studio(), 0, 1, 1).inactive);
    CHECK(page.cell(d.studio(), 0, 0, 0).inactive);   // the strum it wins over
    d.tap(Btn::L2);
    CHECK(sound(d).perform.arp == ArpMode::Off);
    CHECK(d.studio().flash == "arp off");
    d.up(Btn::Select);
    d.frame();

    // It comes back with the pattern it last played.
    PerformSettings p = sound(d).perform;
    p.arp = ArpMode::Down;
    setPerform(d, p);
    d.chord(Btn::Select, Btn::L2);
    CHECK(sound(d).perform.arp == ArpMode::Off);
    d.chord(Btn::Select, Btn::L2);
    CHECK(sound(d).perform.arp == ArpMode::Down);
    CHECK(d.studio().flash == "arp down");
    d.chord(Btn::Select, Btn::L2);
    CHECK(sound(d).perform.arp == ArpMode::Off);
    CHECK(d.doc().undoDepth() == undo);   // like a knob

    // An L2 that turned it stays out of the chords until it is let go: no major seventh.
    d.down(Btn::Select);
    d.frame();
    d.down(Btn::L2);
    d.frame();
    d.up(Btn::Select);
    d.frame();
    CHECK(sound(d).perform.arp == ArpMode::Down);
    setPerform(d, [&] { PerformSettings q = sound(d).perform; q.arp = ArpMode::Off; return q; }());
    CHECK(pressAndHear(d, Btn::Down) == V({60, 64, 67}));
    letGo(d, Btn::Down);
    d.up(Btn::L2);
    d.frame();
    d.down(Btn::L2);   // an L2 pressed on its own is the major seventh as ever
    d.frame();
    CHECK(pressAndHear(d, Btn::Down) == V({60, 64, 67, 71}));
    letGo(d, Btn::Down);
    d.up(Btn::L2);
    d.frame();

    // The keys surface: the same, and that L2 does not sustain.
    d.chord(Btn::Select, Btn::L1);
    REQUIRE(sound(d).surface == PlaySurface::Keys);
    d.chord(Btn::Select, Btn::L2);
    CHECK(sound(d).perform.arp == ArpMode::Down);
    CHECK_FALSE(d.core().desk().keys().sustain());

    // Saved with the tape: off, the pattern it comes back with is kept.
    d.chord(Btn::Select, Btn::L2);
    REQUIRE(sound(d).perform.arp == ArpMode::Off);
    d.core().saveNow();
    Project loaded;
    std::string text, error;
    REQUIRE(fs::readFile(fs::join(d.core().tapeDir(), kProjectFileName), &text));
    CHECK(text.find("\"arpLast\"") != std::string::npos);
    REQUIRE(projectFromJson(text, &loaded, &error));
    CHECK(loaded.sounds[kTrack].perform.arp == ArpMode::Off);
    CHECK(arpComesBack(loaded.sounds[kTrack].perform) == ArpMode::Down);
}

TEST_CASE("perform page: the track's octave is its main row's orange cell, on both surfaces") {
    TempDir dir;
    Driver d(dir.path);
    setUp(d);
    PerformPage page;
    CHECK(std::string(page.cell(d.studio(), 0, 0, 3).name) == "octave");
    CHECK(page.text(d.studio(), 0, 0, 3) == "0");
    CHECK(pressAndHear(d, Btn::Down) == V({60, 64, 67}));
    letGo(d, Btn::Down);

    // Orange is the right stick's up / down: one step a push.
    d.down(Btn::Select);
    d.frame();
    d.stick(true, 0.f, 1.f);
    d.frame();
    d.stick(true, 0.f, 0.f);
    d.frame();
    CHECK(sound(d).octave == 1);
    CHECK(page.text(d.studio(), 0, 0, 3) == "+1");
    d.up(Btn::Select);
    d.frame();
    CHECK(pressAndHear(d, Btn::Down) == V({72, 76, 79}));
    letGo(d, Btn::Down);

    // A chord that sounds on (latched) follows it.
    PerformSettings p = sound(d).perform;
    p.latch = true;
    setPerform(d, p);
    d.tap(Btn::Down);
    REQUIRE(chords(d).latched());
    CHECK(FakeEar::held() == V({72, 76, 79}));
    d.down(Btn::Select);
    d.frame();
    d.stick(true, 0.f, -1.f);
    d.frame();
    d.stick(true, 0.f, 0.f);
    d.frames(3);
    CHECK(sound(d).octave == 0);
    CHECK(FakeEar::held() == V({60, 64, 67}));
    d.up(Btn::Select);
    d.frame();
    d.chord(Btn::Select, Btn::Y);   // latch off
    d.frames(2);

    // On the keys the cell is the same octave L1 / R1 move.
    d.chord(Btn::Select, Btn::L1);
    REQUIRE(sound(d).surface == PlaySurface::Keys);
    d.tap(Btn::R1);
    CHECK(sound(d).octave == 1);
    CHECK(page.text(d.studio(), 0, 0, 3) == "+1");
}

TEST_CASE("chords: L3 and R3 together switch voice leading off and on; the first click's step is taken back") {
    TempDir dir;
    Driver d(dir.path);
    setUp(d, true);
    REQUIRE(sound(d).perform.lead);
    d.tap(Btn::Down);
    const Chord before = chords(d).chord();

    d.down(Btn::L3);
    d.frame();
    CHECK(chords(d).chord().voicing == before.voicing - 1);   // a click alone steps as ever
    d.down(Btn::R3);
    d.frame();
    CHECK_FALSE(sound(d).perform.lead);
    CHECK(d.studio().flash == "voicing: fixed");
    CHECK(chords(d).chord().voicing == before.voicing);       // taken back
    d.up(Btn::L3);
    d.up(Btn::R3);
    d.frame();

    // The banner says which is on.
    TextCanvas tc;
    d.target = &tc;
    d.frame();
    d.target = &d.canvas;
    CHECK(tc.drew("FIXED VOICING"));

    // The other way round, R3 first, switches it back.
    d.down(Btn::R3);
    d.frame();
    d.down(Btn::L3);
    d.frame();
    d.up(Btn::R3);
    d.up(Btn::L3);
    d.frame();
    CHECK(sound(d).perform.lead);
    CHECK(d.studio().flash == "voicing: lead");
    CHECK(chords(d).chord().voicing == before.voicing);
    tc.texts.clear();
    d.target = &tc;
    d.frame();
    d.target = &d.canvas;
    CHECK(tc.drew("VOICE LEADING"));

    // With Select, the first click was an octave: that is taken back too.
    d.down(Btn::Select);
    d.frame();
    d.down(Btn::R3);
    d.frame();
    CHECK(sound(d).octave == 1);
    d.down(Btn::L3);
    d.frame();
    CHECK(sound(d).octave == 0);
    CHECK_FALSE(sound(d).perform.lead);
    d.up(Btn::L3);
    d.up(Btn::R3);
    d.up(Btn::Select);
    d.frame();

    // One click on its own again.
    d.tap(Btn::R3);
    CHECK(chords(d).chord().voicing == before.voicing + 1);
}

TEST_CASE("chords: the hint bar names each button's chord, and the banner names the one sounding") {
    TempDir dir;
    Driver d(dir.path);
    setUp(d);
    Studio& s = d.studio();
    kit::PlayKeys keys;
    chords(d).playKeys(s, keys);
    const char* plain[8] = {"C", "Dm", "Em", "F", "G", "Am", "Bdim", "C"};
    for (int k = 0; k < 8; ++k) CHECK(keys.names[k] == plain[k]);
    // The shoulders held change the names to what the buttons will play.
    d.down(Btn::R1);
    d.frame();
    chords(d).playKeys(s, keys);
    CHECK(keys.names[0] == "C7");
    CHECK(keys.names[1] == "Dm7");
    CHECK(keys.names[6] == "Bm7b5");
    d.up(Btn::R1);
    // So does a bend: the right stick for the D-pad's four, the left for the face buttons.
    d.stick(true, 0.f, -1.f);
    d.frames(6);
    chords(d).playKeys(s, keys);
    CHECK(keys.names[0] == "Cm");
    CHECK(keys.names[4] == "G");
    d.stick(true, 0.f, 0.f);
    d.frames(6);
    // With Select held, the diamonds say what the second layer does.
    d.down(Btn::Select);
    d.frame();
    chords(d).playKeys(s, keys);
    CHECK(keys.names[7] == "KEEP");
    CHECK(keys.names[4] == "DEL");
    std::vector<kit::Hint> hints;
    d.core().desk().hints(hints);
    CHECK(hints[0].caption == "keys");
    d.up(Btn::Select);
    d.frame();

    // The banner: the sounding chord's whole name, with its bass.
    PerformSettings p = sound(d).perform;
    p.lead = true;
    setPerform(d, p);
    d.tap(Btn::Down);
    TextCanvas tc;
    d.down(Btn::Right);   // F led from C: C F A, which is F over C
    d.frames(3);
    d.target = &tc;
    d.frame();
    d.target = &d.canvas;
    CHECK(tc.drew("F/C"));
    CHECK(tc.drew("empty"));
    d.up(Btn::Right);
    d.frame();
    d.chord(Btn::Select, Btn::A);
    tc.texts.clear();
    d.target = &tc;
    d.frame();
    d.target = &d.canvas;
    CHECK(tc.drew("1 / 1"));
    CHECK(tc.drew("F"));
}

TEST_CASE("chords: NOTES step entry writes the chord a button plays") {
    TempDir dir;
    Driver d(dir.path);
    setUp(d);
    d.chord(Btn::Menu, Btn::Left);
    REQUIRE(d.core().desk().room() == RoomId::Notes);
    d.down(Btn::R1);
    d.frame();
    d.tap(Btn::Up, 4);   // Em7, written at the cursor
    d.up(Btn::R1);
    d.frame();
    const TrackLane& lane = *d.doc().arrangement().tracks[kTrack];
    REQUIRE(lane.clips.size() == 1);
    V pitches;
    for (const Note& n : lane.clips[0]->notes) pitches.push_back(n.pitch);
    std::sort(pitches.begin(), pitches.end());
    CHECK(pitches == V({64, 67, 71, 74}));
    CHECK(std::string(d.doc().undoLabel()) == "step entry");
}

TEST_CASE("chords: the banner shows in full for a second after each change, then fades so the scene shows") {
    TempDir dir;
    Driver d(dir.path);
    setUp(d);
    Studio& s = d.studio();
    ChordSurface& cs = chords(d);
    d.frames(90);   // long after the surface was switched on
    CHECK(cs.bannerAlpha(s) == 0.f);
    TextCanvas tc;
    d.target = &tc;
    d.frame();
    d.target = &d.canvas;
    CHECK_FALSE(tc.drew("empty"));   // the list's side of the banner is not drawn

    // A strike: in full for a second, then a third of a second's fade, held chord or not.
    d.down(Btn::Down);
    d.frame();
    CHECK(cs.bannerAlpha(s) == 1.f);
    d.frames(54);    // 0.9 s
    CHECK(cs.bannerAlpha(s) == 1.f);
    d.frames(12);    // 1.1 s
    const float mid = cs.bannerAlpha(s);
    CHECK(mid > 0.f);
    CHECK(mid < 1.f);
    d.frames(20);    // 1.43 s
    CHECK(cs.bannerAlpha(s) == 0.f);
    // A bend changes the chord: it shows again.
    d.stick(true, 0.f, -1.f);
    d.frames(6);
    CHECK(cs.bannerAlpha(s) == 1.f);
    d.stick(true, 0.f, 0.f);
    d.frames(90);
    CHECK(cs.bannerAlpha(s) == 0.f);
    // So does an extension, and a voicing step.
    d.down(Btn::R1);
    d.frame();
    CHECK(cs.bannerAlpha(s) == 1.f);
    d.up(Btn::R1);
    d.frames(90);
    d.tap(Btn::L3);
    CHECK(cs.bannerAlpha(s) == 1.f);
    d.frames(90);
    d.up(Btn::Down);
    d.frame();

    // Select held: in full, however long, and a second more after it is let go.
    CHECK(cs.bannerAlpha(s) == 0.f);
    d.down(Btn::Select);
    d.frame();
    CHECK(cs.bannerAlpha(s) == 1.f);
    d.frames(120);
    CHECK(cs.bannerAlpha(s) == 1.f);
    d.up(Btn::Select);
    d.frames(50);
    CHECK(cs.bannerAlpha(s) == 1.f);
    d.frames(40);
    CHECK(cs.bannerAlpha(s) == 0.f);

    // What it costs to draw: in full, fading, gone. No frame allocates for it.
    auto cost = [&](int frames, long* allocs) {
        StatCanvas stat;
        d.target = &stat;
        long a = 0;
        for (int i = 0; i < frames; ++i) {
            d.frame();
            a += d.drawAllocs;
        }
        d.target = &d.canvas;
        *allocs = a;
        return double(stat.total.leanCalls + stat.total.texts) / double(frames);
    };
    long allocs[3] = {};
    d.down(Btn::Right);
    d.frame();
    const double full = cost(20, &allocs[0]);
    d.frames(43);
    REQUIRE(cs.bannerAlpha(s) > 0.f);
    REQUIRE(cs.bannerAlpha(s) < 1.f);
    const double fading = cost(10, &allocs[1]);
    d.frames(30);
    REQUIRE(cs.bannerAlpha(s) == 0.f);
    const double gone = cost(20, &allocs[2]);
    d.up(Btn::Right);
    d.frame();
    std::printf("[drawcost] chord surface, PLAY: banner in full %.0f, fading %.0f, gone %.0f draw calls a frame;"
                " heap allocations %.2f, %.2f, %.2f a frame\n",
                full, fading, gone, double(allocs[0]) / 20.0, double(allocs[1]) / 10.0, double(allocs[2]) / 20.0);
    CHECK(gone < full);
    CHECK(fading <= full * 1.25);
    // The same few the rest of the screen makes now and then, whatever the banner does.
    CHECK(double(allocs[1]) / 10.0 <= 0.2);
    CHECK(double(allocs[2]) / 20.0 <= 0.2);
}

TEST_CASE("chords: drawing the chord surface stays light") {
    TempDir dir;
    Driver d(dir.path);
    setUp(d);
    for (Btn b : {Btn::Down, Btn::Right, Btn::B}) {
        d.tap(b);
        d.chord(Btn::Select, Btn::A);
    }
    d.down(Btn::Up);
    d.frames(30);
    StatCanvas stat;
    d.target = &stat;
    long draws = 0;
    for (int i = 0; i < 20; ++i) {
        d.frame();
        draws += d.drawAllocs;
    }
    d.target = &d.canvas;
    d.up(Btn::Up);
    d.frame();
    const double calls = double(stat.total.leanCalls + stat.total.texts) / 20.0;
    std::printf("[drawcost] chord surface, PLAY: %.0f draw calls, %.1f heap allocations a frame\n", calls,
                double(draws) / 20.0);
    CHECK(calls < 400.0);
    CHECK(double(draws) / 20.0 < 12.0);
}
