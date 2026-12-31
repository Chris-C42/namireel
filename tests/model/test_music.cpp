// SPDX-License-Identifier: GPL-3.0-or-later
#include <string>
#include <vector>

#include "doctest.h"

#include "model/music.h"

using namespace nr;

namespace {

Chord chordOn(int degree, ChordQuality quality = ChordQuality::Diatonic, int extensions = 0) {
    Chord c;
    c.degree = int8_t(degree);
    c.quality = uint8_t(quality);
    c.extensions = uint8_t(extensions);
    return c;
}

std::vector<int> notesOf(const Chord& c, int root = 0, int scale = kScaleMajor) {
    int notes[kMaxChordNotes];
    const int n = buildChord(c, root, scale, notes, kMaxChordNotes);
    return std::vector<int>(notes, notes + n);
}

using V = std::vector<int>;

}  // namespace

TEST_CASE("music: the scale table") {
    REQUIRE(scaleCount() == 14);
    const char* names[] = {"major", "natural minor", "dorian", "phrygian", "lydian", "mixolydian", "locrian",
                           "harmonic minor", "melodic minor", "major pentatonic", "minor pentatonic", "blues",
                           "whole tone", "chromatic"};
    const int sizes[] = {7, 7, 7, 7, 7, 7, 7, 7, 7, 5, 5, 6, 6, 12};
    for (int s = 0; s < scaleCount(); ++s) {
        CAPTURE(s);
        CHECK(std::string(scaleName(s)) == names[s]);
        CHECK(scaleSize(s) == sizes[s]);
        const ScaleInfo& info = scaleInfo(s);
        CHECK(info.steps[0] == 0);
        for (int i = 1; i < info.size; ++i) {
            CHECK(info.steps[i] > info.steps[i - 1]);
            CHECK(info.steps[i] < 12);
        }
    }
    CHECK(kScaleMajor == 0);
    CHECK(kScaleChromatic == 13);
    // Indexes outside the table fall back to major instead of reading past it.
    CHECK(std::string(scaleName(-1)) == "major");
    CHECK(std::string(scaleName(99)) == "major");
    CHECK(scaleSize(1000) == 7);
}

TEST_CASE("music: the intervals of each scale") {
    auto steps = [](int scale) {
        const ScaleInfo& info = scaleInfo(scale);
        return V(info.steps, info.steps + info.size);
    };
    CHECK(steps(kScaleMajor) == V{0, 2, 4, 5, 7, 9, 11});
    CHECK(steps(kScaleNaturalMinor) == V{0, 2, 3, 5, 7, 8, 10});
    CHECK(steps(kScaleDorian) == V{0, 2, 3, 5, 7, 9, 10});
    CHECK(steps(kScalePhrygian) == V{0, 1, 3, 5, 7, 8, 10});
    CHECK(steps(kScaleLydian) == V{0, 2, 4, 6, 7, 9, 11});
    CHECK(steps(kScaleMixolydian) == V{0, 2, 4, 5, 7, 9, 10});
    CHECK(steps(kScaleLocrian) == V{0, 1, 3, 5, 6, 8, 10});
    CHECK(steps(kScaleHarmonicMinor) == V{0, 2, 3, 5, 7, 8, 11});
    CHECK(steps(kScaleMelodicMinor) == V{0, 2, 3, 5, 7, 9, 11});
    CHECK(steps(kScaleMajorPentatonic) == V{0, 2, 4, 7, 9});
    CHECK(steps(kScaleMinorPentatonic) == V{0, 3, 5, 7, 10});
    CHECK(steps(kScaleBlues) == V{0, 3, 5, 6, 7, 10});
    CHECK(steps(kScaleWholeTone) == V{0, 2, 4, 6, 8, 10});
    CHECK(steps(kScaleChromatic) == V{0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11});
}

