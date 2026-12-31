// SPDX-License-Identifier: GPL-3.0-or-later
#include "model/chord_play.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace nr {

namespace {

// Direction 0 (up) round to 7 (up-left).
const ChordBend kByDirection[8] = {ChordBend::Seventh,   ChordBend::Ninth, ChordBend::Dominant7,
                                   ChordBend::Augmented, ChordBend::Flip,  ChordBend::Diminished,
                                   ChordBend::Sus4,      ChordBend::SixSus2};

int mod12(int v) {
    const int m = v % 12;
    return m < 0 ? m + 12 : m;
}

// Copies a string into a fixed buffer, cut short if it must be.
const char* copyOut(const std::string& s, char* out, int size) {
    if (!out || size <= 0) return "";
    const size_t n = std::min(s.size(), size_t(size - 1));
    std::memcpy(out, s.data(), n);
    out[n] = '\0';
    return out;
}

}  // namespace

ChordBend bendOfDirection(int direction) {
    if (direction < 0 || direction > 7) return ChordBend::None;
    return kByDirection[direction];
}

int directionOfBend(ChordBend bend) {
    for (int d = 0; d < 8; ++d)
        if (kByDirection[d] == bend) return d;
    return -1;
}

const char* bendName(ChordBend bend) {
    switch (bend) {
    case ChordBend::Seventh: return "7";
    case ChordBend::Ninth: return "9";
    case ChordBend::Dominant7: return "dom 7";
    case ChordBend::Augmented: return "aug";
    case ChordBend::Flip: return "flip";
    case ChordBend::Diminished: return "dim";
    case ChordBend::Sus4: return "sus4";
    case ChordBend::SixSus2: return "6 / sus2";
    default: return "";
    }
}

int stickDirection(float x, float y, int held) {
    const float mag = std::sqrt(x * x + y * y);
    const float need = held >= 0 ? kBendLeave : kBendEnter;
    if (!(mag >= need)) return -1;
    // Clockwise from up: atan2 of x over y.
    const float turn = std::atan2(x, y) / 6.2831853f;   // -0.5 .. 0.5
    int d = int(std::floor(turn * 8.f + 0.5f));
    d = ((d % 8) + 8) % 8;
    return d;
}

int chordButtonDegree(int button, int scaleSize) {
    button &= 7;
    return button < 7 ? button : scaleSize;
}

uint8_t shoulderExtensions(bool l1, bool r1, bool l2, bool r2) {
    return uint8_t((l1 ? kExt6 : 0) | (r1 ? kExt7 : 0) | (l2 ? kExtMaj7 : 0) | (r2 ? kExt9 : 0));
}

int diatonicThird(int degree, int root, int scale) {
    Chord c;
    c.degree = int8_t(degree);
    int notes[kMaxChordNotes];
    const int n = buildChord(c, root, scale, notes, kMaxChordNotes);
    // Root position: root, third, fifth in order. A scale with no third gives a power chord.
    return n >= 3 ? notes[1] - notes[0] : 0;
}

uint8_t diatonicSeventh(int degree, int root, int scale) {
    const int base = scaleNote(root, scale, degree, 0);
    const int third = diatonicThird(degree, root, scale);
    if (scaleSize(scale) == 7) {
        const int iv = scaleNote(root, scale, degree + 6, 0) - base;
        if (iv == 11) return kExtMaj7;
        if (iv == 10) return kExt7;
        if (iv == 9) return kExt6;   // a diminished seventh: dim7 over a diminished triad
    }
    // No regular sevenths: the one the scale holds, the major seventh first over a major third.
    const bool maj = inScale(base + 11, root, scale), min = inScale(base + 10, root, scale);
    if (third == 4 && maj) return kExtMaj7;
    if (min) return kExt7;
    if (maj) return kExtMaj7;
    return third == 4 ? kExtMaj7 : kExt7;
}

Chord playedChord(int degree, ChordBend bend, uint8_t extensions, int root, int scale) {
    Chord c;
    c.degree = int8_t(degree);
    return bentChord(c, bend, extensions, root, scale);
}

