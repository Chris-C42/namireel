// SPDX-License-Identifier: GPL-3.0-or-later
// The chord surface's harmony (DESIGN.md section 7, "Play"): which chord each button plays, how
// the free thumb's stick bends its quality, what the shoulders add, and voice leading. Pure
// functions over model/music.h; the surface itself is ui/rooms/chord_surface.h.
//
// A played chord is stored as a Chord (degree, quality, extensions, voicing, octave), so a
// chord kept in the progression follows a later change of key.
#pragma once

#include <cstdint>
#include <string>

#include "model/music.h"

namespace nr {

// The eight ways the stick bends a chord. Each is a direction of the stick (see
// bendOfDirection): the everyday ones on the four arms, the darker ones low.
enum class ChordBend : uint8_t {
    None = 0,
    Seventh,      // up: the key's own seventh on this degree (Cmaj7, Dm7, G7, Bm7b5 in C major)
    Ninth,        // up-right: the same with a ninth (Cmaj9, Dm9, G9)
    Dominant7,    // right: a major triad with a minor seventh, on any degree (D7, E7: borrowed dominants)
    Augmented,    // down-right
    Flip,         // down: major becomes minor and minor (or diminished) becomes major
    Diminished,   // down-left
    Sus4,         // left
    SixSus2,      // up-left: a sixth on a major chord (C6), sus2 on a minor or diminished one (Dsus2)
    Count
};

// Stick directions: 0 is up, then clockwise in eighths of a turn (1 up-right, 2 right, ...
// 7 up-left); -1 is the stick at rest.
ChordBend bendOfDirection(int direction);
int directionOfBend(ChordBend bend);   // -1 for None
// Short names for the hint bar and the chord banner: "7", "9", "dom 7", "aug", "flip", "dim",
// "sus4", "6 / sus2"; "" for None.
const char* bendName(ChordBend bend);

// The direction a stick points, with a dead zone that is wider to enter than to leave, so a
// stick resting near its edge does not flicker: `held` is the direction it had last time.
// Axes as InputFrame: -1..1, up and right positive.
int stickDirection(float x, float y, int held);
constexpr float kBendEnter = 0.5f;   // a stick counts once pushed this far ...
constexpr float kBendLeave = 0.35f;  // ... and stops counting when it comes back under this

// The degree a play button sounds: buttons 0..6 are degrees 0..6, button 7 the octave above
// the first (degree scaleSize), in the order Down, Left, Up, Right, B, Y, X, A.
int chordButtonDegree(int button, int scaleSize);

// What the shoulders add while held: L1 a sixth, R1 a seventh, L2 a major seventh, R2 a ninth.
uint8_t shoulderExtensions(bool l1, bool r1, bool l2, bool r2);

// The extension bit of the key's own seventh above a degree: kExtMaj7 or kExt7, or kExt6 when
// the seventh is diminished (the seventh degree of harmonic minor). Scales without seven notes
// take the nearest seventh they hold, by the triad's third.
uint8_t diatonicSeventh(int degree, int root, int scale);

// The third of the triad the scale gives on a degree, in semitones (3 or 4 in most scales).
int diatonicThird(int degree, int root, int scale);

// A chord on a degree with a bend and extra extensions, at voicing 0 and octave 0.
Chord playedChord(int degree, ChordBend bend, uint8_t extensions, int root, int scale);

// The same bend applied to a chord that already has a quality and extensions (one kept in the
// progression): the bend's own quality replaces the chord's, its extensions are added, and the
// voicing and octave stay. A bend of None returns the chord with the extensions added.
Chord bentChord(const Chord& chord, ChordBend bend, uint8_t extensions, int root, int scale);

// Voice leading: the voicing within center - range .. center + range whose notes lie closest to
// the notes that sounded before (measured as closestVoicing() measures). Ties go to the one
// nearest the center. Without notes before, returns `center`.
int leadVoicing(const Chord& chord, int root, int scale, const int* prevNotes, int prevCount, int center,
                int range);

// The notes an instrument should get for a chord: buildChord() sorted, without repeats, at most
// kMaxChordNotes. Returns the count.
int chordNotes(const Chord& chord, int root, int scale, int* notesOut);

// The chord's name with its bass when that is not its root, "C/E", "Dm7/C". Writes into a
// buffer so a frame can name chords without touching the heap; returns `out`.
const char* fullChordName(const Chord& chord, int root, int scale, char* out, int size);
// A name short enough for a key cap in the hint bar: chordName() without anything in brackets
// ("C7(maj7)" is "C7"; a nudged chord then ends in a star), with "maj" written "M" ("Cmaj9" is "CM9"), and without the bass.
const char* capChordName(const Chord& chord, int root, int scale, char* out, int size);

}  // namespace nr
