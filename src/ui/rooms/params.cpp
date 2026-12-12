// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/rooms/params.h"

#include <cmath>

namespace nr {

void ParamController::sticks(Studio& s, PageModel& m, int page, int row, const float axes[4]) {
    for (int h = 0; h < 4; ++h) {
        const float d = clamp(axes[h], -1.f, 1.f);
        Axis& a = axis_[h];
        const bool on = d != 0.f;
        if (a.active && (!on || a.page != page || a.row != row)) {
            a.active = false;
            a.latched = false;
            m.released(s, a.page, a.row, h);
        }
        if (!on) {
            a.latched = false;
            continue;
        }
        const CellInfo ci = m.cell(s, page, row, h);
        if (!ci.name) continue;
        a.active = true;
        a.page = page;
        a.row = row;
        if (ci.steps >= 2) {
            const float mag = std::fabs(d);
            if (mag >= kStepThreshold) {
                bool fire = false;
                if (!a.latched) {
                    a.latched = true;
                    a.repeatAt = s.time + kStepRepeat;
                    fire = true;
                } else if (s.time >= a.repeatAt - 1e-9) {
                    a.repeatAt += kStepRepeat;
                    if (a.repeatAt < s.time) a.repeatAt = s.time + kStepRepeat;
                    fire = true;
                }
                if (fire && m.step(s, page, row, h, d > 0.f ? 1 : -1)) markChanged(s, row, h);
            } else if (mag < kStepThreshold - 0.1f) {
                a.latched = false;
            }
        } else {
            const float delta = (d > 0.f ? 1.f : -1.f) * d * d * s.dt / kCrossSeconds;
            if (m.nudge(s, page, row, h, delta)) markChanged(s, row, h);
        }
    }
}

void ParamController::fine(Studio& s, PageModel& m, int page, int row, int hue, int steps) {
    if (!m.cell(s, page, row, hue).name) return;
    if (m.step(s, page, row, hue, steps)) markChanged(s, row, hue);
}

void ParamController::reset(Studio& s, PageModel& m, int page, int row, int hue) {
    if (!m.cell(s, page, row, hue).name) return;
    if (m.reset(s, page, row, hue)) markChanged(s, row, hue);
}

void ParamController::letGo(Studio& s, PageModel* m) {
    for (int h = 0; h < 4; ++h) {
        Axis& a = axis_[h];
        if (a.active && m) m->released(s, a.page, a.row, h);
        a = Axis();
    }
}

int ParamController::touched() const {
    for (int h = 0; h < 4; ++h)
        if (axis_[h].active) return h;
    return -1;
}

float ParamController::glow(const Studio& s, int row, int hue) const {
    const double age = s.time - changedAt_[row & 1][hue & 3];
    if (age < 0.0) return 1.f;
    if (age >= kGlowSeconds) return 0.f;
    const float t = float(age / kGlowSeconds);
    return 1.f - t * t;
}

void ParamController::markChanged(const Studio& s, int row, int hue) { changedAt_[row & 1][hue & 3] = s.time; }

void ParamController::cells(const Studio& s, const PageModel& m, int page, int row, kit::CellView out[4]) const {
    for (int h = 0; h < 4; ++h) {
        kit::CellView& v = out[h];
        v = kit::CellView();
        const CellInfo ci = m.cell(s, page, row, h);
        if (!ci.name) continue;
        v.used = true;
        v.name = ci.name;
        v.value = m.text(s, page, row, h);
        v.norm = m.norm(s, page, row, h);
        v.bipolar = ci.bipolar;
        v.neutral = ci.inactive;
        v.alt = row == 1;
        v.glow = glow(s, row, h);
        if (axis_[h].active && axis_[h].row == row) v.glow = 1.f;
    }
}

}  // namespace nr
