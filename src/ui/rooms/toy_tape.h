// SPDX-License-Identifier: GPL-3.0-or-later
// Toy clips (model/toy_clip.h) in the TAPE room: how one looks on its lane, and the edits both
// TAPE and NOTES make on them. Each edit is one undo step, however many toys it changes.
#pragma once

#include <cstdint>
#include <vector>

#include "gfx/canvas.h"
#include "ui/rooms/studio.h"

namespace nr {

// Whether the toys of a track play pads (audio/toy_play.h).
bool toyPads(const Studio& s, int track);

// A toy clip's inside: every pass as it will play, the first a shade brighter than the rest, a
// notch at the top and bottom where each pass starts, and the toy's mark in the corner. X and the
// box as for drawPatternOnTape (ui/rooms/pattern_tape.h).
void drawToyOnTape(Canvas& c, const std::shared_ptr<const Clip>& clip, const Arrangement& a, bool pads, double pos,
                   double pxPerFrame, float cx, float x0, float x1, float top, float h);

// The toy clips an edit in TAPE means: those the selection touches, or without one the toy under
// the playhead on the focused track.
std::vector<uint32_t> toysMeant(const Studio& s);

// A new roll for each toy. Says so, and that nothing changes where there is no scatter to roll.
void rerollToys(Studio& s, const std::vector<uint32_t>& ids);
// Vary on for all of them, or off when it was on for all.
void varyToys(Studio& s, const std::vector<uint32_t>& ids);
// Each becomes an ordinary clip with the notes it played.
void toysToNotes(Studio& s, const std::vector<uint32_t>& ids);

}  // namespace nr
