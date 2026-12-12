// SPDX-License-Identifier: GPL-3.0-or-later
// Interpolation for reading the tape between samples.
#pragma once

namespace nr {

// Cubic Hermite (Catmull-Rom) through four evenly spaced points. `t` in 0..1 is the position
// between y0 and y1; ym1 is the point before y0 and y2 the point after y1.
inline float hermite4(float ym1, float y0, float y1, float y2, float t) {
    const float c1 = 0.5f * (y1 - ym1);
    const float c2 = ym1 - 2.5f * y0 + 2.f * y1 - 0.5f * y2;
    const float c3 = 0.5f * (y2 - ym1) + 1.5f * (y0 - y1);
    return ((c3 * t + c2) * t + c1) * t + y0;
}

}  // namespace nr
