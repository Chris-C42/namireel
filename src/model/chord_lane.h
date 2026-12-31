// SPDX-License-Identifier: GPL-3.0-or-later
// The chord lane's edits (wave 12): what the TAPE room and the recorder do to Arrangement::chords.
// Like edit.h the functions are pure, return a new arrangement that is never null, and give one
// that is identical() (compare.h) to the input when there is nothing to do.
//
// The lane is a row of chords, each over its stretch of tape, with gaps where nobody has put one.
// Chords never overlap: one laid over another takes its ground, like tape.
#pragma once

#include <cstdint>
#include <vector>

#include "model/edit.h"

namespace nr {

// The chords to place and to step through: the kept list, or, while that is empty, the chords of
// the key, so nobody has to have been to the chord surface first.
std::vector<Chord> laneChoices(const Arrangement& a);
// The place of a chord among them (the very chord, else the same harmony), or -1.
int choiceOf(const Arrangement& a, const std::vector<Chord>& choices, const Chord& chord);

// The index of the chord sounding at a tick, or -1.
int laneIndexAt(const Arrangement& a, int64_t tick);

// The ground a chord placed at `tick` takes: `length` ticks, or as far as the next chord. Empty
// (from == to) on a chord or at the end of the tape.
void laneGround(const Arrangement& a, int64_t tick, int64_t length, int64_t* from, int64_t* to);

// The chord of the event at this index, its stretch unchanged.
ArrangementPtr setLaneChord(const Arrangement& a, int index, const Chord& chord);
// Its length: at least one tick, at most to the end of the tape. Growing takes ground from the
// chords after it.
ArrangementPtr setLaneLength(const Arrangement& a, int index, int64_t length);
// Cuts the chord at a tick in two, both the same chord. Nothing when the tick is not inside one.
ArrangementPtr splitLane(const Arrangement& a, int64_t tick);

// Chords copied or lifted: starts from the start of the stretch.
struct ChordClipboard {
    int64_t ticks = 0;               // the stretch
    std::vector<ChordEvent> events;
    bool empty() const { return events.empty(); }
    void clear() {
        ticks = 0;
        events.clear();
    }
};
ChordClipboard copyChords(const Arrangement& a, int64_t from, int64_t to);
bool chordsLandFree(const Arrangement& a, int64_t at, const ChordClipboard& clipboard);
// The whole stretch replaces what was there, its gaps too, as a drop on a track does.
ArrangementPtr dropChords(const Arrangement& a, int64_t at, const ChordClipboard& clipboard);

// ---- recording ----

// A chord played: where on the tape, already on its beat.
struct ChordStrike {
    int64_t tick = 0;
    Chord chord;
};
// One pass of a recording. Each chord lasts until the next one struck, the last until `end`. Of two
// on one beat the later counts. From the first chord on the pass replaces what the lane held; with
// `overdub` each chord stops at the next one already there and nothing after it is lost.
ArrangementPtr recordChords(const Arrangement& a, const std::vector<ChordStrike>& strikes, int64_t end, bool overdub);

// The same chords as they would lie, for drawing a recording under way.
std::vector<ChordEvent> struckChords(const std::vector<ChordStrike>& strikes, int64_t end);

}  // namespace nr
