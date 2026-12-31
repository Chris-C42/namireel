// SPDX-License-Identifier: GPL-3.0-or-later
// The player's preferences. They belong to whoever holds the handheld, not to a tape: they are
// kept in <dataDir>/state.json (app/storage.h), changed in the system sheet, and are never
// undo steps.
#pragma once

#include <cstdint>

#include "core/types.h"

namespace nr {

// How the eight play buttons map to scale degrees. Buttons in the order Down, Left, Up,
// Right, B, Y, X, A:
//   Clockwise      1 2 3 4 5 6 7 8   round each cluster from the bottom
//   Alternating    1 3 5 7 2 4 6 8   the scale climbs thumb to thumb: Down, B, Left, Y, Up, X, Right, A
//   LeftToRight    2 1 3 4 6 5 7 8   Left, Down, Up, Right, then Y, B, X, A
//   Thirds         1 3 5 7 1 3 5 7   both clusters stack thirds, the face buttons an octave above
//                                    the D-pad; holding R2 moves both up a degree, to 2 4 6 8
// Thirds is the chord layout: any buttons held together are every other note of the scale.
enum class NoteLayout : uint8_t { Clockwise = 0, Alternating = 1, LeftToRight = 2, Thirds = 3 };
constexpr int kNoteLayouts = 4;

inline const char* noteLayoutName(NoteLayout layout) {
    switch (layout) {
    case NoteLayout::Alternating: return "alternating";
    case NoteLayout::LeftToRight: return "left to right";
    case NoteLayout::Thirds: return "thirds";
    default: return "clockwise";
    }
}

// The scale step a play button (0..7, in the order above) sounds, counted from the root of
// the track's octave: 0 is the first degree, and `scaleSize` is the octave above it.
// `shifted` matters only to Thirds: R2 is held.
inline int layoutStep(NoteLayout layout, int button, int scaleSize, bool shifted) {
    button &= 7;
    if (layout == NoteLayout::Thirds) return 2 * (button & 3) + (shifted ? 1 : 0) + (button >= 4 ? scaleSize : 0);
    static const int8_t kMap[3][8] = {
        {0, 1, 2, 3, 4, 5, 6, 7},
        {0, 2, 4, 6, 1, 3, 5, 7},
        {1, 0, 2, 3, 5, 4, 6, 7},
    };
    const int l = int(layout);
    const int step = kMap[l >= 0 && l < 3 ? l : 0][button];
    return step < 7 ? step : scaleSize;   // the eighth button is the octave in any scale
}

// The note grids offered to the piano roll and to record quantize, in ticks, coarse to fine.
// `perBar` is how many steps a 4/4 bar holds, which is also how state.json writes a grid.
struct GridChoice {
    int ticks;
    const char* name;
    int perBar;
};
constexpr int kGridChoices = 6;
constexpr GridChoice kGrids[kGridChoices] = {
    {kPPQ, "1/4", 4},          {kPPQ / 2, "1/8", 8},   {kPPQ / 3, "1/8 triplet", 12},
    {kPPQ / 4, "1/16", 16},    {kPPQ / 6, "1/16 triplet", 24}, {kPPQ / 8, "1/32", 32},
};
// The place of a grid in kGrids, or -1 when it is not one of them.
inline int gridChoice(int ticks) {
    for (int i = 0; i < kGridChoices; ++i)
        if (kGrids[i].ticks == ticks) return i;
    return -1;
}
inline const char* gridName(int ticks) {
    const int i = gridChoice(ticks);
    return i >= 0 ? kGrids[i].name : "off";
}

constexpr int kQuantizeThirtySecond = kPPQ / 8;
constexpr int kQuantizeSixteenth = kPPQ / 4;
constexpr int kQuantizeSixteenthTriplet = kPPQ / 6;
constexpr int kQuantizeEighth = kPPQ / 2;
constexpr int kQuantizeEighthTriplet = kPPQ / 3;
// What the system sheet steps record quantize through, in order.
constexpr int kRecordGridChoices = 6;
constexpr int kRecordGrids[kRecordGridChoices] = {0, kQuantizeThirtySecond, kQuantizeSixteenth,
                                                  kQuantizeSixteenthTriplet, kQuantizeEighth, kQuantizeEighthTriplet};

// How a count-in is given. Click: the tape stands still while the bars are clicked. PreRoll:
// the tape plays the bars before the record point, and recording starts at the point; where
// there is no tape before the point (the start of the tape), it falls back to Click.
enum class CountStyle : uint8_t { Click = 0, PreRoll = 1 };

// What a recording does to what is already on the track where it lands. Replace is tape: the
// take cuts away what its bars cover (model/edit.h, recordTake). Overdub adds to it.
enum class RecordMode : uint8_t { Replace = 0, Overdub = 1 };

// What F1 records (wave 7). Notes: what is played, as notes in a clip, as always. Sound: the
// focused track's own sound as it is played, as audio straight onto the tape. Mic: the
// microphone, the same way. Chords (wave 12): what the chord surface plays, to the chord lane.
// (app/recorder.h for notes and chords, app/take_recorder.h for audio.)
enum class RecordAs : uint8_t { Notes = 0, Sound = 1, Mic = 2, Chords = 3 };
constexpr int kRecordAsChoices = 4;
inline const char* recordAsName(RecordAs as) {
    if (as == RecordAs::Chords) return "chords";
    return as == RecordAs::Sound ? "track sound" : (as == RecordAs::Mic ? "microphone" : "notes");
}

// First-day tips (wave 9; ui/help/tips.h). Auto: on for the first kTipSessions sessions, then off
// by themselves. On and Off are the player's choice in the system sheet, and stay.
enum class TipsMode : uint8_t { Auto = 0, On = 1, Off = 2 };
constexpr int kTipSessions = 5;

constexpr float kMaxRecordSwing = 0.75f;
constexpr int kRollBars[4] = {1, 2, 4, 8};
constexpr int kRollBarChoices = 4;

struct Prefs {
    NoteLayout noteLayout = NoteLayout::Clockwise;
    int countIn = 0;             // bars counted in when F1 starts a stopped tape: 0 (off), 1, or 2
    CountStyle countStyle = CountStyle::Click;
    int recordQuantize = 0;      // recorded note starts are pulled to this many ticks; 0 = off
    float recordSwing = 0.f;     // 0..kMaxRecordSwing: every second grid step comes late by this share of a step
    float recordStrength = 1.f;  // 0..1: how far a note is pulled to its grid line
    bool recordClick = true;     // the click is heard while recording even when its level is 0
    RecordMode recordMode = RecordMode::Replace;   // what a take does to what it lands on
    RecordAs recordAs = RecordAs::Notes;           // what F1 records: notes, the track's sound, the microphone, or chords

