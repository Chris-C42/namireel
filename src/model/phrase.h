// SPDX-License-Identifier: GPL-3.0-or-later
// The phrase looper's phrase (wave 12): a few bars played once and then played like a key. Each
// key held plays the whole phrase from its own note: the first note on the key, the others as many
// steps of the tape's scale away from it as they were played. The audio thread's performer records
// and plays it (audio/performer.h).
//
// Two takes are kept with each track, so recording a phrase never loses the one before: a new one
// goes into the take that is not in use and becomes the one in use. No part of a sound, a patch, or
// the undo history; kept with the tape (Project::phrases).
//
// The notes are stored as they were played. Snapping them to the grid and the phrase's length are
// settings of the track (PerformSettings::phraseSnap, phraseBeats), applied as it plays.
#pragma once

#include <cstdint>
#include <memory>

#include "core/types.h"

namespace nr {

constexpr int kMaxPhraseNotes = 32;
constexpr int kMaxPhraseBars = 4;
constexpr int kMaxPhraseTicks = 30720;       // four bars of 8/4

struct PhraseNote {
    int16_t start = 0;                       // ticks from the phrase's first note
    int16_t length = 0;                      // ticks, at least 1
    int8_t step = 0;                         // steps of the scale from the first note
    int8_t chroma = 0;                       // semitones off that step, for a note outside the scale
    uint8_t velocity = 100;                  // 1..127
};

struct Phrase {
    int32_t length = 0;                      // ticks: whole bars, by where the last note starts
    int32_t count = 0;
    PhraseNote notes[kMaxPhraseNotes];       // sorted by start
};
using PhrasePtr = std::shared_ptr<const Phrase>;

// A track's two takes, and which is in use.
struct PhraseTakes {
    PhrasePtr take[2];
    uint8_t now = 0;
    const PhrasePtr& current() const { return take[now & 1]; }
};

// What was played, as the performer hands it over.
struct PlayedPhrase {
    struct Note {
        int32_t start = 0, end = 0;          // ticks from where the recording began
        uint8_t pitch = 0, velocity = 0;
    };
    int track = -1;
    int id = 0;                              // which recording it was: AudioEngine::recordPhrase's
    int count = 0;
    Note notes[kMaxPhraseNotes];
};

// The phrase of what was played, in this key; bar in ticks. Notes that began within a 1/32 of the
// first count as struck with it, and the lowest of them is the one the key stands for. The length is
// as many bars as the notes' starts reach into (a start a little early for a bar's first beat is
// that bar's), more when a note is held over the end by half a beat. Count 0: nothing to keep.
Phrase makePhrase(const PlayedPhrase& played, int root, int scale, int32_t barTicks);

bool samePhrase(const PhrasePtr& a, const PhrasePtr& b);
bool samePhrases(const PhraseTakes& a, const PhraseTakes& b);
// Everything within its range and in order, for a hand-edited file.
Phrase sanitized(Phrase p);

// The note `steps` scale steps (and `chroma` semitones) from `key`, within 0..127. A key outside
// the scale stands as far off the step nearest to it.
int phraseNote(int key, int steps, int chroma, int root, int scale);
// The held note a chord's phrase stands on: the chord's root where its notes give one (a note with
// a third and a fifth above it among them), else the lowest.
int phraseRoot(const uint8_t* notes, int count);
// How many steps the lane's chord has moved from one degree to another, the short way round.
int laneShift(int fromDegree, int toDegree, int scale);

}  // namespace nr
