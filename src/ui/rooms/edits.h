// SPDX-License-Identifier: GPL-3.0-or-later
// Arrangement edits the rooms and the recorder share. Each one is a single undo step.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "ui/rooms/studio.h"

namespace nr {

constexpr int32_t kMinRecordedNote = 30;   // ticks

// Lays one pass of a recording onto a track, like tape (model/edit.h, recordTake): the notes
// (starts in absolute tape ticks, inside [rangeStart, rangeEnd)) become the take's own clips
// over the bars they are in, cutting away what was there; notes on a pattern fold onto its
// steps. With `overdub` they go into the clips they start on instead, and nothing is cut.
// `takeClips` carries the take's clips from pass to pass of one recording: empty at its
// start, and updated here. One undo step with `label`. Returns false when nothing changed.
bool mergeRecordedNotes(Document& doc, int track, int64_t rangeStart, int64_t rangeEnd,
                        const std::vector<Note>& notes, std::vector<uint32_t>& takeClips, const char* label,
                        bool overdub = false);
// The same with the moves of the pass (model/automation.h, layMoves), laid after the notes and into
// the clips those have made: one undo step for both.
bool mergeRecording(Document& doc, int track, int64_t rangeStart, int64_t rangeEnd, const std::vector<Note>& notes,
                    const std::vector<RecordedMove>& moves, std::vector<uint32_t>& takeClips, const char* label,
                    bool overdub = false, bool drums = false);

// What F1 does now, for the hint bar: "stop rec" while recording. Otherwise a take in the
// player's record mode: "rec" or "punch" (TAPE with a selection) to replace, "overdub" or
// "punch over" to overdub; with `other` (Select held) the other mode, said outright: "replace"
// or "overdub".
const char* recordHint(const Studio& s, bool punch, bool other);

// Printing a clip to tape, in three steps so the slow one can run on a worker thread:
//   planPrint()     on the UI thread: what to render, and the arrangement it belongs to;
//   printRange()    anywhere: the render (audio/engine.h), from a copy of the project;
//   finishPrint()   on the UI thread: the take goes where the clip was, as one undo step
//                   labelled "print".
// The app's StudioHost::printClip does all three and keeps the tape locked in between
// (Studio::tapeLocked), so the arrangement finishPrint() meets is the one the plan was made
// from. If it is not, the print is dropped rather than laid over a tape it does not belong to.
struct PrintPlan {
    uint32_t clipId = 0;
    int track = 0;
    int64_t tickFrom = 0, tickTo = 0;
    ArrangementPtr arrangement;   // the arrangement the clip was in
};
// False, having said why in the status strip, when there is no such clip.
bool planPrint(Studio& s, uint32_t clipId, PrintPlan* out);
// `take` is what printRange() returned (0: nothing sounded). Says what happened in the status
// strip and returns true when the region is in place.
bool finishPrint(Studio& s, const PrintPlan& plan, TakeId take);

// The clip on a track nearest the playhead in a direction (-1 earlier, +1 later), measured from
// the clip's start; an empty hit when there is none.
ClipHit neighbourClip(const Studio& s, int track, int dir);

// ---- the playhead as a parameter (TAPE and NOTES, blue) ----

// The stick pulls the tape: `delta` is what the ParamController hands a continuous cell for
// one frame. A full push moves half of what the TAPE room shows across each second, so the
// speed follows the zoom, and with the transport stopped what passes the head is heard
// (Studio::scrub). Returns true while the stick is off centre.
bool scrubPlayhead(Studio& s, float delta);
// The stick has been let go.
void endScrub(Studio& s);
// Fine steps: one beat per step; ten steps are one bar.
bool stepPlayhead(Studio& s, int steps);
// "12.3 bar": bar and beat, 1-based.
std::string playheadText(const Studio& s);
// The playhead to the start of the next (+1) or this / the previous (-1) bar.
void playheadToBar(Studio& s, int dir);

}  // namespace nr