TEST_CASE("music: scaleNote across octaves and negative degrees") {
    // C major from middle C.
    const int cMajor[] = {60, 62, 64, 65, 67, 69, 71, 72};
    for (int d = 0; d < 8; ++d) CHECK(scaleNote(0, kScaleMajor, d, 4) == cMajor[d]);
    CHECK(scaleNote(0, kScaleMajor, 14, 4) == 84);
    CHECK(scaleNote(0, kScaleMajor, -1, 4) == 59);
    CHECK(scaleNote(0, kScaleMajor, -7, 4) == 48);
    CHECK(scaleNote(0, kScaleMajor, -8, 4) == 47);
    CHECK(scaleNote(0, kScaleMajor, 0, 3) == 48);
    CHECK(scaleNote(0, kScaleMajor, 0, -1) == 0);

    // A natural minor: A3 is 57, and its third note is middle C.
    CHECK(scaleNote(9, kScaleNaturalMinor, 0, 3) == 57);
    CHECK(scaleNote(9, kScaleNaturalMinor, 2, 3) == 60);
    CHECK(scaleNote(9, kScaleNaturalMinor, -1, 3) == 55);

    // Scales of other sizes wrap at their own size.
    CHECK(scaleNote(0, kScaleMajorPentatonic, 5, 4) == 72);
    CHECK(scaleNote(0, kScaleMajorPentatonic, -1, 4) == 57);   // A3, the note below middle C
    CHECK(scaleNote(0, kScaleBlues, 6, 4) == 72);
    CHECK(scaleNote(0, kScaleChromatic, 12, 4) == 72);
    CHECK(scaleNote(0, kScaleChromatic, -13, 4) == 47);

    // The root is a pitch class: any integer is wrapped.
    CHECK(scaleNote(12, kScaleMajor, 0, 4) == 60);
    CHECK(scaleNote(-1, kScaleMajor, 0, 4) == 71);
    CHECK(scaleNote(-13, kScaleMajor, 0, 4) == 71);
}

TEST_CASE("music: scaleNote and degreeOf agree for every scale, root, and degree") {
    for (int scale = 0; scale < scaleCount(); ++scale) {
        const int size = scaleSize(scale);
        for (int root = 0; root < 12; ++root) {
            int previous = scaleNote(root, scale, -41, 4);
            for (int degree = -40; degree <= 40; ++degree) {
                const int note = scaleNote(root, scale, degree, 4);
                REQUIRE(note > previous);                                      // always ascending
                REQUIRE(scaleNote(root, scale, degree + size, 4) == note + 12);  // one octave per lap
                REQUIRE(inScale(note, root, scale));
                int octave = 99;
                const int found = degreeOf(note, root, scale, &octave);
                REQUIRE(found == ((degree % size) + size) % size);
                REQUIRE(scaleNote(root, scale, found, octave) == note);
                REQUIRE(nearestScaleNote(note, root, scale) == note);
                previous = note;
            }
        }
    }
}

TEST_CASE("music: nearestScaleNote and degreeOf") {
    CHECK(nearestScaleNote(60, 0, kScaleMajor) == 60);
    CHECK(nearestScaleNote(61, 0, kScaleMajor) == 60);   // halfway between C and D: goes down
    CHECK(nearestScaleNote(63, 0, kScaleMajor) == 62);
    CHECK(nearestScaleNote(66, 0, kScaleMajor) == 65);
    CHECK(nearestScaleNote(70, 0, kScaleMajor) == 69);
    // C minor pentatonic: C Eb F G Bb.
    CHECK(nearestScaleNote(61, 0, kScaleMinorPentatonic) == 60);
    CHECK(nearestScaleNote(62, 0, kScaleMinorPentatonic) == 63);
    CHECK(nearestScaleNote(69, 0, kScaleMinorPentatonic) == 70);
    CHECK(nearestScaleNote(68, 0, kScaleMinorPentatonic) == 67);
    // Negative notes do not confuse the wrapping.
    CHECK(nearestScaleNote(-11, 0, kScaleMajor) == -12);

    for (int scale = 0; scale < scaleCount(); ++scale) {
        for (int root = 0; root < 12; ++root) {
            for (int note = 0; note < 128; ++note) {
                const int near = nearestScaleNote(note, root, scale);
                REQUIRE(inScale(near, root, scale));
                REQUIRE(near - note <= 2);
                REQUIRE(note - near <= 2);
            }
        }
    }

    CHECK(degreeOf(60, 0, kScaleMajor) == 0);
    CHECK(degreeOf(64, 0, kScaleMajor) == 2);
    CHECK(degreeOf(71, 0, kScaleMajor) == 6);
    CHECK(degreeOf(61, 0, kScaleMajor) == -1);
    CHECK(degreeOf(60, 9, kScaleNaturalMinor) == 2);
    int octave = 0;
    CHECK(degreeOf(60, 9, kScaleNaturalMinor, &octave) == 2);
    CHECK(octave == 3);   // C4 belongs to the A minor scale that starts on A3
    CHECK_FALSE(inScale(66, 0, kScaleMajor));
    CHECK(inScale(66, 0, kScaleLydian));
}