Chord bentChord(const Chord& chord, ChordBend bend, uint8_t extensions, int root, int scale) {
    Chord c = chord;
    c.extensions = uint8_t(c.extensions | extensions);
    const int degree = c.degree;
    // The third the chord has now: its own quality's, or the scale's for a diatonic chord.
    int third = 0;
    switch (ChordQuality(c.quality)) {
    case ChordQuality::Major: case ChordQuality::Augmented: third = 4; break;
    case ChordQuality::Minor: case ChordQuality::Diminished: third = 3; break;
    case ChordQuality::Diatonic: third = diatonicThird(degree, root, scale); break;
    default: third = 0; break;
    }
    switch (bend) {
    case ChordBend::Seventh: c.extensions |= diatonicSeventh(degree, root, scale); break;
    case ChordBend::Ninth: c.extensions |= uint8_t(diatonicSeventh(degree, root, scale) | kExt9); break;
    case ChordBend::Dominant7:
        c.quality = uint8_t(ChordQuality::Major);
        c.extensions |= kExt7;
        break;
    case ChordBend::Augmented: c.quality = uint8_t(ChordQuality::Augmented); break;
    case ChordBend::Flip: c.quality = uint8_t(third == 4 ? ChordQuality::Minor : ChordQuality::Major); break;
    case ChordBend::Diminished: c.quality = uint8_t(ChordQuality::Diminished); break;
    case ChordBend::Sus4: c.quality = uint8_t(ChordQuality::Sus4); break;
    case ChordBend::SixSus2:
        if (third == 4) c.extensions |= kExt6;
        else c.quality = uint8_t(ChordQuality::Sus2);
        break;
    default: break;
    }
    return c;
}

int leadVoicing(const Chord& chord, int root, int scale, const int* prevNotes, int prevCount, int center,
                int range) {
    center = clamp(center, -kMaxVoicingSteps, kMaxVoicingSteps);
    if (!prevNotes || prevCount <= 0) return center;
    range = clamp(range, 0, kMaxVoicingSteps);
    const int lo = std::max(-kMaxVoicingSteps, center - range), hi = std::min(kMaxVoicingSteps, center + range);

    int best = center;
    long bestCost = -1;
    Chord trial = chord;
    for (int v = lo; v <= hi; ++v) {
        trial.voicing = int8_t(v);
        int notes[kMaxChordNotes];
        const int n = buildChord(trial, root, scale, notes, kMaxChordNotes);
        // Each new note to its nearest old one, and each old note to its nearest new one, so
        // neither a stray new note nor an abandoned old one goes unnoticed.
        long cost = 0;
        for (int i = 0; i < n; ++i) {
            int nearest = 1 << 20;
            for (int j = 0; j < prevCount; ++j) nearest = std::min(nearest, std::abs(notes[i] - prevNotes[j]));
            cost += nearest;
        }
        for (int j = 0; j < prevCount; ++j) {
            int nearest = 1 << 20;
            for (int i = 0; i < n; ++i) nearest = std::min(nearest, std::abs(notes[i] - prevNotes[j]));
            cost += nearest;
        }
        if (bestCost < 0 || cost < bestCost || (cost == bestCost && std::abs(v - center) < std::abs(best - center))) {
            bestCost = cost;
            best = v;
        }
    }
    return best;
}

int chordNotes(const Chord& chord, int root, int scale, int* notesOut) {
    const int n = buildChord(chord, root, scale, notesOut, kMaxChordNotes);
    return sortedUniqueNotes(notesOut, n);
}

const char* fullChordName(const Chord& chord, int root, int scale, char* out, int size) {
    std::string name = chordName(chord, root, scale);
    int notes[kMaxChordNotes];
    const int n = chordNotes(chord, root, scale, notes);
    if (n > 0 && mod12(notes[0]) != chordShape(chord, root, scale).root) {
        name += "/";
        name += pitchClassName(notes[0], keyPrefersFlats(root, scale));
    }
    return copyOut(name, out, size);
}

const char* capChordName(const Chord& chord, int root, int scale, char* out, int size) {
    const std::string name = chordName(chord, root, scale);
    std::string s;
    int depth = 0;
    bool dropped = false;
    for (size_t i = 0; i < name.size(); ++i) {
        const char ch = name[i];
        if (ch == '(') {
            ++depth;
            dropped = true;
        } else if (ch == ')') {
            depth = depth > 0 ? depth - 1 : 0;
        } else if (depth == 0) {
            // "maj" is written "M", as chord charts do, so "Fmaj9" fits as "FM9".
            if (name.compare(i, 3, "maj") == 0) {
                s += 'M';
                i += 2;
            } else {
                s += ch;
            }
        }
    }
    // Of a nudged chord the brackets are what the nudge did: a star says there is more to it.
    if (dropped && chordNudged(chord, root, scale)) s += '*';
    return copyOut(s, out, size);
}

}  // namespace nr
