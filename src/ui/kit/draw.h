// SPDX-License-Identifier: GPL-3.0-or-later
// Small drawing helpers every room shares: tones, small capitals, button glyphs, meters.
// Everything here draws through nr::Canvas and reads its colours from theme().
#pragma once

#include <string>

#include "gfx/canvas.h"
#include "ui/theme.h"

namespace nr {
namespace kit {

// ---- tones (all derived from the theme) ----
Color dim();      // secondary text and quiet marks
Color faint();    // the quietest marks: guides, empty states
Color raised();   // a surface one step above the panel (focused lane, selected row)

// ---- text ----
std::string upper(const std::string& s);
// Small capitals: upper case, medium weight, spaced out.
void caps(Canvas& c, float x, float y, const std::string& s, float size, Color col,
          int align = AlignLeft | AlignBaseline);
float capsWidth(Canvas& c, const std::string& s, float size);
// Text that shrinks (down to 55 %) until it fits in maxWidth.
void fitText(Canvas& c, float x, float y, const std::string& s, Font font, float size, float maxWidth,
             Color col, int align = AlignLeft | AlignBaseline, float spacing = 0.f);

// ---- button glyphs, drawn centred vertically on cy from x; each returns its width ----
// A rounded key cap with a name in it ("A", "L1", "START").
float keyCap(Canvas& c, float x, float cy, const char* name, bool lit);
// The D-pad as a small cross. `arms` has bits 1 up, 2 right, 4 down, 8 left; those arms are drawn
// solid and the rest as outlines.
enum DpadArm : int { kArmUp = 1, kArmRight = 2, kArmDown = 4, kArmLeft = 8 };
float dpadGlyph(Canvas& c, float x, float cy, int arms, bool lit);
// The four face buttons as a diamond of dots; `which` uses the same bits (up = X, right = A,
// down = B, left = Y). With `hues`, each dot wears its control colour.
float faceGlyph(Canvas& c, float x, float cy, int which, bool lit, bool hues = false);
// A stick: a ring with a dot pushed towards (dx, dy).
float stickGlyph(Canvas& c, float x, float cy, float dx, float dy, bool lit);

// ---- marks ----
// Peak (linear, 0..) to a meter position 0..1 on a -48..+3 dB scale.
float meterPos(float peak);
// A thin vertical meter: two bars side by side, filled from the bottom.
void vMeter(Canvas& c, float x, float y, float w, float h, float peakL, float peakR);
// Transport marks, centred on (cx, cy): 0 stopped, 1 playing, 2 recording.
void transportMark(Canvas& c, float cx, float cy, int state);

}  // namespace kit
}  // namespace nr
