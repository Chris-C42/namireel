// SPDX-License-Identifier: GPL-3.0-or-later
// Makes the two demo tapes that go on a new Brick's card (packaging/demo-tapes/): "driftwood
// radio", a slow swung lo-fi piece, and "pier arcade", a brisk chip tune. Each is a short song
// with an intro, an A part, a B part, a return and an ending, markers at the sections, laid out
// as the quick start is: drums on track 1, bass on 2, chords on 3, the tune on 4 (pier arcade
// adds its kick and toms on 5).
//
// The tapes are made the way the app makes them, by the app's own code: a new tape as "new
// tape" makes it (app/storage.h), sounds from the shipped patches as the PATCH page loads them
// (ui/sound/patch.h), a sample kit from a shipped kit folder as the kit page loads it
// (ui/sound/kit_ui.h), clips and pattern clips put on the tape through the editing functions
// (model/edit.h), and the file written by the app's own writer
// (model/project_io.h). So each project.json is byte for byte what the app would save, and
// loading it and saving it again changes nothing. Everything is notes and patterns the player
// can open and edit: no audio on the tape, no takes.
//
// The music is written below as plain data: each part a list of notes by bar, sixteenth, and
// MIDI pitch, and each drum pattern a row of digits per pad (a digit is a hit's strength).
// The same program always writes the same files.
//
//   wsl-build.sh demo-tapes                       (builds this, writes the tapes, checks them)
//   nr_make_demo_tapes ASSETS OUT                  writes OUT/<name>/project.json for each tape
//   nr_make_demo_tapes ASSETS --check DIR          exit 1 unless DIR holds exactly what it would write
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "app/storage.h"
#include "engines/inst/flotsam.h"
#include "engines/inst/sample_library.h"
#include "engines/registry.h"
#include "model/document.h"
#include "model/edit.h"
#include "model/fs.h"
#include "model/music.h"
#include "model/project_io.h"
#include "model/tape_edit.h"
#include "ui/sound/kit_ui.h"
#include "ui/sound/patch.h"

using namespace nr;

namespace {

constexpr int32_t kStep = kPPQ / 4;        // a sixteenth: 240 ticks
constexpr int64_t kBar = 4 * kPPQ;         // a 4/4 bar: 3840 ticks

// One note of a part: where it starts in its bar and how long it is, in sixteenths.
struct Hit {
    int pos, len, pitch, vel;
};

// ---- building a tape ----

class Tape {
public:
    Tape(const ModuleRegistry& reg, const std::string& assets, const std::string& name) : reg_(reg), assets_(assets) {
        makeNewTape(doc_, reg_, name);
    }

    bool ok() const { return ok_; }
    const Project& project() const { return doc_.project(); }

    void song(double bpm, int root, int scale, float swing, const char* machine, float character) {
        commit("tempo", setTempo(arr(), bpm));
        commit("key", setKey(arr(), root, scale));
        commit("swing", setSwing(arr(), swing));
        commit("machine", setMachine(arr(), machine));
        commit("character", setMachineCharacter(arr(), character));
    }

    // A shipped patch on a track, as the PATCH page loads it.
    void patch(int track, const char* file) {
        Patch p;
        std::string error;
        const std::string path = fs::join(fs::join(assets_, kPatchFolder), std::string(file) + ".json");
        if (!readPatchFile(path, &p, &error)) return fail(std::string("patch ") + file + ": " + error);
        Sound s = doc_.project().sounds[size_t(track)];
        if (!applyPatch(p, reg_, &s)) return fail(std::string("patch ") + file + " needs a module this build lacks");
        doc_.setSound(track, s, p.name.c_str());
    }

    // An effect slot of a track taken from a shipped patch's slot, as its settings are there.
    ModuleState effectOf(const char* file, int slot) {
        Patch p;
        ModuleState ms;
        const std::string path = fs::join(fs::join(assets_, kPatchFolder), std::string(file) + ".json");
        if (!readPatchFile(path, &p) || !slotState(p.fx[slot], reg_, &ms)) fail(std::string("patch ") + file);
        return ms;
    }

    Sound sound(int track) const { return doc_.project().sounds[size_t(track)]; }
    void setSound(int track, const Sound& s, const char* label) { doc_.setSound(track, s, label); }
    void surface(int track, PlaySurface s) { doc_.setSoundSurface(track, s); }

    void strip(int track, float level, float pan, float sendA, float sendB) {
        Strip s = doc_.project().strips[size_t(track)];
        s.level = level;
        s.pan = pan;
        s.send[0] = sendA;
        s.send[1] = sendB;
        doc_.setStrip(track, s);
    }

    void masterLevel(float level) {
        Master m = doc_.project().master;
        m.level = level;
        doc_.setMaster(m);
    }

    // An ordinary clip, `bars` long from bar `bar` (bars count from 0).
    void clip(int track, int bar, int bars, const std::vector<Note>& notes) {
        Clip c;
        c.start = int64_t(bar) * kBar;
        c.length = int64_t(bars) * kBar;
        c.notes = notes;
        put(track, std::move(c));
    }

    // A pattern clip: a loop of `steps` sixteenths, repeated over `bars` bars from bar `bar`.
    void pattern(int track, int bar, int bars, int steps, const std::vector<Note>& notes) {
        Clip c;
        c.start = int64_t(bar) * kBar;
        c.length = int64_t(bars) * kBar;
        c.loopLength = steps * kStep;
        c.steps = uint8_t(steps);
        c.notes = notes;
        put(track, std::move(c));
    }

    void marker(int bar) { commit("marker", addMarker(arr(), int64_t(bar) * kBar)); }
    void progression(const std::vector<Chord>& chords) { commit("progression", setProgression(arr(), chords)); }

