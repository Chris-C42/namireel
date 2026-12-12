// SPDX-License-Identifier: GPL-3.0-or-later
// The chord surface's harmony (model/chord_play.h) and the perform settings (model/perform.h).
#include <set>
#include <string>
#include <vector>

#include "doctest.h"

#include "model/chord_play.h"
#include "model/compare.h"
#include "model/perform.h"
#include "model/project_io.h"

using namespace nr;

namespace {

using V = std::vector<int>;

V notesOf(const Chord& c, int root = 0, int scale = kScaleMajor) {
    int notes[kMaxChordNotes];
    const int n = chordNotes(c, root, scale, notes);
    return V(notes, notes + n);
}

std::string name(const Chord& c, int root = 0, int scale = kScaleMajor) { return chordName(c, root, scale); }

// The chord button `button` plays with a bend and extensions, named.
std::string buttonName(int button, ChordBend bend = ChordBend::None, uint8_t ext = 0, int root = 0,
                       int scale = kScaleMajor) {
    return name(playedChord(chordButtonDegree(button, scaleSize(scale)), bend, ext, root, scale), root, scale);
}

}  // namespace

TEST_CASE("chord play: the eight buttons are the key's seven chords and the octave") {
    const char* cMajor[8] = {"C", "Dm", "Em", "F", "G", "Am", "Bdim", "C"};
    for (int b = 0; b < 8; ++b) CHECK(buttonName(b) == cMajor[b]);
    CHECK(notesOf(playedChord(chordButtonDegree(0, 7), ChordBend::None, 0, 0, kScaleMajor)) == V{60, 64, 67});
    // The eighth button is the first chord an octave up.
    CHECK(notesOf(playedChord(chordButtonDegree(7, 7), ChordBend::None, 0, 0, kScaleMajor)) == V{72, 76, 79});
    CHECK(chordButtonDegree(7, 5) == 5);   // a pentatonic scale's octave is its sixth step
}

TEST_CASE("chord play: the buttons follow the key and the scale") {
    struct Row {
        int root, scale;
        const char* names[8];
    };
    const Row rows[] = {
        {2, kScaleMajor, {"D", "Em", "F#m", "G", "A", "Bm", "C#dim", "D"}},
        {9, kScaleNaturalMinor, {"Am", "Bdim", "C", "Dm", "Em", "F", "G", "Am"}},
        {4, kScaleDorian, {"Em", "F#m", "G", "A", "Bm", "C#dim", "D", "Em"}},
        {9, kScaleHarmonicMinor, {"Am", "Bdim", "Caug", "Dm", "E", "F", "G#dim", "Am"}},
        {5, kScaleMixolydian, {"F", "Gm", "Adim", "Bb", "Cm", "Dm", "Eb", "F"}},
    };
    for (const Row& r : rows) {
        for (int b = 0; b < 8; ++b) {
            CAPTURE(r.root);
            CAPTURE(r.scale);
            CAPTURE(b);
            CHECK(buttonName(b, ChordBend::None, 0, r.root, r.scale) == r.names[b]);
        }
    }
}