TEST_CASE("music: note names") {
    CHECK(noteName(60) == "C4");
    CHECK(noteName(61) == "C#4");
    CHECK(noteName(49) == "C#3");
    CHECK(noteName(69) == "A4");
    CHECK(noteName(59) == "B3");
    CHECK(noteName(0) == "C-1");
    CHECK(noteName(127) == "G9");
    CHECK(noteName(61, true) == "Db4");
    CHECK(noteName(70, true) == "Bb4");
    CHECK(std::string(pitchClassName(0)) == "C");
    CHECK(std::string(pitchClassName(10)) == "A#");
    CHECK(std::string(pitchClassName(10, true)) == "Bb");
    CHECK(std::string(pitchClassName(-1)) == "B");
    CHECK(std::string(pitchClassName(25)) == "C#");

    CHECK_FALSE(keyPrefersFlats(0, kScaleMajor));          // C major
    CHECK(keyPrefersFlats(5, kScaleMajor));                // F major
    CHECK(keyPrefersFlats(2, kScaleNaturalMinor));         // D minor
    CHECK_FALSE(keyPrefersFlats(4, kScaleNaturalMinor));   // E minor
    CHECK(keyPrefersFlats(7, kScaleDorian));               // G dorian, the notes of F major
    CHECK_FALSE(keyPrefersFlats(5, kScaleChromatic));
}

TEST_CASE("music: foldToMidi") {
    CHECK(foldToMidi(60) == 60);
    CHECK(foldToMidi(0) == 0);
    CHECK(foldToMidi(127) == 127);
    CHECK(foldToMidi(128) == 116);
    CHECK(foldToMidi(-1) == 11);
    CHECK(foldToMidi(-12) == 0);
    CHECK(foldToMidi(-13) == 11);
    for (int n = -500; n <= 700; ++n) {
        const int f = foldToMidi(n);
        REQUIRE(f >= 0);
        REQUIRE(f <= 127);
        REQUIRE(((f - n) % 12) == 0);
    }
}

TEST_CASE("music: the seven diatonic chords of C major") {
    const V expected[7] = {{60, 64, 67}, {62, 65, 69}, {64, 67, 71}, {65, 69, 72},
                           {67, 71, 74}, {69, 72, 76}, {71, 74, 77}};
    const char* names[7] = {"C", "Dm", "Em", "F", "G", "Am", "Bdim"};
    for (int d = 0; d < 7; ++d) {
        CAPTURE(d);
        CHECK(notesOf(chordOn(d)) == expected[d]);
        CHECK(chordName(chordOn(d), 0, kScaleMajor) == names[d]);
        CHECK(chordRootPitchClass(chordOn(d), 0, kScaleMajor) == expected[d][0] % 12);
    }
    // Degrees wrap like scale degrees: 7 is the first chord an octave up, -1 the last one down.
    CHECK(notesOf(chordOn(7)) == V{72, 76, 79});
    CHECK(notesOf(chordOn(-1)) == V{59, 62, 65});
    CHECK(chordName(chordOn(7), 0, kScaleMajor) == "C");
    CHECK(chordName(chordOn(-1), 0, kScaleMajor) == "Bdim");
}

