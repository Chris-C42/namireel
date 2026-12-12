// SPDX-License-Identifier: GPL-3.0-or-later
// The sticks and colour buttons as the four parameters of a page (DESIGN.md section 3).
//
// - Sticks are rate controls: a deflection d moves a continuous value by
//   sign(d) * d^2 / 1.2 of its range per second, so a full push crosses the range in 1.2 s.
// - A stepped cell moves one position when the deflection passes 0.5, then again every
//   0.25 s while it stays past 0.5.
// - Fine adjust and reset come in through fine() and reset() from the room's button handling.
#pragma once

#include "ui/kit/chrome.h"
#include "ui/rooms/page_model.h"

namespace nr {

class ParamController {
public:
    static constexpr float kCrossSeconds = 1.2f;
    static constexpr float kStepThreshold = 0.5f;
    static constexpr float kStepRepeat = 0.25f;
    static constexpr float kGlowSeconds = 1.f;

    // Sticks, once per frame while EDIT is in effect. axes: lx, ly, rx, ry.
    void sticks(Studio& s, PageModel& m, int page, int row, const float axes[4]);
    // Fine adjust: steps = +-1 or +-10.
    void fine(Studio& s, PageModel& m, int page, int row, int hue, int steps);
    void reset(Studio& s, PageModel& m, int page, int row, int hue);
    // Lets go of everything (room change, mode change): ends any gesture in progress.
    void letGo(Studio& s, PageModel* m);

    // The colour a stick is moving right now, or -1 (the first one, if several are).
    int touched() const;
    // True while a stick is moving this colour's cell.
    bool moving(int hue) const { return axis_[hue & 3].active; }
    // 1 just after the cell changed, falling to 0 over kGlowSeconds.
    float glow(const Studio& s, int row, int hue) const;
    void markChanged(const Studio& s, int row, int hue);

    // The four cells of a page, ready for drawing.
    void cells(const Studio& s, const PageModel& m, int page, int row, kit::CellView out[4]) const;

private:
    struct Axis {
        bool active = false;       // deflected last frame
        int page = 0, row = 0;     // the cell it was moving
        bool latched = false;      // stepped: past the threshold
        double repeatAt = 0.0;
    };
    Axis axis_[4];
    double changedAt_[2][4] = {{-10.0, -10.0, -10.0, -10.0}, {-10.0, -10.0, -10.0, -10.0}};
};

}  // namespace nr