    std::string json() const { return projectToJson(doc_.project()); }

private:
    const Arrangement& arr() const { return doc_.arrangement(); }
    void commit(const char* label, ArrangementPtr next) { doc_.commit(label, std::move(next)); }
    void fail(const std::string& why) {
        std::fprintf(stderr, "nr_make_demo_tapes: %s\n", why.c_str());
        ok_ = false;
    }
    void put(int track, Clip c) {
        const int64_t start = c.start;
        const size_t notes = c.notes.size();
        commit("clip", insertClip(arr(), track, std::move(c), doc_));
        // Every clip must land whole: in its place, and with every note it was given.
        const ClipHit hit = clipAt(arr(), track, start);
        if (!hit || hit.clip->start != start || hit.clip->notes.size() != notes)
            fail("a clip on track " + std::to_string(track + 1) + " at bar " + std::to_string(start / kBar + 1) +
                 " did not go on whole");
    }

    const ModuleRegistry& reg_;
    std::string assets_;
    Document doc_;
    bool ok_ = true;
};

// ---- writing parts ----

Note note(int64_t start, int64_t length, int pitch, int vel) {
    Note n;
    n.start = int32_t(start);
    n.length = int32_t(length);
    n.pitch = uint8_t(pitch);
    n.velocity = uint8_t(vel);
    return n;
}

// The notes of one bar of a part, `bar` bars into its clip.
void bar(std::vector<Note>& out, int bar, std::initializer_list<Hit> hits) {
    for (const Hit& h : hits) out.push_back(note(int64_t(bar) * kBar + h.pos * kStep, h.len * kStep, h.pitch, h.vel));
}

// A part's notes let go `ticks` before they are written to end, so that no note runs into the
// next one: a held key is never struck again before it is let go, and a legato tune does not
// slide from note to note.
void detach(std::vector<Note>& notes, int ticks) {
    for (Note& n : notes)
        if (n.length > 2 * ticks) n.length -= ticks;
}

// A chord played by hand: its notes rolled upwards `roll` ticks apart, all let go together a
// little before the written end. `lift` is how much louder each note is than the one below
// it, so the top voice sings.
void chord(std::vector<Note>& out, int bar, int pos, int len, std::initializer_list<int> pitches, int vel, int roll = 0,
           int lift = 3) {
    const int64_t at = int64_t(bar) * kBar + pos * kStep;
    const int64_t end = at + int64_t(len) * kStep - 24;
    int i = 0;
    for (int p : pitches) {
        const int64_t s = at + int64_t(i) * roll;
        out.push_back(note(s, end - s, p, vel + i * lift));
        ++i;
    }
}

// One pad of a drum pattern, a character per step: '.' is no hit, a digit d a hit of
// velocity 30 + 10 d (so '9' is 120, '5' is 80, '1' is 40). Each hit is let go a little before
// the next step, so a pad struck on every step is never struck while it is still held.
void hits(std::vector<Note>& out, int pad, const char* row) {
    for (int s = 0; row[s] != '\0'; ++s) {
        const char ch = row[s];
        if (ch >= '0' && ch <= '9') out.push_back(note(int64_t(s) * kStep, kStep - 40, pad, 30 + 10 * (ch - '0')));
    }
}

// A pattern step's chance (percent) and ratchet (1 to 4), for every note on it.
void stepPlay(std::vector<Note>& notes, int step, int chance, int ratchet) {
    for (Note& n : notes) {
        if (n.start == step * kStep) {
            n.chance = uint8_t(chance);
            n.ratchet = uint8_t(ratchet);
        }
    }
}

Chord chordOf(int degree, int quality, int extensions) {
    Chord c;
    c.degree = int8_t(degree);
    c.quality = uint8_t(quality);
    c.extensions = uint8_t(extensions);
    return c;
}

// =========================================================================================
// "driftwood radio": F major, 82 BPM, swung. Lo-fi: rootless ninth chords on Beacon's
// electric piano, a soft Tide bass, a kalimba hook, and the boxy sample kit made dusty.
//
//   bars  1-4   intro: the chords alone, then a shaker and a rim
//   bars  5-12  A: Gm9 C9 Fmaj9 Dm9 twice; the beat, the bass, the hook (call, answer)
//   bars 13-20  B: Bbmaj9 Am11 Gm7 C9sus-C7b9 twice; a half-time beat, a dotted hook
//   bars 21-24  A again
//   bars 25-26  ending: Gm9 C13 to Fmaj9, the last hit, the chord left to ring
// =========================================================================================

namespace driftwood {

// The kit's pads (Flotsam plays notes 36..51; the shipped kits keep this order).
constexpr int kKick = 36, kSnare = 37, kHat = 38, kOpenHat = 39, kClap = 40, kLowTom = 41, kHighTom = 42, kRim = 43,
              kShaker = 47, kCymbal = 51;

// Voicings for the electric piano: rootless, a 7th and a 9th in each, the bass plays the root.
const std::initializer_list<int> kGm9 = {58, 62, 65, 69};     // Bb3 D4 F4 A4
const std::initializer_list<int> kC13 = {58, 62, 64, 69};     // Bb3 D4 E4 A4: b7 9 3 13
const std::initializer_list<int> kFmaj9 = {57, 60, 64, 67};   // A3 C4 E4 G4
const std::initializer_list<int> kDm9 = {57, 60, 64, 65};     // A3 C4 E4 F4
const std::initializer_list<int> kBbmaj9 = {57, 60, 62, 65};  // A3 C4 D4 F4
const std::initializer_list<int> kAm11 = {55, 60, 62, 64};    // G3 C4 D4 E4
const std::initializer_list<int> kC9sus = {58, 62, 65, 67};   // Bb3 D4 F4 G4
const std::initializer_list<int> kC7b9 = {58, 61, 64, 67};    // Bb3 Db4 E4 G4
const std::initializer_list<int> kGm7 = {58, 62, 65, 67};     // Bb3 D4 F4 G4: the B part's, under a Bb in the hook

// The A part's four chords on the electric piano: a dotted-quarter stab, then the "and" of
// two held to the bar's end.
void compA(std::vector<Note>& k, int b, std::initializer_list<int> v) {
    chord(k, b, 0, 5, v, 84, 14);
    chord(k, b, 6, 9, v, 72, 10);
}

// The bass under one chord of the A part: the root, the fifth on three, a step into the next.
void bassA(std::vector<Note>& n, int b, int root, int fifth, int into) {
    bar(n, b, {{0, 6, root, 100}, {8, 4, fifth, 84}, {14, 2, into, 72}});
}

// The hook's call: four bars over Gm9 C9 Fmaj9 Dm9.
void hookCall(std::vector<Note>& n, int b) {
    bar(n, b + 0, {{3, 1, 81, 82}, {4, 2, 84, 96}, {6, 4, 86, 100}, {10, 2, 84, 88}, {12, 4, 81, 92}});
    bar(n, b + 1, {{0, 6, 79, 90}, {7, 1, 81, 76}, {8, 2, 79, 86}, {10, 2, 77, 84}, {12, 4, 76, 90}});
    bar(n, b + 2, {{3, 1, 84, 82}, {4, 2, 86, 96}, {6, 4, 88, 100}, {10, 2, 86, 88}, {12, 4, 84, 92}});
    bar(n, b + 3, {{0, 6, 81, 92}, {8, 2, 77, 80}, {10, 2, 79, 84}, {12, 4, 81, 90}});
}

// The hook's answer: the call's first two bars, then down to the root and up again.
void hookAnswer(std::vector<Note>& n, int b) {
    bar(n, b + 0, {{3, 1, 81, 82}, {4, 2, 84, 96}, {6, 4, 86, 100}, {10, 2, 84, 88}, {12, 4, 81, 92}});
    bar(n, b + 1, {{0, 6, 79, 90}, {7, 1, 81, 76}, {8, 2, 79, 86}, {10, 2, 77, 84}, {12, 4, 76, 90}});
    bar(n, b + 2, {{0, 2, 84, 92}, {3, 1, 81, 78}, {4, 2, 84, 92}, {6, 4, 79, 96}, {10, 2, 81, 86}, {12, 4, 76, 90}});
    bar(n, b + 3, {{0, 8, 74, 86}, {10, 2, 77, 80}, {12, 2, 79, 84}, {14, 2, 81, 88}});
}

// The B part's hook: dotted figures (3 + 3 + 6 + 4 sixteenths) over Bbmaj9 Am11 Gm9, then the
// turn on C. `last` is the second time, which leads back to the A part.
void hookB(std::vector<Note>& n, int b, bool last) {
    bar(n, b + 0, {{0, 3, 86, 98}, {3, 3, 84, 90}, {6, 6, 81, 94}, {12, 4, 77, 86}});
    bar(n, b + 1, {{0, 3, 76, 90}, {3, 3, 79, 88}, {6, 6, 81, 94}, {12, 4, 84, 88}});
    bar(n, b + 2, {{0, 3, 86, 98}, {3, 3, 84, 90}, {6, 6, 82, 94}, {12, 4, 81, 86}});
    if (!last) bar(n, b + 3, {{0, 8, 79, 92}, {10, 2, 76, 80}, {12, 2, 79, 84}, {14, 2, 82, 86}});
    else bar(n, b + 3, {{0, 6, 79, 92}, {8, 2, 85, 84}, {10, 2, 84, 86}, {12, 2, 82, 84}, {14, 2, 79, 80}});
}

void drums(Tape& t) {
    // Intro, bars 3-4: a shaker on the sixteenths and a rim on four.
    {
        std::vector<Note> p;
        hits(p, kKick, "3...............");
        hits(p, kRim, "............5...");
        hits(p, kShaker, "4141414141414141");
        t.pattern(0, 2, 2, 16, p);
    }
    // A: two bars, the kick lazy on the "a" of two, a ghost snare, a hat that only sometimes
    // plays, a hat roll and an open hat in the second bar.
    std::vector<Note> a;
    hits(a, kKick, "8......5..6.....8.........6..5..");
    hits(a, kSnare, "....7..1....7.......7.......7...");
    hits(a, kHat, "5.3.4.3.5.3.4.315.3.4.3.5.3.4...");
    hits(a, kOpenHat, "..............................4.");
    stepPlay(a, 15, 60, 1);   // the ghost hat plays three times in five
    stepPlay(a, 22, 100, 2);  // a two-hit roll on the hat
    t.pattern(0, 4, 7, 32, a);
    // The fill at the end of a part: the toms answer the snare.
    std::vector<Note> fill;
    hits(fill, kKick, "8.........6.....");
    hits(fill, kSnare, "....7.......6.5.");
    hits(fill, kHat, "5.3.4.3.5.3.....");
    hits(fill, kHighTom, ".............5..");
    hits(fill, kLowTom, "...............6");
    stepPlay(fill, 14, 100, 2);
    t.pattern(0, 11, 1, 16, fill);
    // B: half time, the snare and a clap together on three, the rim and the shaker around them.
    {
        std::vector<Note> p;
        hits(p, kKick, "8.....5....5....");
        hits(p, kSnare, "........7.......");
        hits(p, kClap, "........4.......");
        hits(p, kRim, "....3.........2.");
        hits(p, kHat, "5.3.4.3.5.3.4.3.");
        hits(p, kShaker, ".1.1.1.1.1.1.1.1");
        t.pattern(0, 12, 7, 16, p);
    }
    t.pattern(0, 19, 1, 16, fill);
    t.pattern(0, 20, 4, 32, a);
    // Ending: the fill once more, then the last kick with the cymbal, and nothing after it.
    t.pattern(0, 24, 1, 16, fill);
    {
        std::vector<Note> p;
        hits(p, kKick, "8...............");
        hits(p, kCymbal, "6...............");
        t.pattern(0, 25, 1, 16, p);
    }
}

void bass(Tape& t) {
    // Bars 4-12: a pickup into the A part, then the A part.
    std::vector<Note> a;
    bar(a, 0, {{14, 2, 42, 72}});
    for (int half = 0; half < 2; ++half) {
        const int b = 1 + half * 4;
        bassA(a, b + 0, 43, 38, 35);                    // Gm9: G2 D2, B1 into C
        bassA(a, b + 1, 36, 43, 40);                    // C9: C2 G2, E2 into F
        bassA(a, b + 2, 41, 36, 37);                    // Fmaj9: F2 C2, C#2 into D
        bassA(a, b + 3, 38, 45, half == 0 ? 42 : 33);   // Dm9: D2 A2, F#2 into G, or A1 into the B part's Bb1
    }
    detach(a, 20);
    t.clip(1, 3, 9, a);

    // B: Bbmaj9 Am11 Gm9 C9sus-C7b9, twice.
    std::vector<Note> b;
    for (int half = 0; half < 2; ++half) {
        const int o = half * 4;
        bar(b, o + 0, {{0, 6, 34, 100}, {8, 4, 41, 84}, {14, 2, 32, 72}});   // Bb1 F2, G#1 into A
        bar(b, o + 1, {{0, 6, 33, 100}, {8, 4, 40, 84}, {14, 2, 42, 72}});   // A1 E2, F#2 into G
        bar(b, o + 2, {{0, 6, 43, 100}, {8, 4, 38, 84}, {14, 2, 35, 72}});   // G2 D2, B1 into C
        bar(b, o + 3, {{0, 6, 36, 100}, {8, 2, 48, 84}, {10, 2, 46, 80}, {12, 2, 43, 80},
                       {14, 2, half == 0 ? 35 : 42, 72}});                   // C2, down C3 Bb2 G2, into Bb1 or G2
    }
    detach(b, 20);
    t.clip(1, 12, 8, b);

    // A again, then the ending: G2 and C2 under Gm9 and C13, the low F held.
    std::vector<Note> c;
    bassA(c, 0, 43, 38, 35);
    bassA(c, 1, 36, 43, 40);
    bassA(c, 2, 41, 36, 37);
    bassA(c, 3, 38, 45, 42);
    bar(c, 4, {{0, 6, 43, 100}, {6, 2, 38, 76}, {8, 6, 36, 96}, {14, 2, 40, 72}});
    bar(c, 5, {{0, 12, 41, 96}});
    detach(c, 20);
    t.clip(1, 20, 6, c);
}

void keys(Tape& t) {
    // Intro: each chord held for its bar, rolled slowly, soft.
    std::vector<Note> intro;
    chord(intro, 0, 0, 16, kGm9, 74, 22, 4);
    chord(intro, 1, 0, 16, kC13, 74, 22, 4);
    chord(intro, 2, 0, 16, kFmaj9, 76, 22, 4);
    chord(intro, 3, 0, 16, kDm9, 76, 22, 4);
    t.clip(2, 0, 4, intro);

    std::vector<Note> a;
    for (int half = 0; half < 2; ++half) {
        const int b = half * 4;
        compA(a, b + 0, kGm9);
        compA(a, b + 1, kC13);
        compA(a, b + 2, kFmaj9);
        compA(a, b + 3, kDm9);
    }
    t.clip(2, 4, 8, a);

    // B: two half notes a bar, the turn on C from sus to flat nine.
    std::vector<Note> b;
    for (int half = 0; half < 2; ++half) {
        const int o = half * 4;
        chord(b, o + 0, 0, 7, kBbmaj9, 80, 14);
        chord(b, o + 0, 8, 7, kBbmaj9, 70, 10);
        chord(b, o + 1, 0, 7, kAm11, 80, 14);
        chord(b, o + 1, 8, 7, kAm11, 70, 10);
        chord(b, o + 2, 0, 7, kGm7, 80, 14);
        chord(b, o + 2, 8, 7, kGm7, 70, 10);
        chord(b, o + 3, 0, 7, kC9sus, 80, 14);
        chord(b, o + 3, 8, 7, kC7b9, 76, 12);
    }
    t.clip(2, 12, 8, b);

    std::vector<Note> c;
    compA(c, 0, kGm9);
    compA(c, 1, kC13);
    compA(c, 2, kFmaj9);
    compA(c, 3, kDm9);
    chord(c, 4, 0, 7, kGm9, 80, 14);
    chord(c, 4, 8, 7, kC13, 76, 14);
    chord(c, 5, 0, 16, kFmaj9, 78, 30, 4);
    t.clip(2, 20, 6, c);
}

void hook(Tape& t) {
    std::vector<Note> a;
    hookCall(a, 0);
    hookAnswer(a, 4);
    detach(a, 20);
    t.clip(3, 4, 8, a);

    std::vector<Note> b;
    hookB(b, 0, false);
    hookB(b, 4, true);
    detach(b, 20);
    t.clip(3, 12, 8, b);

    std::vector<Note> c;
    hookCall(c, 0);
    bar(c, 4, {{3, 1, 81, 82}, {4, 2, 84, 96}, {6, 2, 86, 98}, {8, 2, 84, 90}, {10, 2, 82, 86}, {12, 4, 79, 88}});
    bar(c, 5, {{0, 16, 81, 96}, {0, 16, 84, 80}});   // A5 and C6 together, left to ring in the echo
    detach(c, 20);
    t.clip(3, 20, 6, c);
}

bool make(Tape& t) {
    t.song(82.0, 5, kScaleMajor, 0.5f, "nami.worn", 0.7f);

    // Track 1: the sample kit, Flotsam, with the boxy kit printed on the tired reel-to-reel,
    // made dustier: every pad at 12 bits and about 27 kHz, the kit two semitones down and its
    // top rolled off at 10 kHz. Then Breaker as the salt kit patch has it: a warm drive mixed
    // back with the dry, the kick kept clean underneath.
    {
        const SampleLibrary& lib = sampleLibrary();
        int folder = -1;
        for (size_t k = 0; k < lib.kits().size(); ++k)
            if (lib.kits()[k].name == "net loft") folder = int(k);
        if (folder < 0) {
            std::fprintf(stderr, "nr_make_demo_tapes: the shipped kit \"net loft\" is missing\n");
            return false;
        }
        Sound s = t.sound(0);
        ModuleState ms;
        ms.id = Flotsam::moduleInfo().id;
        defaultParams(Flotsam::moduleInfo(), ms.params.data());
        KitState kit = kitui::kitFromFolder(folder);
        for (KitPad& pad : kit.pads) {
            pad.v[kPadRate] = 0.15f;    // 26.9 kHz
            pad.v[kPadBits] = 0.125f;   // 12 bits
        }
        kit.pads[kShaker - Flotsam::kFirstNote].v[kPadLevel] = 0.6f;    // -6 dB
        kit.pads[kShaker - Flotsam::kFirstNote].v[kPadPan] = 0.4f;
        kit.pads[kHat - Flotsam::kFirstNote].v[kPadPan] = 0.58f;
        kit.pads[kOpenHat - Flotsam::kFirstNote].v[kPadLevel] = 0.7f;   // -3 dB
        kit.pads[kOpenHat - Flotsam::kFirstNote].v[kPadPan] = 0.58f;
        kit.pads[kRim - Flotsam::kFirstNote].v[kPadLevel] = 0.733333f;  // -2 dB
        kit.pads[kLowTom - Flotsam::kFirstNote].v[kPadPan] = 0.4f;
        kit.pads[kHighTom - Flotsam::kFirstNote].v[kPadPan] = 0.6f;
        kit.pads[kCymbal - Flotsam::kFirstNote].v[kPadLevel] = 0.7f;
        kitui::putKit(ms, kit);
        ms.params[Flotsam::kTone] = 0.86f;               // about 10 kHz
        ms.params[Flotsam::kPitch] = 10.f / 24.f;        // -2 semitones
        s.instrument = ms;
        s.fx[0] = t.effectOf("salt-kit", 0);             // Breaker
        s.fx[1] = ModuleState();
        t.setSound(0, s, "kit");
    }
    t.patch(1, "deep-keel");        // Tide: a round bass with a short slide
    t.patch(2, "lamplight-keys");   // Beacon: the electric piano
    t.patch(3, "shell-chimes");     // Beacon: a kalimba, with a dotted echo
    t.surface(2, PlaySurface::Chords);

    // The mix: the piano and the kalimba in the reverb on send A, a little of the kit too.
    t.strip(0, 0.72f, 0.5f, 0.08f, 0.f);
    t.strip(1, 0.74f, 0.5f, 0.f, 0.f);
    t.strip(2, 0.58f, 0.46f, 0.3f, 0.f);
    t.strip(3, 0.78f, 0.58f, 0.25f, 0.f);
    t.masterLevel(0.775f);   // -0.55 dB: the export's peaks stay under -1 dBFS

    drums(t);
    bass(t);
    keys(t);
    hook(t);
    for (int b : {4, 12, 20, 24}) t.marker(b);
    // The chords kept for the chord surface's list, in the song's order (Select + R1 in PLAY on
    // track 3 brings up the chords; list mode plays these one per press).
    t.progression({chordOf(1, 0, kExt7 | kExt9), chordOf(4, 0, kExt7 | kExt9), chordOf(0, 0, kExtMaj7 | kExt9),
                   chordOf(5, 0, kExt7 | kExt9), chordOf(3, 0, kExtMaj7 | kExt9), chordOf(2, 0, kExt7),
                   chordOf(4, int(ChordQuality::Sus4), kExt7)});
    return t.ok();
}

}  // namespace driftwood

// =========================================================================================
// "pier arcade": C major, then D major, 140 BPM. Chip: Arcade on all five tracks, a quarter
// pulse tune, a chord arpeggio thrown up into a sparkle by Spindrift, a stepped triangle bass
// jumping octaves, noise for the snare and hats, and a dropping triangle for the kick and toms.
//
//   bars  1-4   intro: the arpeggio over C C F G on long bass notes, the kick and hats from
//               bar 3, a snare roll in bar 4
//   bars  5-12  A: C G Am F C G F-G C, the tune
//   bars 13-20  A again, the tune answered differently, the hats in sixteenths
//   bars 21-28  B: F G Em Am F G Bb C, the tune up high, the bass driving, the arpeggio held;
//               Bb and C walk up into D (the "bVI bVII I" climb games love)
//   bars 29-36  A in D major, a whole step up
//   bars 37-38  ending: G-A, then one last D, and silence
// =========================================================================================

namespace arcade {

// Noise from Arcade's sea spray patch: the lower the key, the darker the noise.
constexpr int kKick = 43, kSnare = 67, kHat = 96, kCrash = 72;

// The arpeggio's chords, held as triads around middle C.
const std::initializer_list<int> kC = {60, 64, 67}, kG = {59, 62, 67}, kAm = {57, 60, 64}, kF = {57, 60, 65},
                                 kEm = {59, 64, 67}, kBb = {58, 62, 65}, kD = {62, 66, 69}, kA = {61, 64, 69},
                                 kBm = {59, 62, 66}, kG2 = {59, 62, 67};

// One bar of the arpeggio track in a 3 + 3 + 2 rhythm; `second` is the chord of the bar's
// second half (the same chord for a whole bar).
void stabs(std::vector<Note>& n, int b, std::initializer_list<int> first, std::initializer_list<int> second) {
    chord(n, b, 0, 2, first, 100, 0, 0);
    chord(n, b, 3, 2, first, 80, 0, 0);
    chord(n, b, 6, 2, first, 88, 0, 0);
    chord(n, b, 8, 2, second, 96, 0, 0);
    chord(n, b, 11, 2, second, 80, 0, 0);
    chord(n, b, 14, 2, second, 88, 0, 0);
}

// One bar of the bass jumping octaves in eighths: `low` and an octave up; with `second`, the
// bar's second half on another root.
void octaves(std::vector<Note>& n, int b, int low, int second) {
    for (int e = 0; e < 8; ++e) {
        const int root = e < 4 ? low : second;
        const int p = (e & 1) ? root + 12 : root;
        n.push_back(note(int64_t(b) * kBar + e * 2 * kStep, 2 * kStep - 60, p, (e & 1) ? 84 : 100));
    }
}

// The tune of the A part, transposed by `up` semitones: eight bars from bar `b`. `answer`
// gives bars 5-8 their second version (the A part's repeat).
void tuneA(std::vector<Note>& n, int b, int up, bool answer) {
    auto at = [&](int k, std::initializer_list<Hit> hs) {
        for (const Hit& h : hs) n.push_back(note(int64_t(b + k) * kBar + h.pos * kStep, h.len * kStep, h.pitch + up, h.vel));
    };
    const std::initializer_list<Hit> c1 = {{0, 2, 79, 100}, {2, 2, 84, 88}, {4, 3, 88, 100}, {7, 1, 86, 80},
                                           {8, 2, 84, 92}, {10, 2, 86, 88}, {12, 4, 88, 104}};
    const std::initializer_list<Hit> g1 = {{0, 2, 86, 100}, {2, 2, 83, 88}, {4, 4, 79, 100},
                                           {8, 2, 81, 92}, {10, 2, 83, 88}, {12, 4, 86, 104}};
    at(0, c1);
    at(1, g1);
    at(2, {{0, 2, 84, 100}, {2, 2, 81, 88}, {4, 3, 88, 100}, {7, 1, 86, 80}, {8, 2, 84, 92}, {10, 2, 83, 88}, {12, 4, 81, 104}});
    at(3, {{0, 2, 81, 100}, {2, 2, 84, 88}, {4, 4, 89, 104}, {8, 2, 88, 92}, {10, 2, 86, 88}, {12, 4, 84, 100}});
    if (!answer) {
        at(4, c1);
        at(5, g1);
        at(6, {{0, 2, 81, 100}, {2, 2, 84, 88}, {4, 2, 89, 96}, {6, 2, 88, 88}, {8, 2, 86, 100}, {10, 2, 83, 88},
               {12, 2, 86, 92}, {14, 2, 83, 88}});
    } else {
        at(4, {{0, 2, 88, 100}, {2, 2, 86, 88}, {4, 2, 84, 92}, {6, 2, 79, 88}, {8, 4, 84, 100}, {12, 4, 88, 100}});
        at(5, {{0, 2, 86, 100}, {2, 2, 88, 88}, {4, 4, 91, 104}, {8, 2, 88, 92}, {10, 2, 86, 88}, {12, 4, 83, 100}});
        at(6, {{0, 4, 84, 100}, {4, 2, 81, 88}, {6, 2, 84, 92}, {8, 4, 86, 100}, {12, 2, 88, 92}, {14, 2, 89, 96}});
    }
}

void drums(Tape& t) {
    {
        std::vector<Note> p;   // bar 3: the hats come in
        hits(p, kHat, "4.2.4.2.4.2.4.2.");
        t.pattern(0, 2, 1, 16, p);
    }
    {
        std::vector<Note> p;   // bar 4: a snare roll, ratchets doubling and quadrupling it
        hits(p, kHat, "4.2.4.2.........");
        hits(p, kSnare, "........4.5.6.7.");
        stepPlay(p, 12, 100, 2);
        stepPlay(p, 14, 100, 4);
        t.pattern(0, 3, 1, 16, p);
    }
    // A dark burst of noise under each kick of track 5 gives it a click.
    std::vector<Note> a;
    hits(a, kKick, "5.......4.3.....");
    hits(a, kSnare, "....7.......7...");
    hits(a, kHat, "3.5.3.5.3.5.3.5.");
    std::vector<Note> fill;
    hits(fill, kKick, "5.......4.......");
    hits(fill, kSnare, "....7...5.6.7.8.");
    hits(fill, kHat, "3.5.3.5.........");
    stepPlay(fill, 12, 100, 2);
    stepPlay(fill, 14, 100, 4);
    // The A part's repeat and the return: sixteenth hats, the quiet ones only sometimes.
    std::vector<Note> a2;
    hits(a2, kKick, "5.......4.3.....");
    hits(a2, kSnare, "....7.......7...");
    hits(a2, kHat, "3151315131513151");
    for (int s : {3, 7, 11, 15}) stepPlay(a2, s, 70, 1);
    std::vector<Note> b;
    hits(b, kKick, "5..3....4..3....");
    hits(b, kSnare, "....7.......7...");
    hits(b, kHat, "4242424242424242");
    stepPlay(b, 15, 100, 2);

    t.pattern(0, 4, 7, 16, a);
    t.pattern(0, 11, 1, 16, fill);
    t.pattern(0, 12, 7, 16, a2);
    t.pattern(0, 19, 1, 16, fill);
    t.pattern(0, 20, 7, 16, b);
    t.pattern(0, 27, 1, 16, fill);
    t.pattern(0, 28, 7, 16, a2);
    t.pattern(0, 35, 1, 16, fill);
    {
        std::vector<Note> p;   // bar 37: the whole bar a rising snare roll
        hits(p, kSnare, "3344556677788899");
        for (int s = 8; s < 16; ++s) stepPlay(p, s, 100, s < 12 ? 2 : 3);
        t.pattern(0, 36, 1, 16, p);
    }
    {
        std::vector<Note> p;   // bar 38: the last hit
        hits(p, kCrash, "8...............");
        t.pattern(0, 37, 1, 16, p);
    }
}

// Track 5: the kick and the toms, Arcade's buoy drum (a stepped triangle dropping two octaves
// onto its key), under the noise of track 1.
void kicks(Tape& t) {
    constexpr int kDrop = 33, kTomHigh = 50, kTomLow = 43;   // A1, and toms on D3 and G2
    std::vector<Note> intro;
    hits(intro, kDrop, "6.......5.......");
    t.pattern(4, 2, 2, 16, intro);
    std::vector<Note> a;
    hits(a, kDrop, "8.......7.6.....");
    std::vector<Note> fill;
    hits(fill, kDrop, "8.......7.......");
    hits(fill, kTomHigh, "............6...");
    hits(fill, kTomLow, "..............7.");
    std::vector<Note> b;
    hits(b, kDrop, "8..6....7..6....");
    t.pattern(4, 4, 7, 16, a);
    t.pattern(4, 11, 1, 16, fill);
    t.pattern(4, 12, 7, 16, a);
    t.pattern(4, 19, 1, 16, fill);
    t.pattern(4, 20, 7, 16, b);
    t.pattern(4, 27, 1, 16, fill);
    t.pattern(4, 28, 7, 16, a);
    t.pattern(4, 35, 1, 16, fill);
    std::vector<Note> roll;   // bar 37: the kick on one and three, the toms walking down at the end
    hits(roll, kDrop, "8.......8.......");
    hits(roll, kTomHigh, "............6.6.");
    hits(roll, kTomLow, ".............7.7");
    t.pattern(4, 36, 1, 16, roll);
    std::vector<Note> last;
    hits(last, kDrop, "9...............");
    t.pattern(4, 37, 1, 16, last);
}

void bass(Tape& t) {
    // Bars 1-12: the intro's long roots under the arpeggio, quarters on F, eighths on G, then
    // the A part.
    std::vector<Note> a;
    bar(a, 0, {{0, 16, 36, 92}});
    bar(a, 1, {{0, 16, 36, 88}});
    bar(a, 2, {{0, 4, 41, 96}, {4, 4, 41, 84}, {8, 4, 41, 90}, {12, 4, 41, 84}});
    bar(a, 3, {{0, 2, 43, 100}, {2, 2, 55, 84}, {4, 2, 43, 96}, {6, 2, 55, 84}, {8, 2, 43, 96}, {10, 2, 55, 84},
               {12, 2, 43, 92}, {14, 2, 47, 90}});
    detach(a, 60);
    octaves(a, 4, 36, 36);   // C
    octaves(a, 5, 43, 43);   // G
    octaves(a, 6, 45, 45);   // Am
    octaves(a, 7, 41, 41);   // F
    octaves(a, 8, 36, 36);   // C
    octaves(a, 9, 43, 43);   // G
    octaves(a, 10, 41, 43);  // F G
    octaves(a, 11, 36, 36);  // C
    t.clip(1, 0, 12, a);

    std::vector<Note> a2;
    for (int k = 0; k < 8; ++k) {
        static const int lows[8][2] = {{36, 36}, {43, 43}, {45, 45}, {41, 41}, {36, 36}, {43, 43}, {41, 43}, {36, 36}};
        octaves(a2, k, lows[k][0], lows[k][1]);
    }
    t.clip(1, 12, 8, a2);

    // B: straight eighths on the root, a fifth and an octave at the end of each bar.
    std::vector<Note> b;
    const int roots[8] = {41, 43, 40, 45, 41, 43, 46, 48};   // F G E A F G Bb C
    for (int k = 0; k < 8; ++k) {
        for (int e = 0; e < 8; ++e) {
            const int p = e == 6 ? roots[k] + 7 : (e == 7 ? roots[k] + 12 : roots[k]);
            b.push_back(note(int64_t(k) * kBar + e * 2 * kStep, 2 * kStep - 60, p, e == 0 ? 104 : 90));
        }
    }
    t.clip(1, 20, 8, b);

    // A in D, then the ending: G and A, and the last D.
    std::vector<Note> c;
    static const int lowsD[8][2] = {{38, 38}, {45, 45}, {47, 47}, {43, 43}, {38, 38}, {45, 45}, {43, 45}, {38, 38}};
    for (int k = 0; k < 8; ++k) octaves(c, k, lowsD[k][0], lowsD[k][1]);
    octaves(c, 8, 43, 45);
    bar(c, 9, {{0, 4, 38, 112}});
    t.clip(1, 28, 10, c);
}

void arps(Tape& t) {
    std::vector<Note> intro;   // held: the arpeggio runs over each whole bar
    chord(intro, 0, 0, 16, kC, 92, 0, 0);
    chord(intro, 1, 0, 16, kC, 92, 0, 0);
    chord(intro, 2, 0, 16, kF, 92, 0, 0);
    chord(intro, 3, 0, 16, kG, 96, 0, 0);
    t.clip(2, 0, 4, intro);

    for (int part = 0; part < 2; ++part) {
        std::vector<Note> a;
        stabs(a, 0, kC, kC);
        stabs(a, 1, kG, kG);
        stabs(a, 2, kAm, kAm);
        stabs(a, 3, kF, kF);
        stabs(a, 4, kC, kC);
        stabs(a, 5, kG, kG);
        stabs(a, 6, kF, kG);
        stabs(a, 7, kC, kC);
        t.clip(2, 4 + part * 8, 8, a);
    }

    std::vector<Note> b;   // B: two long holds a bar, the sparkle building between them
    const std::initializer_list<int>* bs[8] = {&kF, &kG, &kEm, &kAm, &kF, &kG, &kBb, &kC};
    for (int k = 0; k < 8; ++k) {
        chord(b, k, 0, 8, *bs[k], 100, 0, 0);
        chord(b, k, 8, 8, *bs[k], 88, 0, 0);
    }
    t.clip(2, 20, 8, b);

    std::vector<Note> c;
    stabs(c, 0, kD, kD);
    stabs(c, 1, kA, kA);
    stabs(c, 2, kBm, kBm);
    stabs(c, 3, kG2, kG2);
    stabs(c, 4, kD, kD);
    stabs(c, 5, kA, kA);
    stabs(c, 6, kG2, kA);
    stabs(c, 7, kD, kD);
    chord(c, 8, 0, 7, kG2, 100, 0, 0);
    chord(c, 8, 8, 7, kA, 100, 0, 0);
    chord(c, 9, 0, 4, kD, 110, 0, 0);
    t.clip(2, 28, 10, c);
}

void tune(Tape& t) {
    std::vector<Note> a;
    tuneA(a, 0, 0, false);
    bar(a, 7, {{0, 8, 84, 104}, {12, 2, 76, 84}, {14, 2, 77, 90}});   // C6 held, then E5 F5 into the repeat
    detach(a, 30);
    t.clip(3, 4, 8, a);

    std::vector<Note> a2;
    tuneA(a2, 0, 0, true);
    bar(a2, 7, {{0, 6, 88, 104}, {8, 2, 84, 88}, {10, 2, 86, 90}, {12, 4, 88, 96}});   // up to F6 in the B part
    detach(a2, 30);
    t.clip(3, 12, 8, a2);

    std::vector<Note> b;
    bar(b, 0, {{0, 4, 89, 104}, {4, 4, 88, 92}, {8, 6, 84, 100}, {14, 2, 81, 88}});
    bar(b, 1, {{0, 4, 86, 100}, {4, 4, 83, 90}, {8, 6, 91, 104}, {14, 2, 89, 90}});
    bar(b, 2, {{0, 4, 88, 100}, {4, 4, 83, 90}, {8, 4, 79, 92}, {12, 4, 83, 92}});
    bar(b, 3, {{0, 8, 84, 104}, {8, 4, 81, 90}, {12, 4, 88, 96}});
    bar(b, 4, {{0, 4, 89, 104}, {4, 2, 88, 90}, {6, 2, 89, 92}, {8, 6, 93, 108}, {14, 2, 91, 92}});
    bar(b, 5, {{0, 4, 91, 104}, {4, 2, 89, 90}, {6, 2, 91, 92}, {8, 4, 86, 96}, {12, 4, 83, 92}});
    bar(b, 6, {{0, 2, 82, 100}, {2, 2, 86, 92}, {4, 4, 89, 104}, {8, 2, 91, 92}, {10, 2, 89, 90}, {12, 4, 86, 96}});
    bar(b, 7, {{0, 2, 84, 100}, {2, 2, 88, 92}, {4, 4, 91, 104}, {8, 2, 88, 92}, {10, 2, 91, 96}, {12, 2, 78, 84},
               {14, 2, 79, 90}});   // ... then F#5 G5 into D major
    detach(b, 30);
    t.clip(3, 20, 8, b);

    std::vector<Note> c;
    tuneA(c, 0, 2, false);
    bar(c, 7, {{0, 8, 86, 104}, {10, 2, 78, 84}, {12, 2, 79, 88}, {14, 2, 81, 92}});
    bar(c, 8, {{0, 2, 83, 100}, {2, 2, 86, 92}, {4, 4, 91, 104}, {8, 2, 88, 96}, {10, 2, 85, 92}, {12, 4, 88, 100}});
    bar(c, 9, {{0, 4, 86, 110}});
    detach(c, 30);
    t.clip(3, 28, 10, c);
}

bool make(Tape& t) {
    t.song(140.0, 0, kScaleMajor, 0.f, "nami.twelve", 0.5f);
    t.patch(0, "sea-spray");     // Arcade: noise, darker low on the keys
    t.patch(1, "sandbar");       // Arcade: a stepped triangle bass
    t.patch(2, "night-spray");   // Arcade's arpeggio through Spindrift
    t.patch(3, "pier-ticket");   // Arcade: the quarter-pulse tune, a dotted echo
    t.patch(4, "buoy-drum");     // Arcade: a dropping triangle, the kick and the toms
    t.surface(2, PlaySurface::Chords);

    t.strip(0, 0.7f, 0.5f, 0.f, 0.f);
    t.strip(1, 0.56f, 0.5f, 0.f, 0.f);
    t.strip(2, 0.62f, 0.44f, 0.f, 0.f);
    t.strip(3, 0.8f, 0.55f, 0.f, 0.f);
    t.strip(4, 0.7f, 0.5f, 0.f, 0.f);
    t.masterLevel(0.775f);

    drums(t);
    kicks(t);
    bass(t);
    arps(t);
    tune(t);
    for (int b : {4, 12, 20, 28, 36}) t.marker(b);
    t.progression({chordOf(0, 0, 0), chordOf(4, 0, 0), chordOf(5, 0, 0), chordOf(3, 0, 0)});
    return t.ok();
}

}  // namespace arcade

struct Made {
    std::string name, json;
};

bool makeAll(const ModuleRegistry& reg, const std::string& assets, std::vector<Made>& out) {
    {
        Tape t(reg, assets, "driftwood radio");
        if (!driftwood::make(t)) return false;
        out.push_back({"driftwood radio", t.json()});
    }
    {
        Tape t(reg, assets, "pier arcade");
        if (!arcade::make(t)) return false;
        out.push_back({"pier arcade", t.json()});
    }
    for (const Made& m : out)
        if (m.json.empty()) return false;
    return true;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 3 || (std::strcmp(argv[2], "--check") == 0 && argc < 4)) {
        std::fprintf(stderr, "usage: nr_make_demo_tapes ASSETS OUT\n       nr_make_demo_tapes ASSETS --check DIR\n");
        return 2;
    }
    const std::string assets = argv[1];
    const bool check = std::strcmp(argv[2], "--check") == 0;
    const std::string dir = check ? argv[3] : argv[2];

    ModuleRegistry reg;
    registerBuiltinModules(reg);
    // The samplers' library as the app fills it from what it ships: the loose samples, then
    // the kit folders.
    const std::string samples = fs::join(assets, "samples");
    sampleLibrary().loadFolder(samples, true);
    sampleLibrary().loadKits(samples, true);

    std::vector<Made> made;
    if (!makeAll(reg, assets, made)) return 1;
    int status = 0;
    for (const Made& m : made) {
        const std::string folder = fs::join(dir, m.name);
        const std::string path = fs::join(folder, kProjectFileName);
        if (check) {
            std::string have;
            if (!fs::readFile(path, &have) || have != m.json) {
                std::fprintf(stderr, "nr_make_demo_tapes: %s is not what the generator makes now\n", path.c_str());
                status = 1;
            } else {
                std::printf("same: %s\n", path.c_str());
            }
            continue;
        }
        if (!fs::makeDirs(folder) || !fs::writeFile(path, m.json)) {
            std::fprintf(stderr, "nr_make_demo_tapes: cannot write %s\n", path.c_str());
            return 1;
        }
        std::printf("wrote %s (%zu bytes)\n", path.c_str(), m.json.size());
    }
    return status;
}