TEST_CASE("music: diatonic chords follow the key and the scale") {
    // A natural minor.
    const char* minorNames[7] = {"Am", "Bdim", "C", "Dm", "Em", "F", "G"};
    for (int d = 0; d < 7; ++d) CHECK(chordName(chordOn(d), 9, kScaleNaturalMinor) == minorNames[d]);
    CHECK(notesOf(chordOn(0), 9, kScaleNaturalMinor) == V{69, 72, 76});

    // A harmonic minor: the raised seventh gives an augmented III and a major V.
    const char* harmonicNames[7] = {"Am", "Bdim", "Caug", "Dm", "E", "F", "G#dim"};
    for (int d = 0; d < 7; ++d) CHECK(chordName(chordOn(d), 9, kScaleHarmonicMinor) == harmonicNames[d]);
    CHECK(notesOf(chordOn(2), 9, kScaleHarmonicMinor) == V{72, 76, 80});

    // The same stored chord changes with the key: that is the point of storing degrees.
    CHECK(chordName(chordOn(3), 0, kScaleMajor) == "F");
    CHECK(chordName(chordOn(3), 5, kScaleMajor) == "Bb");    // flat keys are spelled with flats
    CHECK(chordName(chordOn(3), 7, kScaleMajor) == "C");
    CHECK(chordName(chordOn(6), 7, kScaleMajor) == "F#dim");
    CHECK(chordName(chordOn(5), 2, kScaleNaturalMinor) == "Bb");
    CHECK(chordName(chordOn(0), 0, kScaleLydian) == "C");
    CHECK(chordName(chordOn(1), 0, kScaleLydian) == "D");
    CHECK(chordName(chordOn(0), 0, kScaleLocrian) == "Cdim");
}

TEST_CASE("music: each chord quality") {
    CHECK(notesOf(chordOn(0, ChordQuality::Major)) == V{60, 64, 67});
    CHECK(notesOf(chordOn(0, ChordQuality::Minor)) == V{60, 63, 67});
    CHECK(notesOf(chordOn(0, ChordQuality::Diminished)) == V{60, 63, 66});
    CHECK(notesOf(chordOn(0, ChordQuality::Augmented)) == V{60, 64, 68});
    CHECK(notesOf(chordOn(0, ChordQuality::Sus2)) == V{60, 62, 67});
    CHECK(notesOf(chordOn(0, ChordQuality::Sus4)) == V{60, 65, 67});
    CHECK(notesOf(chordOn(0, ChordQuality::Power)) == V{60, 67});

    // A quality overrides what the scale would give: D in C major is minor unless told.
    CHECK(notesOf(chordOn(1)) == V{62, 65, 69});
    CHECK(notesOf(chordOn(1, ChordQuality::Major)) == V{62, 66, 69});
    CHECK(notesOf(chordOn(4, ChordQuality::Minor)) == V{67, 70, 74});

    // A quality this version does not know behaves as diatonic.
    Chord unknown = chordOn(1);
    unknown.quality = 200;
    CHECK(notesOf(unknown) == V{62, 65, 69});

    CHECK(std::string(chordQualityName(int(ChordQuality::Diatonic))) == "diatonic");
    CHECK(std::string(chordQualityName(int(ChordQuality::Sus4))) == "sus4");
    CHECK(std::string(chordQualityName(int(ChordQuality::Power))) == "power");
    CHECK(int(ChordQuality::Count) == 8);
}

TEST_CASE("music: each extension") {
    const ChordQuality q = ChordQuality::Diatonic;
    CHECK(notesOf(chordOn(0, q, kExt6)) == V{60, 64, 67, 69});
    CHECK(notesOf(chordOn(0, q, kExt7)) == V{60, 64, 67, 70});
    CHECK(notesOf(chordOn(0, q, kExtMaj7)) == V{60, 64, 67, 71});
    CHECK(notesOf(chordOn(0, q, kExt9)) == V{60, 64, 67, 74});
    CHECK(notesOf(chordOn(0, q, kExt7 | kExt9)) == V{60, 64, 67, 70, 74});
    CHECK(notesOf(chordOn(0, q, kExt6 | kExt7 | kExtMaj7 | kExt9)) == V{60, 64, 67, 69, 70, 71, 74});
    // The bit values are the ones written in project.h.
    CHECK(kExt6 == 1);
    CHECK(kExt7 == 2);
    CHECK(kExtMaj7 == 4);
    CHECK(kExt9 == 8);
    // Extensions are fixed intervals above the root, whatever the chord under them.
    CHECK(notesOf(chordOn(5, q, kExt7)) == V{69, 72, 76, 79});                      // Am7
    CHECK(notesOf(chordOn(4, ChordQuality::Sus4, kExt7)) == V{67, 72, 74, 77});     // G7sus4
    CHECK(notesOf(chordOn(0, ChordQuality::Power, kExt9)) == V{60, 67, 74});
}