TEST_CASE("chord play: every bend direction, on major, minor, dominant, and diminished degrees") {
    // Degrees I, ii, V, vii of C major.
    const int degrees[4] = {0, 1, 4, 6};
    struct Row {
        ChordBend bend;
        int direction;
        const char* names[4];
    };
    const Row rows[] = {
        {ChordBend::Seventh, 0, {"Cmaj7", "Dm7", "G7", "Bm7b5"}},
        {ChordBend::Ninth, 1, {"Cmaj9", "Dm9", "G9", "Bm9b5"}},
        {ChordBend::Dominant7, 2, {"C7", "D7", "G7", "B7"}},
        {ChordBend::Augmented, 3, {"Caug", "Daug", "Gaug", "Baug"}},
        {ChordBend::Flip, 4, {"Cm", "D", "Gm", "B"}},
        {ChordBend::Diminished, 5, {"Cdim", "Ddim", "Gdim", "Bdim"}},
        {ChordBend::Sus4, 6, {"Csus4", "Dsus4", "Gsus4", "Bsus4"}},
        {ChordBend::SixSus2, 7, {"C6", "Dsus2", "G6", "Bsus2"}},
    };
    for (const Row& r : rows) {
        CAPTURE(bendName(r.bend));
        CHECK(bendOfDirection(r.direction) == r.bend);
        CHECK(directionOfBend(r.bend) == r.direction);
        CHECK(std::string(bendName(r.bend)) != "");
        for (int i = 0; i < 4; ++i) {
            CAPTURE(degrees[i]);
            CHECK(name(playedChord(degrees[i], r.bend, 0, 0, kScaleMajor)) == r.names[i]);
        }
    }
    CHECK(bendOfDirection(-1) == ChordBend::None);
    CHECK(directionOfBend(ChordBend::None) == -1);
    // Notes, for two of them: the seventh is the key's own, the dominant's is always minor.
    CHECK(notesOf(playedChord(0, ChordBend::Seventh, 0, 0, kScaleMajor)) == V{60, 64, 67, 71});
    CHECK(notesOf(playedChord(0, ChordBend::Dominant7, 0, 0, kScaleMajor)) == V{60, 64, 67, 70});
    CHECK(notesOf(playedChord(1, ChordBend::Flip, 0, 0, kScaleMajor)) == V{62, 66, 69});
}

TEST_CASE("chord play: the key's own seventh") {
    const uint8_t cMajor[7] = {kExtMaj7, kExt7, kExt7, kExtMaj7, kExt7, kExt7, kExt7};
    for (int d = 0; d < 7; ++d) CHECK(diatonicSeventh(d, 0, kScaleMajor) == cMajor[d]);
    // Harmonic minor's seventh degree carries a diminished seventh: G#dim7 in A.
    CHECK(diatonicSeventh(6, 9, kScaleHarmonicMinor) == kExt6);
    CHECK(name(playedChord(6, ChordBend::Seventh, 0, 9, kScaleHarmonicMinor), 9, kScaleHarmonicMinor) == "G#dim7");
    // A pentatonic scale has no regular sevenths: the nearest one it holds.
    CHECK(diatonicSeventh(0, 0, kScaleMinorPentatonic) == kExt7);
    CHECK(diatonicThird(0, 0, kScaleMajor) == 4);
    CHECK(diatonicThird(1, 0, kScaleMajor) == 3);
}

TEST_CASE("chord play: the stick's eight directions, its dead zone, and its hysteresis") {
    CHECK(stickDirection(0.f, 1.f, -1) == 0);
    CHECK(stickDirection(0.7f, 0.7f, -1) == 1);
    CHECK(stickDirection(1.f, 0.f, -1) == 2);
    CHECK(stickDirection(0.7f, -0.7f, -1) == 3);
    CHECK(stickDirection(0.f, -1.f, -1) == 4);
    CHECK(stickDirection(-0.7f, -0.7f, -1) == 5);
    CHECK(stickDirection(-1.f, 0.f, -1) == 6);
    CHECK(stickDirection(-0.7f, 0.7f, -1) == 7);
    // Half way to the edge of a sector still counts as the sector nearer.
    CHECK(stickDirection(0.35f, 0.9f, -1) == 0);
    CHECK(stickDirection(0.45f, 0.9f, -1) == 1);
    // Entering needs kBendEnter; staying needs only kBendLeave.
    CHECK(stickDirection(0.45f, 0.f, -1) == -1);
    CHECK(stickDirection(0.45f, 0.f, 2) == 2);
    CHECK(stickDirection(0.3f, 0.f, 2) == -1);
}