    // How the NOTES room looks. Changed there, not in the system sheet.
    int rollGrid = kPPQ / 4;     // the grid step, in ticks: one of kGrids
    int rollBars = 2;            // bars across the piano roll: one of kRollBars
    bool rollAllTwelve = false;  // rows are every semitone instead of the notes of the tape's scale

    // How the TAPE room's selection finds its edges. Changed there (the R2 row).
    bool tapeSnapFree = false;   // false: on the bar or the division of it that the zoom shows; true: where the playhead is

    // The microphone's record panel (wave 7). Changed there, with the four cells.
    float micGainDb = 0.f;       // kMinMicGainDb..kMaxMicGainDb, digital, before the meter
    float micThresholdDb = -30.f;   // kMinMicThresholdDb..kMaxMicThresholdDb: where a recording that starts on sound starts
    bool micOnSound = false;     // A arms the panel and the recording starts on sound, instead of at once
    bool micNormalise = true;    // a kept recording is raised to -1 dBFS (by at most +36 dB)

    TipsMode tips = TipsMode::Auto;   // first-day tips in the status strip (wave 9)
};

// Whether tips are offered, in the player's session number `sessions` (1 for the first).
inline bool tipsActive(const Prefs& p, int sessions) {
    return p.tips == TipsMode::On || (p.tips == TipsMode::Auto && sessions <= kTipSessions);
}

constexpr float kMinMicGainDb = -12.f, kMaxMicGainDb = 36.f;
constexpr float kMinMicThresholdDb = -60.f, kMaxMicThresholdDb = -6.f;

inline bool samePrefs(const Prefs& a, const Prefs& b) {
    return a.noteLayout == b.noteLayout && a.countIn == b.countIn && a.countStyle == b.countStyle &&
           a.recordQuantize == b.recordQuantize && a.recordSwing == b.recordSwing &&
           a.recordStrength == b.recordStrength && a.recordClick == b.recordClick &&
           a.recordMode == b.recordMode && a.recordAs == b.recordAs && a.rollGrid == b.rollGrid &&
           a.rollBars == b.rollBars && a.rollAllTwelve == b.rollAllTwelve && a.tapeSnapFree == b.tapeSnapFree &&
           a.micGainDb == b.micGainDb && a.micThresholdDb == b.micThresholdDb && a.micOnSound == b.micOnSound &&
           a.micNormalise == b.micNormalise && a.tips == b.tips;
}

}  // namespace nr
