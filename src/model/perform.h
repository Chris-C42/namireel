// SPDX-License-Identifier: GPL-3.0-or-later
// How a track's live playing is performed: strum, arpeggio, slop, and the chord surface's
// latch and voice leading (DESIGN.md section 7). Saved with the tape, per track, in
// Sound::perform; not part of a patch, which is the sound alone. Changed on the perform page
// (Select held in PLAY) like a knob: never an undo step.
//
// The audio thread performs the notes (audio/performer.h), so strums and arpeggio steps land
// on 64-frame engine blocks rather than on screen frames, and an arpeggio follows the tape.
#pragma once

#include <cstdint>

#include "core/types.h"

namespace nr {

// Strum: a struck chord's notes start one after another instead of together.
enum class StrumMode : uint8_t {
    Off = 0,
    Up = 1,          // lowest note first
    Down = 2,        // highest note first
    Alternate = 3    // up, then down, then up: as a hand strums a guitar
};
constexpr int kStrumModes = 4;

// Arpeggio: the held notes one at a time, on the tempo.
enum class ArpMode : uint8_t {
    Off = 0,
    Up = 1,
    Down = 2,
    UpDown = 3,      // up and back down, without playing the top and bottom twice
    Random = 4,      // never the same note twice running while there are two to choose from
    AsPlayed = 5     // in the order the notes were struck
};
constexpr int kArpModes = 6;

// The arpeggio's step, from the piano roll's grids: 1/4, 1/8, 1/8 triplet, 1/16, 1/16
// triplet, 1/32 (in ticks).
constexpr int kArpRates = 6;
constexpr int kArpRateTicks[kArpRates] = {kPPQ, kPPQ / 2, kPPQ / 3, kPPQ / 4, kPPQ / 6, kPPQ / 8};

constexpr int kMinStrumMs = 4, kMaxStrumMs = 120;
constexpr int kMaxArpOctaves = 4;
constexpr int kMinArpGate = 10, kMaxArpGate = 100;
constexpr int kMaxSlop = 100;

// The phrase looper (wave 12; model/phrase.h). The grid its notes are pulled to as it plays: off,
// 1/8, 1/8 triplet, 1/16, 1/16 triplet, 1/32 (in ticks), and the lengths it can be given, in beats
// (0: its own, whole bars).
constexpr int kPhraseSnaps = 6;
constexpr int kPhraseSnapTicks[kPhraseSnaps] = {0, kPPQ / 2, kPPQ / 3, kPPQ / 4, kPPQ / 6, kPPQ / 8};
constexpr int kPhraseLengths = 9;
constexpr int kPhraseLengthBeats[kPhraseLengths] = {0, 1, 2, 3, 4, 6, 8, 12, 16};

struct PerformSettings {
    StrumMode strum = StrumMode::Off;
    uint8_t strumMs = 30;        // between one note and the next, kMinStrumMs..kMaxStrumMs
    uint8_t slop = 0;            // percent: small random lateness and velocity, on strums and steps
    bool lead = true;            // chord surface: each chord takes the inversion closest to the last
    bool latch = false;          // chord surface: a chord sounds on after its button is let go
    ArpMode arp = ArpMode::Off;
    // The pattern the arpeggio comes back with when Select + L2 turns it on: the last one it
    // played (wave 6). Never Off; while the arpeggio is on it is the arpeggio's own.
    ArpMode arpLast = ArpMode::Up;
    uint8_t arpRate = 3;         // index into kArpRateTicks: 1/16
    uint8_t arpOctaves = 1;      // 1..kMaxArpOctaves
    uint8_t arpGate = 50;        // percent of a step each note sounds, kMinArpGate..kMaxArpGate
    // ---- wave 12 ----
    bool playLane = false;       // the track plays the chord lane while the tape runs (model/lane_part.h)
    bool marks = true;           // the keys show which of them are in the lane's chord
    bool phrase = false;         // each key plays the track's phrase; never with the arpeggio
    bool phraseFinish = false;   // a key let go lets its phrase play to its end; false: it stops at once
    uint8_t phraseSnap = 3;      // index into kPhraseSnapTicks: 1/16
    uint8_t phraseLength = 0;    // index into kPhraseLengthBeats: its own
};

// The pattern Select + L2 turns the arpeggio on with, or keeps when it turns it off.
inline ArpMode arpComesBack(const PerformSettings& p) {
    if (p.arp != ArpMode::Off) return p.arp;
    return p.arpLast == ArpMode::Off ? ArpMode::Up : p.arpLast;
}

inline bool samePerform(const PerformSettings& a, const PerformSettings& b) {
    return a.strum == b.strum && a.strumMs == b.strumMs && a.slop == b.slop && a.lead == b.lead &&
           a.latch == b.latch && a.arp == b.arp && arpComesBack(a) == arpComesBack(b) && a.arpRate == b.arpRate &&
           a.arpOctaves == b.arpOctaves && a.arpGate == b.arpGate && a.playLane == b.playLane && a.marks == b.marks &&
           a.phrase == b.phrase && a.phraseFinish == b.phraseFinish && a.phraseSnap == b.phraseSnap &&
           a.phraseLength == b.phraseLength;
}

// Every value brought into its range, so a hand-edited file cannot upset the audio thread.
inline PerformSettings sanitized(PerformSettings p) {
    if (int(p.strum) >= kStrumModes) p.strum = StrumMode::Off;
    p.strumMs = uint8_t(clamp<int>(p.strumMs, kMinStrumMs, kMaxStrumMs));
    p.slop = uint8_t(clamp<int>(p.slop, 0, kMaxSlop));
    if (int(p.arp) >= kArpModes) p.arp = ArpMode::Off;
    if (p.arp != ArpMode::Off) p.arpLast = p.arp;
    if (p.arpLast == ArpMode::Off || int(p.arpLast) >= kArpModes) p.arpLast = ArpMode::Up;
    p.arpRate = uint8_t(clamp<int>(p.arpRate, 0, kArpRates - 1));
    p.arpOctaves = uint8_t(clamp<int>(p.arpOctaves, 1, kMaxArpOctaves));
    p.arpGate = uint8_t(clamp<int>(p.arpGate, kMinArpGate, kMaxArpGate));
    if (p.arp != ArpMode::Off) p.phrase = false;   // one at a time
    p.phraseSnap = uint8_t(clamp<int>(p.phraseSnap, 0, kPhraseSnaps - 1));
    p.phraseLength = uint8_t(clamp<int>(p.phraseLength, 0, kPhraseLengths - 1));
    return p;
}

inline const char* strumModeName(StrumMode m) {
    switch (m) {
    case StrumMode::Up: return "up";
    case StrumMode::Down: return "down";
    case StrumMode::Alternate: return "up + down";
    default: return "off";
    }
}

inline const char* arpModeName(ArpMode m) {
    switch (m) {
    case ArpMode::Up: return "up";
    case ArpMode::Down: return "down";
    case ArpMode::UpDown: return "up + down";
    case ArpMode::Random: return "random";
    case ArpMode::AsPlayed: return "as played";
    default: return "off";
    }
}

inline const char* phraseSnapName(int snap) {
    static const char* const kNames[kPhraseSnaps] = {"off", "1/8", "1/8 t", "1/16", "1/16 t", "1/32"};
    return kNames[clamp(snap, 0, kPhraseSnaps - 1)];
}

inline const char* phraseLengthName(int length) {
    static const char* const kNames[kPhraseLengths] = {"as played", "1 beat",  "2 beats",  "3 beats", "4 beats",
                                                       "6 beats",   "8 beats", "12 beats", "16 beats"};
    return kNames[clamp(length, 0, kPhraseLengths - 1)];
}

inline const char* arpRateName(int rate) {
    static const char* const kNames[kArpRates] = {"1/4", "1/8", "1/8 t", "1/16", "1/16 t", "1/32"};
    return kNames[clamp(rate, 0, kArpRates - 1)];
}

}  // namespace nr