TEST_CASE("chord play: the shoulders' extensions in every combination") {
    std::set<std::string> names;
    for (int mask = 0; mask < 16; ++mask) {
        const bool l1 = mask & 1, r1 = mask & 2, l2 = mask & 4, r2 = mask & 8;
        const uint8_t ext = shoulderExtensions(l1, r1, l2, r2);
        CAPTURE(mask);
        CHECK(((ext & kExt6) != 0) == l1);
        CHECK(((ext & kExt7) != 0) == r1);
        CHECK(((ext & kExtMaj7) != 0) == l2);
        CHECK(((ext & kExt9) != 0) == r2);
        // On the second degree of C major (D F A): each extension is its interval above D.
        const V notes = notesOf(playedChord(1, ChordBend::None, ext, 0, kScaleMajor));
        V want = {62, 65, 69};
        if (l1) want.push_back(62 + 9);
        if (r1) want.push_back(62 + 10);
        if (l2) want.push_back(62 + 11);
        if (r2) want.push_back(62 + 14);
        CHECK(notes == want);
        CHECK(int(notes.size()) <= 7);   // never more voices than the synths' eight
        names.insert(name(playedChord(1, ChordBend::None, ext, 0, kScaleMajor)));
    }
    CHECK(names.size() == 16);   // every combination has a name of its own
    // The biggest chord the surface can build, any degree, any bend, every extension: seven
    // notes at most, so a chord always fits in the synths' eight voices with one to spare.
    for (int degree = 0; degree < 8; ++degree) {
        for (int bend = 0; bend < int(ChordBend::Count); ++bend) {
            for (int scale = 0; scale < scaleCount(); ++scale) {
                const Chord c = playedChord(degree, ChordBend(bend), kExt6 | kExt7 | kExtMaj7 | kExt9, 0, scale);
                CHECK(notesOf(c, 0, scale).size() <= 7);
            }
        }
    }
    CHECK(name(playedChord(1, ChordBend::None, kExt7, 0, kScaleMajor)) == "Dm7");
    CHECK(name(playedChord(0, ChordBend::None, kExtMaj7, 0, kScaleMajor)) == "Cmaj7");
    CHECK(name(playedChord(0, ChordBend::None, kExt6 | kExt9, 0, kScaleMajor)) == "C6/9");
    CHECK(name(playedChord(4, ChordBend::None, kExt7 | kExt9, 0, kScaleMajor)) == "G9");
    // A bend's extensions and the shoulders' add up.
    CHECK(name(playedChord(4, ChordBend::Seventh, kExt9, 0, kScaleMajor)) == "G9");
    CHECK(name(playedChord(0, ChordBend::Sus4, kExt7, 0, kScaleMajor)) == "C7sus4");
}

TEST_CASE("chord play: voice leading takes the closest inversion") {
    const int c[3] = {60, 64, 67};   // C major, root position
    Chord f = playedChord(3, ChordBend::None, 0, 0, kScaleMajor);
    CHECK(leadVoicing(f, 0, kScaleMajor, c, 3, 0, 4) == -1);   // C F A
    f.voicing = -1;
    CHECK(notesOf(f) == V{60, 65, 69});
    Chord g = playedChord(4, ChordBend::None, 0, 0, kScaleMajor);
    CHECK(leadVoicing(g, 0, kScaleMajor, c, 3, 0, 4) == -2);   // B D G
    g.voicing = -2;
    CHECK(notesOf(g) == V{59, 62, 67});
    // From a chord voiced higher up, the search goes round where it was.
    const int cHigh[3] = {72, 76, 79};
    CHECK(leadVoicing(playedChord(3, ChordBend::None, 0, 0, kScaleMajor), 0, kScaleMajor, cHigh, 3, 3, 4) == 2);
    // It stays inside its range, and with nothing before it keeps the center.
    const int v = leadVoicing(playedChord(3, ChordBend::None, 0, 0, kScaleMajor), 0, kScaleMajor, c, 3, 6, 1);
    CHECK(v >= 5);
    CHECK(v <= 7);
    CHECK(leadVoicing(f, 0, kScaleMajor, nullptr, 0, 3, 4) == 3);
    // A chord with more notes than before still finds its neighbours: Dm7 after C.
    Chord dm7 = playedChord(1, ChordBend::Seventh, 0, 0, kScaleMajor);
    dm7.voicing = int8_t(leadVoicing(dm7, 0, kScaleMajor, c, 3, 0, 5));
    for (int n : notesOf(dm7)) {
        CHECK(n >= 57);
        CHECK(n <= 72);
    }
}

