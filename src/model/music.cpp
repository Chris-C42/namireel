// SPDX-License-Identifier: GPL-3.0-or-later
#include "model/music.h"

#include <algorithm>
#include <cstdlib>

namespace nr {

namespace {

const ScaleInfo kScales[kScaleCount] = {
    {"major",            7,  {0, 2, 4, 5, 7, 9, 11},                  0},
    {"natural minor",    7,  {0, 2, 3, 5, 7, 8, 10},                  3},
    {"dorian",           7,  {0, 2, 3, 5, 7, 9, 10},                  10},
    {"phrygian",         7,  {0, 1, 3, 5, 7, 8, 10},                  8},
    {"lydian",           7,  {0, 2, 4, 6, 7, 9, 11},                  7},
    {"mixolydian",       7,  {0, 2, 4, 5, 7, 9, 10},                  5},
    {"locrian",          7,  {0, 1, 3, 5, 6, 8, 10},                  1},
    {"harmonic minor",   7,  {0, 2, 3, 5, 7, 8, 11},                  3},
    {"melodic minor",    7,  {0, 2, 3, 5, 7, 9, 11},                  3},
    {"major pentatonic", 5,  {0, 2, 4, 7, 9},                         0},
    {"minor pentatonic", 5,  {0, 3, 5, 7, 10},                        3},
    {"blues",            6,  {0, 3, 5, 6, 7, 10},                     3},
    {"whole tone",       6,  {0, 2, 4, 6, 8, 10},                     -1},
    {"chromatic",        12, {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11},  -1},
};

const char* const kSharpNames[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
const char* const kFlatNames[12] = {"C", "Db", "D", "Eb", "E", "F", "Gb", "G", "Ab", "A", "Bb", "B"};

const char* const kQualityNames[int(ChordQuality::Count)] = {
    "diatonic", "major", "minor", "diminished", "augmented", "sus2", "sus4", "power"};

int floorDiv(int a, int b) {
    int q = a / b;
    if ((a % b != 0) && ((a < 0) != (b < 0))) --q;
    return q;
}

int mod12(int v) {
    const int m = v % 12;
    return m < 0 ? m + 12 : m;
}

// Semitones above the chord's root. third == 0 means the chord has no third.
struct Triad {
    int third;
    int fifth;
};

Triad triadOf(const Chord& chord, int root, int scale) {
    switch (ChordQuality(chord.quality)) {
    case ChordQuality::Major:      return {4, 7};
    case ChordQuality::Minor:      return {3, 7};
    case ChordQuality::Diminished: return {3, 6};
    case ChordQuality::Augmented:  return {4, 8};
    case ChordQuality::Sus2:       return {2, 7};
    case ChordQuality::Sus4:       return {5, 7};
    case ChordQuality::Power:      return {0, 7};
    default: break;   // Diatonic, and any value this version does not know
    }

    const int base = scaleNote(root, scale, chord.degree, 0);
    if (scaleSize(scale) == 7) {
        return {scaleNote(root, scale, chord.degree + 2, 0) - base,
                scaleNote(root, scale, chord.degree + 4, 0) - base};
    }

    // Other scales have no regular thirds. Take the nearest thing to a triad that the scale
    // holds: a major or minor third (else a fourth or a second), and a perfect fifth (else
    // the altered fifth that makes a named chord with that third).
    Triad t = {4, 7};
    static const int thirds[4] = {4, 3, 5, 2};
    for (int iv : thirds) {
        if (inScale(base + iv, root, scale)) { t.third = iv; break; }
    }
    static const int fifthsMajor[3] = {7, 8, 6};
    static const int fifthsOther[3] = {7, 6, 8};
    const int* fifths = t.third == 4 ? fifthsMajor : fifthsOther;
    for (int i = 0; i < 3; ++i) {
        if (inScale(base + fifths[i], root, scale)) { t.fifth = fifths[i]; break; }
    }
    return t;
}

bool contains(const int* notes, int count, int value) {
    for (int i = 0; i < count; ++i) {
        if (notes[i] == value) return true;
    }
    return false;
}

// Builds the chord without the final fold and copy. Returns the note count. `roles`, when given,
// receives what each note is in the chord, before its nudge.
int buildRaw(const Chord& chord, int root, int scale, int* notes, ChordRole* roles = nullptr) {
    const Triad t = triadOf(chord, root, scale);
    const int base = scaleNote(root, scale, chord.degree, kChordBaseOctave);

    ChordRole own[kMaxChordNotes];
    ChordRole* const role = roles ? roles : own;
    int n = 0;
    auto add = [&](int note, ChordRole r) {
        role[n] = r;
        notes[n++] = note;
    };
    add(base, ChordRole::Root);
    if (t.third) add(base + t.third, ChordRole::Third);
    add(base + t.fifth, ChordRole::Fifth);
    if (chord.extensions & kExt6) add(base + 9, ChordRole::Sixth);
    if (chord.extensions & kExt7) add(base + 10, ChordRole::Seventh);
    if (chord.extensions & kExtMaj7) add(base + 11, ChordRole::Seventh);
    if (chord.extensions & kExt9) add(base + 14, ChordRole::Ninth);
    // Ascending already: the largest fifth is 8 and the extensions follow in order.

    int steps = clamp<int>(chord.voicing, -kMaxVoicingSteps, kMaxVoicingSteps);
    for (; steps > 0; --steps) {
        int v = notes[0] + 12;
        const ChordRole r = role[0];
        while (contains(notes + 1, n - 1, v)) v += 12;
        int i = 1;
        for (; i < n && notes[i] < v; ++i) {
            notes[i - 1] = notes[i];
            role[i - 1] = role[i];
        }
        notes[i - 1] = v;
        role[i - 1] = r;
    }
    for (; steps < 0; ++steps) {
        int v = notes[n - 1] - 12;
        const ChordRole r = role[n - 1];
        while (contains(notes, n - 1, v)) v -= 12;
        int i = n - 2;
        for (; i >= 0 && notes[i] > v; --i) {
            notes[i + 1] = notes[i];
            role[i + 1] = role[i];
        }
        notes[i + 1] = v;
        role[i + 1] = r;
    }

    const int shift = 12 * int(chord.octave);
    for (int i = 0; i < n; ++i) notes[i] += shift;
    for (int i = 0; i < n && i < kChordHands; ++i) notes[i] += chord.nudge[i];
    return n;
}

void addTone(ChordShape& s, int interval, ChordRole role) {
    for (int i = 0; i < s.count; ++i)
        if (s.tone[i].interval == interval) return;
    if (s.count >= kMaxChordNotes) return;
    s.tone[s.count].interval = int8_t(interval);
    s.tone[s.count].role = role;
    ++s.count;
}

// A chord as notes above a candidate root: `mask` has a bit for each interval that sounds, bit 0
// among them. Returns how far-fetched that reading is.
int readShape(unsigned mask, ChordShape& s) {
    auto has = [mask](int interval) { return ((mask >> interval) & 1u) != 0; };
    s.third = has(4) ? 4 : (has(3) ? 3 : (has(5) ? 5 : (has(2) ? 2 : 0)));
    s.fifth = has(7) ? 7 : -1;
    if (s.fifth < 0 && s.third == 3 && has(6)) s.fifth = 6;
    if (s.fifth < 0 && s.third == 4 && has(8)) s.fifth = 8;
    if (s.fifth < 0) s.fifth = has(6) ? 6 : (has(8) ? 8 : -1);
    s.extensions = uint8_t((has(9) ? kExt6 : 0) | (has(10) ? kExt7 : 0) | (has(11) ? kExtMaj7 : 0) |
                           (has(2) && s.third != 2 ? kExt9 : 0));
    s.extra = 0;
    static const int others[5] = {1, 3, 5, 6, 8};
    for (int interval : others)
        if (has(interval) && interval != s.third && interval != s.fifth) s.extra = uint16_t(s.extra | (1u << interval));

    int cost = s.third >= 3 && s.third <= 4 ? 0 : (s.third == 0 ? 5 : 3);
    const bool altered = (s.third == 3 && s.fifth == 6) || (s.third == 4 && s.fifth == 8);
    if (s.fifth != 7) cost += altered ? 2 : 3;
    for (int interval = 0; interval < 12; ++interval)
        if ((s.extra >> interval) & 1u) cost += 3;
    for (int bit = 0; bit < 4; ++bit)
        if ((s.extensions >> bit) & 1u) ++cost;
    if ((s.extensions & kExt7) && (s.extensions & kExtMaj7)) cost += 3;
    return cost;
}

// The tones of a shape whose third, fifth, extensions, and extra notes are set.
void fillTones(ChordShape& s) {
    s.count = 0;
    addTone(s, 0, ChordRole::Root);
    if (s.third > 0) addTone(s, s.third, ChordRole::Third);
    if (s.fifth > 0) addTone(s, s.fifth, ChordRole::Fifth);
    if (s.extensions & kExt7) addTone(s, 10, ChordRole::Seventh);
    if (s.extensions & kExtMaj7) addTone(s, 11, ChordRole::Seventh);
    // The sixth above a diminished triad is its seventh (dim7).
    const bool dim7 = s.third == 3 && s.fifth == 6 && !(s.extensions & (kExt7 | kExtMaj7));
    if (s.extensions & kExt6) addTone(s, 9, dim7 ? ChordRole::Seventh : ChordRole::Sixth);
    if (s.extensions & kExt9) addTone(s, 2, ChordRole::Ninth);
    for (int interval = 0; interval < 12; ++interval)
        if ((s.extra >> interval) & 1u) addTone(s, interval, ChordRole::Other);
}

}  // namespace

// ---- scales ----

int scaleCount() { return kScaleCount; }

const ScaleInfo& scaleInfo(int scale) {
    return kScales[(scale < 0 || scale >= kScaleCount) ? 0 : scale];
}

const char* scaleName(int scale) { return scaleInfo(scale).name; }

int scaleSize(int scale) { return scaleInfo(scale).size; }

int scaleNote(int root, int scale, int degree, int octave) {
    const ScaleInfo& s = scaleInfo(scale);
    const int oct = floorDiv(degree, s.size);
    const int index = degree - oct * s.size;
    return 12 * (octave + 1 + oct) + mod12(root) + s.steps[index];
}

int degreeOf(int note, int root, int scale, int* octaveOut) {
    const ScaleInfo& s = scaleInfo(scale);
    const int r = mod12(root);
    const int pc = mod12(note - r);
    for (int i = 0; i < s.size; ++i) {
        if (s.steps[i] != pc) continue;
        if (octaveOut) *octaveOut = floorDiv(note - r - pc, 12) - 1;
        return i;
    }
    return -1;
}

bool inScale(int note, int root, int scale) { return degreeOf(note, root, scale) >= 0; }

int nearestScaleNote(int note, int root, int scale) {
    // No scale in the table has a gap wider than three semitones, so this ends by d == 1 or 2;
    // the bound of 6 covers any scale at all.
    for (int d = 0; d <= 6; ++d) {
        if (inScale(note - d, root, scale)) return note - d;
        if (inScale(note + d, root, scale)) return note + d;
    }
    return note;
}

int foldToMidi(int note) {
    if (note < 0) note += 12 * ((-note + 11) / 12);
    if (note > 127) note -= 12 * ((note - 127 + 11) / 12);
    return note;
}

// ---- names ----

const char* pitchClassName(int pitchClass, bool flats) {
    return (flats ? kFlatNames : kSharpNames)[mod12(pitchClass)];
}

std::string noteName(int note, bool flats) {
    return std::string(pitchClassName(note, flats)) + std::to_string(floorDiv(note, 12) - 1);
}

bool keyPrefersFlats(int root, int scale) {
    const int parent = scaleInfo(scale).parentMajor;
    if (parent < 0) return false;
    switch (mod12(root + parent)) {
    case 5: case 10: case 3: case 8: case 1: return true;   // F, Bb, Eb, Ab, Db major
    default: return false;
    }
}

// ---- chords ----

const char* chordQualityName(int quality) {
    return kQualityNames[(quality < 0 || quality >= int(ChordQuality::Count)) ? 0 : quality];
}

int buildChord(const Chord& chord, int root, int scale, int* notesOut, int maxNotes) {
    if (!notesOut || maxNotes <= 0) return 0;
    int notes[kMaxChordNotes];
    const int n = std::min(buildRaw(chord, root, scale, notes), maxNotes);
    for (int i = 0; i < n; ++i) notesOut[i] = foldToMidi(notes[i]);
    return n;
}

int sortedUniqueNotes(int* notes, int count) {
    if (!notes || count <= 0) return 0;
    std::sort(notes, notes + count);
    return int(std::unique(notes, notes + count) - notes);
}

int chordRootPitchClass(const Chord& chord, int root, int scale) {
    return mod12(scaleNote(root, scale, chord.degree, 0));
}

int chordVoices(const Chord& chord, int root, int scale, ChordVoice* out) {
    int notes[kMaxChordNotes];
    ChordRole roles[kMaxChordNotes];
    const int n = buildRaw(chord, root, scale, notes, roles);
    for (int i = 0; i < n; ++i) {
        out[i].note = notes[i];
        out[i].role = roles[i];
    }
    return n;
}

bool chordNudged(const Chord& chord, int root, int scale) {
    bool any = false;
    for (int i = 0; i < kChordHands; ++i) any = any || chord.nudge[i] != 0;
    if (!any) return false;
    int notes[kMaxChordNotes];
    const int n = buildRaw(chord, root, scale, notes);
    for (int i = 0; i < n && i < kChordHands; ++i)
        if (chord.nudge[i] != 0) return true;
    return false;
}

ChordShape chordShape(const Chord& chord, int root, int scale) {
    ChordShape s;
    const int own = chordRootPitchClass(chord, root, scale);
    if (!chordNudged(chord, root, scale)) {
        const Triad t = triadOf(chord, root, scale);
        s.root = own;
        s.third = t.third;
        s.fifth = t.fifth;
        s.extensions = uint8_t(chord.extensions & (kExt6 | kExt7 | kExtMaj7 | kExt9));
        fillTones(s);
        return s;
    }
    // Nudged voices can make another chord altogether (C E G with its G moved to A is an A minor),
    // so the chord is read afresh from what sounds: the plainest reading wins, then the root it had,
    // then the bass.
    int notes[kMaxChordNotes];
    const int n = buildRaw(chord, root, scale, notes);
    unsigned mask = 0;
    int bass = notes[0];
    for (int i = 0; i < n; ++i) {
        mask |= 1u << mod12(notes[i]);
        bass = std::min(bass, notes[i]);
    }
    int best = 1 << 20;
    for (int r = 0; r < 12; ++r) {
        if (!((mask >> r) & 1u)) continue;
        ChordShape trial;
        const unsigned above = ((mask >> r) | (mask << (12 - r))) & 0xFFFu;
        const int cost = 4 * readShape(above, trial) - (r == own ? 2 : 0) - (r == mod12(bass) ? 1 : 0);
        if (cost >= best) continue;
        best = cost;
        s = trial;
        s.root = r;
    }
    fillTones(s);
    return s;
}

Chord withVoicing(const Chord& chord, int root, int scale, int voicing) {
    Chord out = chord;
    out.voicing = int8_t(clamp(voicing, -kMaxVoicingSteps, kMaxVoicingSteps));
    if (!chordNudged(chord, root, scale)) return out;
    // Each nudge goes with its note to the place that note has in the new voicing. Two sevenths are
    // told apart by their order.
    int was[kMaxChordNotes], now[kMaxChordNotes];
    Chord plain = chord;
    for (int8_t& v : plain.nudge) v = 0;
    const int n = buildRaw(plain, root, scale, was);
    plain.voicing = out.voicing;
    buildRaw(plain, root, scale, now);
    for (int8_t& v : out.nudge) v = 0;
    for (int i = 0; i < n && i < kChordHands; ++i)
        for (int j = 0; j < n && j < kChordHands; ++j)
            if (mod12(was[i]) == mod12(now[j])) out.nudge[j] = chord.nudge[i];
    return out;
}

std::string chordName(const Chord& chord, int root, int scale) {
    const ChordShape t = chordShape(chord, root, scale);
    std::string s = pitchClassName(t.root, keyPrefersFlats(root, scale));

    const bool e6 = (t.extensions & kExt6) != 0;
    const bool e7 = (t.extensions & kExt7) != 0;
    const bool eM7 = (t.extensions & kExtMaj7) != 0;
    const bool e9 = (t.extensions & kExt9) != 0;
    const bool any = e6 || e7 || eM7 || e9;
    const bool minorThird = t.third == 3;
    const bool dim = minorThird && t.fifth == 6;
    const bool aug = t.third == 4 && t.fifth == 8;

    // Notes no chart name covers, which only nudged voices make: "C7(b9,#11)".
    std::string more;
    if (t.fifth < 0) more = t.count > 1 ? "no5" : "one note";
    static const char* const kExtra[12] = {"", "b9", "", "#9", "", "11", "#11", "", "b13", "", "", ""};
    for (int i = 0; i < 12; ++i) {
        if (!((t.extra >> i) & 1u)) continue;
        if (!more.empty()) more += ",";
        more += kExtra[i];
    }
    if (!more.empty()) more = "(" + more + ")";

    if (dim) {
        if (e7) {
            // A diminished triad with a minor seventh is the half-diminished chord.
            s += e9 ? "m9b5" : "m7b5";
            if (eM7) s += "(maj7)";
            if (e6) s += "(13)";
        } else {
            // The sixth above a diminished triad is its diminished seventh.
            s += e6 ? "dim7" : "dim";
            if (eM7) s += "(maj7)";
            if (e9) s += "add9";
        }
        return s + more;
    }

    if (t.third == 0 && !any) return s + (t.fifth == 7 ? "5" : "") + more;

    // What follows the number: suspensions, a missing third, an altered fifth.
    std::string tail;
    if (t.third == 2) tail += "sus2";
    else if (t.third == 5) tail += "sus4";
    else if (t.third == 0) tail += "(no3)";
    if (t.fifth == 6) tail += "(b5)";
    if (t.fifth == 8 && !aug) tail += "(#5)";

    if (aug) s += "aug";
    else if (minorThird) s += "m";

    if (e7 || eM7) {
        const char* top = (e6 && e9) ? "13" : (e9 ? "9" : "7");
        if (e7) {
            s += top;
            if (eM7) s += "(maj7)";
        } else if (minorThird || aug) {
            s += "(maj";
            s += top;
            s += ")";
        } else {
            s += "maj";
            s += top;
        }
        if (e6 && !e9) s += "(13)";
    } else if (e6 && e9) {
        s += "6/9";
    } else if (e6) {
        s += "6";
    } else if (e9) {
        s += "add9";
    }
    return s + tail + more;
}

int closestVoicing(const Chord& chord, int root, int scale, const int* prevNotes, int prevCount,
                   int range) {
    if (!prevNotes || prevCount <= 0) return chord.voicing;
    range = clamp(range, 0, kMaxVoicingSteps);

    int best = chord.voicing;
    long bestCost = -1;
    Chord trial = chord;
    for (int v = -range; v <= range; ++v) {
        trial.voicing = int8_t(v);
        int notes[kMaxChordNotes];
        const int n = buildChord(trial, root, scale, notes, kMaxChordNotes);

        // Distance from every new note to its nearest old note, and the other way round, so
        // that neither a stray new note nor an abandoned old one goes unnoticed.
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
        const bool better = bestCost < 0 || cost < bestCost ||
                            (cost == bestCost && std::abs(v) < std::abs(best));
        if (better) {
            bestCost = cost;
            best = v;
        }
    }
    return best;
}

}  // namespace nr
