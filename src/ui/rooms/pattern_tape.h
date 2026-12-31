// SPDX-License-Identifier: GPL-3.0-or-later
// A pattern clip (model/pattern.h) on a TAPE room lane. It looks like any clip, an outline
// with a tick for each note, but its notes are drawn in every pass it plays, the repeats a shade
// dimmer than the first, with a notch at the top and bottom of the lane where each repeat
// starts, so its repeats can be counted at a glance. Each pass shows what it plays: a step whose
// chance has it rest there is left out, and a ratchet's repeats are ticks of their own. Three
// strokes a clip, whatever its length.
#pragma once

#include "gfx/canvas.h"
#include "model/project.h"

namespace nr {

// X(frame) = cx + (frame - pos) * pxPerFrame; x0..x1 is the lane's visible width; top and h the
// box the clip's outline was drawn in. `track` is the clip's: a step's chance is diced by it, and
// `pads` that it plays a drum module. A pattern that follows the chords shows each pass as it plays.
void drawPatternOnTape(Canvas& c, const Arrangement& a, const Clip& clip, int track, bool pads, double pos,
                       double pxPerFrame, float cx, float x0, float x1, float top, float h);

// A clip's moves on the tape (model/automation.h): the curve of the one that goes furthest, as a
// faint line behind the notes, over every pass of the clip's loop. Nothing for a clip without moves.
void drawMoveOnTape(Canvas& c, const Clip& clip, double bpm, double pos, double pxPerFrame, float cx, float x0,
                    float x1, float top, float h);

}  // namespace nr
