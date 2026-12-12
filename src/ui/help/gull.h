// SPDX-License-Identifier: GPL-3.0-or-later
// The guide's gull, drawn in the app (wave 9): the same shapes as guide/gull.py (exported into
// guide_data.cpp), in the app's own way, light lines on the dark screen. The guide draws ink on
// paper; here the ink becomes the neutral line tone, the white belly the dark of a panel, and the
// grey wing the body tone.
#pragma once

#include "gfx/canvas.h"

namespace nr {

// Draws a pose ("stand", "point", "fly", "head") in a size x size square with its top-left corner
// at (x, y). `line` scales the drawing's own line widths (1: as the guide draws them). False when
// there is no such pose.
bool drawGull(Canvas& c, const char* pose, float x, float y, float size, float line = 1.f);

}  // namespace nr
