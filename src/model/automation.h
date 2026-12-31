// SPDX-License-Identifier: GPL-3.0-or-later
// Automation: moves of a sound's parameters, kept in the clip they were made over (wave 11).
//
// A move is a curve (AutoLane::curve) for one parameter: of the track's instrument (its amp is one
// of the instrument's pages), of either effect, or of either modulation source (core/slots.h). It
// is linear between its points and flat before the first and after the last; a selector's
// (AutoLane::hold) stays on a point's value until the next. It loops with its clip, and everything
// that cuts, turns, copies, or joins clips carries it (model/edit.h, tape_edit.h).
//
// A curve names the module it was made for (AutoLane::module). While another module sits in the
// slot it sleeps: it is kept and does nothing, and it plays again when that module is back.
//
// On a pattern a parameter may have both a curve and step locks (model/pattern.h). A lock wins on
// its step; on the others the curve plays. Lanes without the curve mark are the pattern's locks;
// on an ordinary clip they are lanes from before wave 11, which play as curves of any module.
//
// Pure functions, as in edit.h.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "model/edit.h"

namespace nr {

constexpr float kThinTolerance = 0.004f;   // how far a recorded move may stray when it is thinned

// ---- reading a lane ----

// The value at a tick: straight lines between points (none for a selector's lane), held flat
// outside them. Where two points share a tick (a jump), the later one counts. Nothing lies between
// a value and kNoLock. kNoLock for a lane without points.
float laneValueAt(const AutoLane& lane, int64_t tick);
// The same between ticks, for the renderer. The lane must have points.
float laneValueAtTime(const AutoLane& lane, double tick);
// The value just before a tick: at a jump, the earlier point counts.
float laneValueBefore(const AutoLane& lane, int64_t tick);

// The ticks of a clip that repeat: its loop when it loops, else its length. Points lie in 0..this.
int64_t clipContent(const Clip& c);
// Where a tape tick falls in what the clip repeats.
int64_t clipLocal(const Clip& c, int64_t tapeTick);

// ---- a clip's curves ----

// True when a lane plays as a curve in this clip: the marked ones, and on an ordinary clip those of
// before wave 11 on the instrument and the effects.
bool isCurve(const Clip& c, const AutoLane& lane);
// True when it plays with this module in its slot.
bool curveAwake(const AutoLane& lane, const std::string& module);
// The id of the module in a slot (SoundSlot) of a sound.
const std::string& slotModule(const Sound& sound, int slot);
// The curve of one parameter that plays with `module` in the slot, or null.
const AutoLane* findCurve(const Clip& c, int slot, int param, const std::string& module);
// How many curves the clip holds, asleep ones included.
int curveCount(const Clip& c);
// The clip with this curve, in place of the one of the same parameter that plays with its module.
// A lane without points takes that one away.
Clip withCurve(const Clip& c, AutoLane lane);
// An empty curve for a parameter.
AutoLane newCurve(int slot, int param, bool hold, const std::string& module);

// ---- changing a curve ----

// [a, b] of the lane replaced by `points` (ticks inside it), leaving everything outside as it
// sounded: where the two differ at an edge there is a jump. How a recording and a paste land.
// `content` is the clip's (clipContent): no jump is written at its very end or start.
AutoLane laySpan(const AutoLane& lane, int64_t a, int64_t b, const std::vector<AutoPoint>& points, int64_t content);
// [a, b] of the lane replaced by `points`, which join up with the points either side: drawing.
AutoLane drawSpan(const AutoLane& lane, int64_t a, int64_t b, const std::vector<AutoPoint>& points);
// The part of a lane between ticks a and b, moved so that a becomes 0, with points at the cut
// edges so the curve between them is unchanged. `a` may be negative.
AutoLane sliceLane(const AutoLane& lane, int64_t a, int64_t b);
// A looping lane turned so that it starts at tick r of the loop (0 < r < loopLength).
AutoLane rotateLane(const AutoLane& lane, int64_t r, int64_t loopLength);
// Leaves out every point the curve can do without, straying no more than `tolerance`. Jumps stay.
void thinPoints(std::vector<AutoPoint>& points, float tolerance, bool hold);

// ---- recording ----

// One stretch of one parameter as it was moved while recording.
struct RecordedMove {
    uint8_t slot = 0, param = 0;
    bool hold = false;                 // a selector
    std::string module;                // in the slot when it was moved
    int64_t from = 0, to = 0;          // the stretch of tape it covers, in ticks
    std::vector<AutoPoint> points;     // absolute tape ticks inside it, in order
};
// Lays moves on a track, as one edit, over [rangeStart, rangeEnd) at most (the loop or the punch).
// Each goes into the clips under its stretch, replacing that stretch of the parameter's curve and
// nothing else. On a clip that loops it lands where it was heard, in the loop, the latest pass
// winning. Where there is no clip, one is made over the bars it covers, going round the clips
// there are; one of this recording's own clips (`takeClips`, as for recordTake) that touches the
// ground grows over it instead. New clips are added to `takeClips`.
ArrangementPtr layMoves(const Arrangement& a, int track, int64_t rangeStart, int64_t rangeEnd,
                        const std::vector<RecordedMove>& moves, std::vector<uint32_t>& takeClips, IdSource& ids);

}  // namespace nr