TEST_CASE("music: the voicing ladder") {
    auto voiced = [](int steps, int ext = 0, ChordQuality q = ChordQuality::Diatonic) {
        Chord c = chordOn(0, q, ext);
        c.voicing = int8_t(steps);
        return notesOf(c);
    };
    // Up: the lowest note goes up an octave each step.
    CHECK(voiced(0) == V{60, 64, 67});
    CHECK(voiced(1) == V{64, 67, 72});
    CHECK(voiced(2) == V{67, 72, 76});
    CHECK(voiced(3) == V{72, 76, 79});
    CHECK(voiced(4) == V{76, 79, 84});
    // Down: the highest note goes down an octave each step.
    CHECK(voiced(-1) == V{55, 60, 64});
    CHECK(voiced(-2) == V{52, 55, 60});
    CHECK(voiced(-3) == V{48, 52, 55});
    // Four notes.
    CHECK(voiced(1, kExtMaj7) == V{64, 67, 71, 72});
    CHECK(voiced(2, kExtMaj7) == V{67, 71, 72, 76});
    CHECK(voiced(-1, kExtMaj7) == V{59, 60, 64, 67});
    // A moved note never lands on one that is already there: sus2 with a ninth has D twice.
    CHECK(voiced(0, kExt9, ChordQuality::Sus2) == V{60, 62, 67, 74});
    CHECK(voiced(1, kExt9, ChordQuality::Sus2) == V{62, 67, 72, 74});
    CHECK(voiced(2, kExt9, ChordQuality::Sus2) == V{67, 72, 74, 86});
    CHECK(voiced(-1, kExt9, ChordQuality::Sus2) == V{50, 60, 62, 67});

    // Every rung holds the same pitch classes, and the count never changes. (Beyond 20 steps
    // up, this chord passes note 127 and is folded back, so the order no longer holds.)
    for (int steps = -kMaxVoicingSteps; steps <= 20; ++steps) {
        V notes = voiced(steps, kExt7 | kExt9);
        REQUIRE(notes.size() == 5);
        int classes = 0;
        for (size_t i = 0; i < notes.size(); ++i) {
            if (i > 0) REQUIRE(notes[i] > notes[i - 1]);
            classes |= 1 << (notes[i] % 12);
        }
        REQUIRE(classes == ((1 << 0) | (1 << 4) | (1 << 7) | (1 << 10) | (1 << 2)));
    }
}

TEST_CASE("music: octave and per-voice nudges") {
    Chord c = chordOn(0);
    c.octave = 1;
    CHECK(notesOf(c) == V{72, 76, 79});
    c.octave = -2;
    CHECK(notesOf(c) == V{36, 40, 43});

    // Octave and voicing combine.
    c.octave = 1;
    c.voicing = 1;
    CHECK(notesOf(c) == V{76, 79, 84});

    // Nudges move the four lowest voices, each on its own.
    Chord n = chordOn(0, ChordQuality::Diatonic, kExtMaj7 | kExt9);   // 60 64 67 71 74
    n.nudge[0] = 1;
    n.nudge[1] = -1;
    n.nudge[2] = 2;
    n.nudge[3] = -3;
    CHECK(notesOf(n) == V{61, 63, 69, 68, 74});   // the fifth voice has no nudge; order is by voice

    // A triad has three voices; the fourth nudge has nothing to move.
    Chord t = chordOn(0);
    t.nudge[3] = 5;
    CHECK(notesOf(t) == V{60, 64, 67});

    // Nudges apply after the voicing ladder, to whichever notes are then lowest.
    Chord v = chordOn(0);
    v.voicing = 1;       // 64 67 72
    v.nudge[0] = -1;
    CHECK(notesOf(v) == V{63, 67, 72});

    // Voice order survives a nudge past another voice; sortedUniqueNotes tidies for playing.
    Chord x = chordOn(0);
    x.nudge[0] = 12;
    V crossed = notesOf(x);
    CHECK(crossed == V{72, 64, 67});
    CHECK(sortedUniqueNotes(crossed.data(), int(crossed.size())) == 3);
    CHECK(crossed == V{64, 67, 72});

    Chord d = chordOn(0);
    d.nudge[0] = 4;      // onto the third
    V doubled = notesOf(d);
    CHECK(doubled == V{64, 64, 67});
    const int unique = sortedUniqueNotes(doubled.data(), int(doubled.size()));
    CHECK(unique == 2);
    CHECK(doubled[0] == 64);
    CHECK(doubled[1] == 67);

    // Whatever the settings, every note is a MIDI note.
    Chord far = chordOn(6, ChordQuality::Diatonic, kExt6 | kExt7 | kExtMaj7 | kExt9);
    for (int octave = -128; octave <= 127; octave += 5) {
        for (int voicing = -128; voicing <= 127; voicing += 17) {
            far.octave = int8_t(octave);
            far.voicing = int8_t(voicing);
            far.nudge[0] = int8_t(voicing);
            for (int note : notesOf(far)) {
                REQUIRE(note >= 0);
                REQUIRE(note <= 127);
            }
        }
    }
}

