// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/help/gull.h"

#include "ui/help/guide_data.h"
#include "ui/theme.h"

namespace nr {

namespace {

bool paintColour(guide::Paint p, Color* out) {
    const Theme& t = theme();
    switch (p) {
    case guide::Paint::Ink: *out = t.neutral; return true;
    case guide::Paint::Belly: *out = t.panel; return true;
    case guide::Paint::Wing: *out = mix(t.body, t.panel, 0.25f); return true;
    case guide::Paint::None: break;
    }
    return false;
}

void addPath(Canvas& c, const guide::GullPart& p, float x, float y, float k) {
    for (int i = 0; i < p.opCount; ++i) {
        const guide::PathOp& o = p.ops[i];
        const float* v = o.v;
        switch (o.op) {
        case 'M': c.moveTo(x + v[0] * k, y + v[1] * k); break;
        case 'L': c.lineTo(x + v[0] * k, y + v[1] * k); break;
        case 'Q': c.quadTo(x + v[0] * k, y + v[1] * k, x + v[2] * k, y + v[3] * k); break;
        case 'C': c.cubicTo(x + v[0] * k, y + v[1] * k, x + v[2] * k, y + v[3] * k, x + v[4] * k, y + v[5] * k); break;
        case 'Z': c.closePath(); break;
        default: break;
        }
    }
}

}  // namespace

bool drawGull(Canvas& c, const char* pose, float x, float y, float size, float line) {
    const guide::GullPose* g = guide::findGullPose(pose);
    if (!g) return false;
    // The drawing is a 0..100 square; points are scaled here rather than through the canvas, so
    // the line widths stay what they are asked to be.
    const float k = size / 100.f;
    for (int i = 0; i < g->partCount; ++i) {
        const guide::GullPart& p = g->parts[i];
        Color fill, stroke;
        const bool filled = paintColour(p.fill, &fill);
        const bool stroked = paintColour(p.stroke, &stroke) && p.width > 0.f;
        if (!filled && !stroked) continue;
        c.beginPath();
        if (p.circle) c.circle(x + p.cx * k, y + p.cy * k, p.r * k);
        else addPath(c, p, x, y, k);
        if (filled) c.fill(fill);
        if (stroked) c.stroke(stroke, p.width * k * line, Cap::Round, Join::Round);
    }
    return true;
}

}  // namespace nr
