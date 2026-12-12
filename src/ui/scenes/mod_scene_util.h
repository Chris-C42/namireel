// SPDX-License-Identifier: GPL-3.0-or-later
// Pieces shared by the modulation sources' scenes (Buoy, Gull, Wake). Header-only, like
// scene_util.h.
//
// A source's scene shares the scene band with the list of what the source moves, so it is drawn
// in a box 512 units high whose width follows the area it is given: 704 on a MOD page, the
// whole 1024 in the gallery. Everything is placed against that width, so the picture is whole
// at either size.
#pragma once

#include <cmath>

#include "ui/scenes/scene_util.h"

namespace nr {
namespace scenes {

constexpr float kModH = 512.f;
constexpr int kHistColumns = 64;   // Modulator::publish: the output over the last 2.7 s

// Scales the area to 512 units high from its top-left; returns the box's width in those units.
inline float fitHeight(Canvas& c, const Rect& a) {
    const float s = a.h / kModH;
    c.translate(a.x, a.y);
    c.scale(s, s);
    return a.w / s;
}

// Column i of a source's history (0 oldest .. 63 newest): the middle of its lowest and highest
// value, and where it sits across [x0, x1], sliding left as the newest column fills, so the
// history scrolls smoothly.
inline float histValue(const LiveState& l, int i) { return 0.5f * (l.scope[i] + l.scope[kHistColumns + i]); }
inline float histX(const LiveState& l, int i, float x0, float x1) {
    const float colW = (x1 - x0) / float(kHistColumns - 1);
    const float fill = sat(l.v[15]);
    return x1 - colW * (float(kHistColumns - 1 - i) + (i == kHistColumns - 1 ? 0.f : fill));
}

// Adds a dashed line to the current path (separate straight segments: one draw call with any
// stroke).
inline void addDashes(Canvas& c, float x0, float x1, float y, float dash, float gap) {
    for (float x = x0; x < x1; x += dash + gap) {
        c.moveTo(x, y);
        c.lineTo(x + dash < x1 ? x + dash : x1, y);
    }
}

// Whether a source with these values runs unipolar: its "polarity" selector (index 6 in all
// three) on step 1. The Modulator contract keeps the polarity selector's meaning the same.
inline bool unipolarAt(const SceneInput& in, int index) { return stepOf(pv(in, index), 2) == 1; }

// The datum the swing is measured from: a dashed line where the output is 0, which is the
// middle of the swing for a bipolar source and its foot for a unipolar one. It belongs to the
// R2 white cell (polarity) in all three scenes.
inline void drawDatum(Canvas& c, const SceneInput& in, float x0, float x1, float y) {
    const Theme& t = theme();
    c.beginPath();
    addDashes(c, x0, x1, y, 10.f, 9.f);
    c.stroke(tint(in, 2, 1, shade(t.neutral, 0.32f)), in.altRow ? lineFor(in, 2, 1) : stroke::kHair, Cap::Butt);
}

}  // namespace scenes
}  // namespace nr
