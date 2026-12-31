// SPDX-License-Identifier: GPL-3.0-or-later
// Scales, note names, and chords. Pure functions; no state.
//
// Conventions used everywhere in this file:
//   - Notes are MIDI numbers. Middle C is 60 and is called "C4".
//   - `root` is a pitch class, 0 = C .. 11 = B (any integer is wrapped).
//   - `scale` is an index into the scale table (Arrangement::scale). Out-of-range indexes
//     fall back to major.
//   - Degrees count scale steps from the root, starting at 0, and may be any integer:
//     degree == scaleSize() is the root an octave up, degree -1 the note below the root.
#pragma once

#include <cstdint>
#include <string>

#include "model/project.h"

namespace nr {

// ---- scales ----

enum Scale : uint8_t {
    kScaleMajor = 0,
    kScaleNaturalMinor,
    kScaleDorian,
    kScalePhrygian,
    kScaleLydian,
    kScaleMixolydian,
    kScaleLocrian,
    kScaleHarmonicMinor,
    kScaleMelodicMinor,
    kScaleMajorPentatonic,
    kScaleMinorPentatonic,
    kScaleBlues,
    kScaleWholeTone,
    kScaleChromatic,
    kScaleCount
};

struct ScaleInfo {
    const char* name;       // "major", "natural minor", ...
    int size;               // notes per octave
    int8_t steps[12];       // semitones above the root, ascending; `size` entries are used
    int8_t parentMajor;     // semitones from the root up to the related major key, -1 = none
};

int scaleCount();
const ScaleInfo& scaleInfo(int scale);
const char* scaleName(int scale);
int scaleSize(int scale);

// The MIDI note of a scale degree. scaleNote(0, kScaleMajor, 0, 4) is 60. The result is not
// clamped to 0..127; use foldToMidi() before sending it anywhere.
int scaleNote(int root, int scale, int degree, int octave);

// The scale note closest to `note`. A note halfway between two scale notes goes down.
int nearestScaleNote(int note, int root, int scale);

// The degree (0 .. scaleSize-1) of a note in the scale, or -1 when it is not in the scale.
// When octaveOut is given and the note is in the scale, it receives the octave for which
// scaleNote(root, scale, degree, *octaveOut) == note.
int degreeOf(int note, int root, int scale, int* octaveOut = nullptr);

bool inScale(int note, int root, int scale);

// Moves a note by whole octaves into 0..127.
int foldToMidi(int note);

// ---- names ----

// "C", "C#", ... or with flats "Db", "Eb", ...
const char* pitchClassName(int pitchClass, bool flats = false);
// "C#3". Octave numbers follow the convention above (60 = "C4").
std::string noteName(int note, bool flats = false);
// True when the key is normally written with flats (F major, D minor, G dorian, ...).
bool keyPrefersFlats(int root, int scale);

// ---- chords ----

// Values of Chord::quality.
enum class ChordQuality : uint8_t {
    Diatonic = 0,   // whatever triad the scale gives on this degree
    Major,
    Minor,
    Diminished,
    Augmented,
    Sus2,
    Sus4,
    Power,          // root and fifth only
    Count
};

// Bits of Chord::extensions. Each adds a fixed interval above the chord's root.
enum ChordExtension : uint8_t {
    kExt6 = 1,      // major sixth, 9 semitones
    kExt7 = 2,      // minor seventh, 10 semitones (the 7 of "m7" and of a dominant 7)
    kExtMaj7 = 4,   // major seventh, 11 semitones
    kExt9 = 8       // major ninth, 14 semitones
};

constexpr int kMaxChordNotes = 8;    // a triad plus all four extensions is 7
constexpr int kChordBaseOctave = 4;  // Chord::octave 0 puts the chord's root in octave 4
constexpr int kMaxVoicingSteps = 24;

const char* chordQualityName(int quality);   // "diatonic", "major", ...

// Builds the notes of a chord in the given key and returns how many were written (at most
// maxNotes; kMaxChordNotes is always enough).
//
//   1. Root: scaleNote(root, scale, chord.degree, kChordBaseOctave).
//   2. Triad: for Diatonic, a stack of thirds in the scale (degree, degree + 2, degree + 4).
//      In scales that do not have seven notes, the third and fifth are the nearest fitting
//      scale notes instead. The other qualities use fixed intervals.
//   3. Extensions: fixed intervals above the root (see ChordExtension).
//   4. Voicing ladder: each positive step moves the lowest note up an octave, each negative
//      step moves the highest note down an octave. A note that would land on one already in
//      the chord moves a further octave.
//   5. Chord::octave shifts everything by octaves.
//   6. Chord::nudge[i] is added to voice i, for the four lowest voices.
//   7. Every note is folded into 0..127.
//
// notesOut is in voice order: ascending before the nudges, and each nudge moves its own voice
// without re-sorting, so voice i is always the i-th hand of the clock-face editor. Nudges can
// therefore put two voices on one note, or out of order. Use sortedUniqueNotes() when the
// notes are going to an instrument.
int buildChord(const Chord& chord, int root, int scale, int* notesOut, int maxNotes);

// Sorts notes ascending and removes repeats, in place. Returns the new count.
int sortedUniqueNotes(int* notes, int count);

// The chord's root as a pitch class, before voicing and nudges (chordShape().root is after them).
int chordRootPitchClass(const Chord& chord, int root, int scale);

// What a note is in its chord.
enum class ChordRole : uint8_t {
    Root = 0,
    Third,     // a suspended second or fourth too
    Fifth,
    Sixth,
    Seventh,   // the diminished seventh of a dim7 too
    Ninth,
    Other      // a note only a nudge makes: a flat ninth, an eleventh, ...
};

constexpr int kChordHands = 4;   // the voices Chord::nudge moves, lowest first: the clock face's hands

// The chord's notes as buildChord() makes them (nudged, in voice order, before the fold into
// 0..127), each with what it was in the chord before its nudge. `out` holds kMaxChordNotes.
struct ChordVoice {
    int note = 0;
    ChordRole role = ChordRole::Root;
};
int chordVoices(const Chord& chord, int root, int scale, ChordVoice* out);

// True when a nudge moves a voice the chord has.
bool chordNudged(const Chord& chord, int root, int scale);

// A chord as its root and the intervals above it. A chord nobody has nudged is what it was stored
// as. A nudged one is read from the notes that sound, so its name and what follows it (model/
// chord_follow.h) are those of the chord that is heard: C E G with the G nudged to A is Am.
struct ChordTone {
    int8_t interval = 0;   // 0..11
    ChordRole role = ChordRole::Root;
};
struct ChordShape {
    int root = 0;            // pitch class
    int third = 0;           // 4, 3, 5 (sus4), 2 (sus2), or 0 for none
    int fifth = 7;           // 7, 6, 8, or -1 for none (a nudged chord only)
    uint8_t extensions = 0;  // ChordExtension bits
    uint16_t extra = 0;      // a bit for each interval nothing above covers
    int count = 0;           // tones, each interval once, the root first
    ChordTone tone[kMaxChordNotes];
};
ChordShape chordShape(const Chord& chord, int root, int scale);

// The chord on another step of the voicing ladder, each nudge staying with the note it moves.
Chord withVoicing(const Chord& chord, int root, int scale, int voicing);

// "Am7", "Cmaj9", "G7sus4", "Bdim". Voicing and octave do not change the name. Nudges do when they
// change what sounds: see chordShape().
std::string chordName(const Chord& chord, int root, int scale);

// The Chord::voicing value (within -range..range) whose notes lie closest to the notes that
// are sounding now. This is the "closest inversion" used for voice leading. With no previous
// notes it returns chord.voicing.
int closestVoicing(const Chord& chord, int root, int scale, const int* prevNotes, int prevCount,
                   int range = 4);

}  // namespace nr