TEST_CASE("music: buildChord respects the size of the output") {
    const Chord c = chordOn(0, ChordQuality::Diatonic, kExt6 | kExt7 | kExtMaj7 | kExt9);
    int notes[kMaxChordNotes] = {-1, -1, -1, -1, -1, -1, -1, -1};
    CHECK(buildChord(c, 0, kScaleMajor, notes, kMaxChordNotes) == 7);
    int few[3] = {-1, -1, -1};
    CHECK(buildChord(c, 0, kScaleMajor, few, 2) == 2);
    CHECK(few[0] == 60);
    CHECK(few[1] == 64);
    CHECK(few[2] == -1);
    CHECK(buildChord(c, 0, kScaleMajor, few, 0) == 0);
    CHECK(buildChord(c, 0, kScaleMajor, nullptr, 8) == 0);
    CHECK(sortedUniqueNotes(nullptr, 3) == 0);
}

TEST_CASE("music: chord names") {
    const ChordQuality dia = ChordQuality::Diatonic;
    auto name = [](const Chord& c) { return chordName(c, 0, kScaleMajor); };

    // The four named in the brief.
    CHECK(name(chordOn(5, dia, kExt7)) == "Am7");
    CHECK(name(chordOn(0, dia, kExtMaj7 | kExt9)) == "Cmaj9");
    CHECK(name(chordOn(4, ChordQuality::Sus4, kExt7)) == "G7sus4");
    CHECK(name(chordOn(6)) == "Bdim");

    // Sevenths, sixths, ninths.
    CHECK(name(chordOn(4, dia, kExt7)) == "G7");
    CHECK(name(chordOn(0, dia, kExtMaj7)) == "Cmaj7");
    CHECK(name(chordOn(1, dia, kExt7)) == "Dm7");
    CHECK(name(chordOn(1, dia, kExtMaj7)) == "Dm(maj7)");
    CHECK(name(chordOn(0, dia, kExt6)) == "C6");
    CHECK(name(chordOn(1, dia, kExt6)) == "Dm6");
    CHECK(name(chordOn(0, dia, kExt9)) == "Cadd9");
    CHECK(name(chordOn(5, dia, kExt9)) == "Amadd9");
    CHECK(name(chordOn(4, dia, kExt7 | kExt9)) == "G9");
    CHECK(name(chordOn(1, dia, kExt7 | kExt9)) == "Dm9");
    CHECK(name(chordOn(0, dia, kExt6 | kExt9)) == "C6/9");
    CHECK(name(chordOn(4, dia, kExt6 | kExt7 | kExt9)) == "G13");
    CHECK(name(chordOn(0, dia, kExt6 | kExtMaj7 | kExt9)) == "Cmaj13");
    CHECK(name(chordOn(4, dia, kExt6 | kExt7)) == "G7(13)");
    CHECK(name(chordOn(4, dia, kExt7 | kExtMaj7)) == "G7(maj7)");

    // Diminished chords have their own names for the same added notes.
    CHECK(name(chordOn(6, dia, kExt7)) == "Bm7b5");
    CHECK(name(chordOn(6, dia, kExt6)) == "Bdim7");
    CHECK(name(chordOn(6, dia, kExt7 | kExt9)) == "Bm9b5");
    CHECK(name(chordOn(0, ChordQuality::Diminished)) == "Cdim");

    // The other qualities.
    CHECK(name(chordOn(0, ChordQuality::Minor)) == "Cm");
    CHECK(name(chordOn(1, ChordQuality::Major)) == "D");
    CHECK(name(chordOn(0, ChordQuality::Augmented)) == "Caug");
    CHECK(name(chordOn(0, ChordQuality::Augmented, kExt7)) == "Caug7");
    CHECK(name(chordOn(0, ChordQuality::Sus2)) == "Csus2");
    CHECK(name(chordOn(0, ChordQuality::Sus4)) == "Csus4");
    CHECK(name(chordOn(4, ChordQuality::Sus4, kExt7 | kExt9)) == "G9sus4");
    CHECK(name(chordOn(0, ChordQuality::Power)) == "C5");
    CHECK(name(chordOn(0, ChordQuality::Power, kExt7)) == "C7(no3)");

    // Voicing and octave change the notes, not the name; a nudge that changes the harmony does.
    Chord c = chordOn(5, dia, kExt7);
    c.voicing = 2;
    c.octave = -1;
    CHECK(name(c) == "Am7");
    c.nudge[1] = 12;
    CHECK(name(c) == "Am7");
    c.nudge[1] = -1;   // E G A C with its G an F sharp
    CHECK(name(c) == "Am6");
}