TEST_CASE("chord play: a kept chord follows a change of key") {
    Chord dm7 = playedChord(1, ChordBend::Seventh, 0, 0, kScaleMajor);
    dm7.voicing = 1;
    CHECK(name(dm7) == "Dm7");
    const V inC = notesOf(dm7, 0, kScaleMajor);
    const V inD = notesOf(dm7, 2, kScaleMajor);
    REQUIRE(inC.size() == inD.size());
    for (size_t i = 0; i < inC.size(); ++i) CHECK(inD[i] == inC[i] + 2);
    CHECK(name(dm7, 2, kScaleMajor) == "Em7");
    // Diatonic, so it takes the new scale's own triad: in C minor the second degree is diminished.
    CHECK(name(dm7, 0, kScaleNaturalMinor) == "Dm7b5");
    // A bent quality stays as it was bent.
    const Chord d7 = playedChord(1, ChordBend::Dominant7, 0, 0, kScaleMajor);
    CHECK(name(d7, 7, kScaleMajor) == "A7");
}

TEST_CASE("chord play: bending a kept chord, and names for the screen") {
    Chord kept = playedChord(5, ChordBend::None, kExt7, 0, kScaleMajor);   // Am7
    kept.voicing = 2;
    kept.octave = -1;
    const Chord flipped = bentChord(kept, ChordBend::Flip, kExt9, 0, kScaleMajor);
    CHECK(name(flipped) == "A9");
    CHECK(flipped.voicing == 2);
    CHECK(flipped.octave == -1);
    CHECK(name(bentChord(kept, ChordBend::None, 0, 0, kScaleMajor)) == "Am7");

    char buf[24];
    Chord c = playedChord(0, ChordBend::None, 0, 0, kScaleMajor);
    CHECK(std::string(fullChordName(c, 0, kScaleMajor, buf, sizeof buf)) == "C");
    c.voicing = 1;
    CHECK(std::string(fullChordName(c, 0, kScaleMajor, buf, sizeof buf)) == "C/E");
    Chord dm7 = playedChord(1, ChordBend::Seventh, 0, 0, kScaleMajor);
    dm7.voicing = -1;
    CHECK(std::string(fullChordName(dm7, 0, kScaleMajor, buf, sizeof buf)) == "Dm7/C");
    CHECK(std::string(fullChordName(playedChord(3, ChordBend::None, 0, 5, kScaleMajor), 5, kScaleMajor, buf,
                                    sizeof buf)) == "Bb");
    // Key caps drop what is in brackets.
    CHECK(name(playedChord(0, ChordBend::Dominant7, kExtMaj7, 0, kScaleMajor)) == "C7(maj7)");
    CHECK(std::string(capChordName(playedChord(0, ChordBend::Dominant7, kExtMaj7, 0, kScaleMajor), 0, kScaleMajor,
                                   buf, sizeof buf)) == "C7");
    CHECK(std::string(capChordName(playedChord(0, ChordBend::None, kExtMaj7 | kExt6, 0, kScaleMajor), 0, kScaleMajor,
                                   buf, sizeof buf)) == "CM7");
    CHECK(std::string(capChordName(playedChord(3, ChordBend::Ninth, 0, 0, kScaleMajor), 0, kScaleMajor, buf,
                                   sizeof buf)) == "FM9");
    CHECK(std::string(capChordName(playedChord(1, ChordBend::None, kExtMaj7, 0, kScaleMajor), 0, kScaleMajor, buf,
                                   sizeof buf)) == "Dm");
    // A buffer too small cuts the name short rather than overrunning.
    char tiny[3];
    CHECK(std::string(fullChordName(dm7, 0, kScaleMajor, tiny, sizeof tiny)) == "Dm");
}