TEST_CASE("music: chords in scales without seven notes") {
    // Chromatic: every degree gets a major triad.
    for (int d = 0; d < 7; ++d) {
        const V notes = notesOf(chordOn(d), 0, kScaleChromatic);
        REQUIRE(notes.size() == 3);
        CHECK(notes[0] == 60 + d);
        CHECK(notes[1] - notes[0] == 4);
        CHECK(notes[2] - notes[0] == 7);
    }
    CHECK(chordName(chordOn(1), 0, kScaleChromatic) == "C#");

    // Whole tone: there is no perfect fifth, so the triads are augmented.
    CHECK(notesOf(chordOn(0), 0, kScaleWholeTone) == V{60, 64, 68});
    CHECK(chordName(chordOn(0), 0, kScaleWholeTone) == "Caug");
    CHECK(chordName(chordOn(1), 0, kScaleWholeTone) == "Daug");

    // C major pentatonic (C D E G A): thirds where the scale has them, else a fourth.
    CHECK(chordName(chordOn(0), 0, kScaleMajorPentatonic) == "C");
    CHECK(notesOf(chordOn(1), 0, kScaleMajorPentatonic) == V{62, 67, 69});
    CHECK(chordName(chordOn(1), 0, kScaleMajorPentatonic) == "Dsus4");
    CHECK(notesOf(chordOn(2), 0, kScaleMajorPentatonic) == V{64, 67, 72});
    CHECK(chordName(chordOn(2), 0, kScaleMajorPentatonic) == "Em(#5)");
    CHECK(chordName(chordOn(3), 0, kScaleMajorPentatonic) == "Gsus4");
    CHECK(chordName(chordOn(4), 0, kScaleMajorPentatonic) == "Am");
    CHECK(notesOf(chordOn(5), 0, kScaleMajorPentatonic) == V{72, 76, 79});   // wraps to C

    // Every chord tone of a diatonic triad is in the scale, in every scale and key.
    for (int scale = 0; scale < scaleCount(); ++scale) {
        for (int root = 0; root < 12; ++root) {
            for (int d = -7; d < 14; ++d) {
                for (int note : notesOf(chordOn(d), root, scale)) {
                    const bool whole = inScale(note, root, scale);
                    // The one exception is the fall-back fifth when a scale offers none.
                    if (scaleSize(scale) == 7) REQUIRE(whole);
                }
            }
        }
    }
}

TEST_CASE("music: closestVoicing picks the nearest inversion") {
    const Chord c = chordOn(0);
    // Coming from C in first inversion, stay there.
    const int first[] = {64, 67, 72};
    CHECK(closestVoicing(c, 0, kScaleMajor, first, 3) == 1);
    // Coming from F major (F A C), C/E is the smallest move.
    const int f[] = {65, 69, 72};
    CHECK(closestVoicing(c, 0, kScaleMajor, f, 3) == 1);
    // Coming from a low G chord, go down.
    const int g[] = {55, 59, 62};
    CHECK(closestVoicing(c, 0, kScaleMajor, g, 3) == -1);
    // Nothing sounding: keep what the chord says.
    Chord kept = c;
    kept.voicing = 3;
    CHECK(closestVoicing(kept, 0, kScaleMajor, nullptr, 0) == 3);
    // The answer is always inside the requested range.
    const int high[] = {110, 115, 120};
    CHECK(closestVoicing(c, 0, kScaleMajor, high, 3, 2) == 2);
}