TEST_CASE("perform settings: ranges, and saved with the tape only when changed") {
    PerformSettings p;
    p.strum = StrumMode(9);
    p.strumMs = 250;
    p.slop = 200;
    p.arp = ArpMode(17);
    p.arpRate = 40;
    p.arpOctaves = 0;
    p.arpGate = 3;
    const PerformSettings s = sanitized(p);
    CHECK(s.strum == StrumMode::Off);
    CHECK(s.strumMs == kMaxStrumMs);
    CHECK(s.slop == kMaxSlop);
    CHECK(s.arp == ArpMode::Off);
    CHECK(s.arpRate == kArpRates - 1);
    CHECK(s.arpOctaves == 1);
    CHECK(s.arpGate == kMinArpGate);
    CHECK(samePerform(PerformSettings(), PerformSettings()));
    CHECK_FALSE(samePerform(PerformSettings(), s));

    // The pattern Select + L2 brings back (wave 6): "up" at first, the arpeggio's own while it
    // is on, and kept when it is off. A tape from before it with the arpeggio on keeps its own.
    CHECK(arpComesBack(PerformSettings()) == ArpMode::Up);
    PerformSettings on;
    on.arp = ArpMode::Random;
    CHECK(arpComesBack(on) == ArpMode::Random);
    CHECK(sanitized(on).arpLast == ArpMode::Random);
    PerformSettings off;
    off.arpLast = ArpMode::Down;
    CHECK_FALSE(samePerform(off, PerformSettings()));
    {
        Project pr;
        pr.arrangement = emptyArrangement();
        pr.sounds[1].perform = off;
        const std::string text = projectToJson(pr);
        CHECK(text.find("\"arpLast\"") != std::string::npos);
        Project back;
        std::string err;
        REQUIRE(projectFromJson(text, &back, &err));
        CHECK(back.sounds[1].perform.arp == ArpMode::Off);
        CHECK(arpComesBack(back.sounds[1].perform) == ArpMode::Down);
        CHECK(projectFormatFor(pr) == 1);   // older builds skip the field and lose nothing they play
    }

    Project project;
    project.arrangement = emptyArrangement();
    const std::string plain = projectToJson(project);
    CHECK(plain.find("\"perform\"") == std::string::npos);   // a tape that never touched it reads as before

    project.sounds[2].surface = PlaySurface::Chords;
    project.sounds[2].perform.strum = StrumMode::Alternate;
    project.sounds[2].perform.strumMs = 45;
    project.sounds[2].perform.slop = 30;
    project.sounds[2].perform.lead = false;
    project.sounds[2].perform.latch = true;
    project.sounds[5].perform.arp = ArpMode::UpDown;
    project.sounds[5].perform.arpRate = 1;
    project.sounds[5].perform.arpOctaves = 3;
    project.sounds[5].perform.arpGate = 80;
    Chord k = playedChord(1, ChordBend::Seventh, kExt9, 0, kScaleMajor);
    k.voicing = -2;
    k.octave = 1;
    auto a = std::make_shared<Arrangement>(*project.arrangement);
    a->progression = {playedChord(0, ChordBend::None, 0, 0, kScaleMajor), k};
    project.arrangement = a;

    Project back;
    std::string error;
    REQUIRE(projectFromJson(projectToJson(project), &back, &error));
    CHECK(equal(project, back));
    CHECK(back.sounds[2].surface == PlaySurface::Chords);
    CHECK(back.sounds[2].perform.strum == StrumMode::Alternate);
    CHECK(back.sounds[2].perform.latch);
    CHECK_FALSE(back.sounds[2].perform.lead);
    CHECK(back.sounds[5].perform.arp == ArpMode::UpDown);
    CHECK(back.sounds[5].perform.arpOctaves == 3);
    REQUIRE(back.arrangement->progression.size() == 2);
    CHECK(equal(back.arrangement->progression[1], k));
    CHECK(samePerform(back.sounds[0].perform, PerformSettings()));

    // An older tape without the settings, or with nonsense in them, loads with what makes sense.
    const std::string odd =
        "{\"format\":1,\"sounds\":[{\"surface\":2,\"perform\":{\"strum\":7,\"strumMs\":1,\"arpOctaves\":9}}]}";
    Project loaded;
    REQUIRE(projectFromJson(odd, &loaded, &error));
    CHECK(loaded.sounds[0].surface == PlaySurface::Chords);
    CHECK(loaded.sounds[0].perform.strum == StrumMode::Alternate);   // limited to the last mode
    CHECK(loaded.sounds[0].perform.strumMs == kMinStrumMs);
    CHECK(loaded.sounds[0].perform.arpOctaves == kMaxArpOctaves);
}
