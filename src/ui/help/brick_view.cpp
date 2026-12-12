// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/help/brick_view.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "ui/kit/draw.h"
#include "ui/theme.h"

namespace nr {

namespace {

using guide::Control;
using guide::kBrick;
using guide::Shape;
using guide::View;

// The shoulder strip: the thick back part of the body seen from above, where the four buttons sit.
constexpr float kStripMm = 12.8f;     // its depth (brick.json: depth less the screen part's)
constexpr float kStripGapMm = 5.5f;   // between it and the front view, for the inner buttons' lines

bool contains(const std::vector<std::string>& v, const char* id) {
    for (const std::string& s : v)
        if (s == id) return true;
    return false;
}

Color restLine() { return kit::dim(); }
Color litLine() { return theme().neutral; }

// A D-pad arm's rectangle, in millimetres.
void armRect(const char* dir, float* x, float* y, float* w, float* h) {
    const guide::Dpad& p = kBrick.dpad;
    const float half = p.span * 0.5f, a = p.arm * 0.5f;
    if (std::strcmp(dir, "up") == 0) {
        *x = p.cx - a, *y = p.cy - half, *w = 2.f * a, *h = half - a;
    } else if (std::strcmp(dir, "down") == 0) {
        *x = p.cx - a, *y = p.cy + a, *w = 2.f * a, *h = half - a;
    } else if (std::strcmp(dir, "left") == 0) {
        *x = p.cx - half, *y = p.cy - a, *w = half - a, *h = 2.f * a;
    } else {
        *x = p.cx + a, *y = p.cy - a, *w = half - a, *h = 2.f * a;
    }
}

void dirOf(const char* dir, float* dx, float* dy) {
    *dx = std::strcmp(dir, "right") == 0 ? 1.f : (std::strcmp(dir, "left") == 0 ? -1.f : 0.f);
    *dy = std::strcmp(dir, "down") == 0 ? 1.f : (std::strcmp(dir, "up") == 0 ? -1.f : 0.f);
}

// The body: rounded more at the bottom than the top, as the device is.
void bodyPath(Canvas& c, const BrickFrame& f) {
    const guide::Body& b = kBrick.body;
    const float x0 = f.x, y0 = f.y, x1 = f.px(b.w), y1 = f.py(b.h);
    const float rt = b.rTop * f.k, rb = b.rBottom * f.k;
    c.beginPath();
    c.moveTo(x0 + rt, y0);
    c.lineTo(x1 - rt, y0);
    c.quadTo(x1, y0, x1, y0 + rt);
    c.lineTo(x1, y1 - rb);
    c.quadTo(x1, y1, x1 - rb, y1);
    c.lineTo(x0 + rb, y1);
    c.quadTo(x0, y1, x0, y1 - rb);
    c.lineTo(x0, y0 + rt);
    c.quadTo(x0, y0, x0 + rt, y0);
    c.closePath();
}

// The cross, its eight outer corners rounded.
void dpadPath(Canvas& c, const BrickFrame& f) {
    const guide::Dpad& p = kBrick.dpad;
    const float cx = p.cx, cy = p.cy, h = p.span * 0.5f, a = p.arm * 0.5f, r = p.r;
    const float pts[12][2] = {{cx - a, cy - h}, {cx + a, cy - h}, {cx + a, cy - a}, {cx + h, cy - a},
                              {cx + h, cy + a}, {cx + a, cy + a}, {cx + a, cy + h}, {cx - a, cy + h},
                              {cx - a, cy + a}, {cx - h, cy + a}, {cx - h, cy - a}, {cx - a, cy - a}};
    const bool outer[12] = {true, true, false, true, true, false, true, true, false, true, true, false};
    c.beginPath();
    bool first = true;
    for (int i = 0; i < 12; ++i) {
        const float x = pts[i][0], y = pts[i][1];
        if (!outer[i]) {
            if (first) c.moveTo(f.px(x), f.py(y));
            else c.lineTo(f.px(x), f.py(y));
            first = false;
            continue;
        }
        const float* pv = pts[(i + 11) % 12];
        const float* nx = pts[(i + 1) % 12];
        const float lp = std::hypot(pv[0] - x, pv[1] - y), ln = std::hypot(nx[0] - x, nx[1] - y);
        const float x1 = x + (pv[0] - x) * r / lp, y1 = y + (pv[1] - y) * r / lp;
        const float x2 = x + (nx[0] - x) * r / ln, y2 = y + (nx[1] - y) * r / ln;
        if (first) c.moveTo(f.px(x1), f.py(y1));
        else c.lineTo(f.px(x1), f.py(y1));
        first = false;
        c.quadTo(f.px(x), f.py(y), f.px(x2), f.py(y2));
    }
    c.closePath();
}

void triangle(Canvas& c, float cx, float cy, float dx, float dy, float s, Color col) {
    // A small arrowhead pointing (dx, dy).
    c.beginPath();
    c.moveTo(cx + dx * s, cy + dy * s);
    c.lineTo(cx - dx * s * 0.45f + dy * s * 0.85f, cy - dy * s * 0.45f + dx * s * 0.85f);
    c.lineTo(cx - dx * s * 0.45f - dy * s * 0.85f, cy - dy * s * 0.45f - dx * s * 0.85f);
    c.closePath();
    c.fill(col);
}

// The print on a cap: a letter, Select's square, Start's triangle, Menu's three dots.
void markOf(Canvas& c, const Control& ctl, float cx, float cy, float r, Color col) {
    switch (ctl.mark) {
    case guide::Mark::Letter:
        c.text(cx, cy + 0.5f, ctl.letter, Font::SemiBold, r * 1.05f, col, AlignCenter | AlignMiddle);
        break;
    case guide::Mark::Square: {
        const float s = r * 0.62f;
        c.strokeRoundedRect(cx - s * 0.5f, cy - s * 0.5f, s, s, s * 0.22f, col, 1.2f);
        break;
    }
    case guide::Mark::Triangle: {
        const float s = r * 0.42f;
        c.beginPath();
        c.moveTo(cx - s * 0.75f, cy - s);
        c.lineTo(cx + s, cy);
        c.lineTo(cx - s * 0.75f, cy + s);
        c.closePath();
        c.fill(col);
        break;
    }
    case guide::Mark::Dots: {
        const float d = r * 0.3f;
        c.beginPath();
        for (int i = 0; i < 3; ++i) {
            const float a = (-90.f + 120.f * float(i)) * 3.14159265f / 180.f;
            c.circle(cx + std::cos(a) * d, cy + std::sin(a) * d, r * 0.17f);
        }
        c.fill(col);
        break;
    }
    case guide::Mark::None: break;
    }
}

// "held": the word beside a control drawn held down.
void heldWord(Canvas& c, float x, float y, int align) { kit::caps(c, x, y, "held", 11.f, theme().neutral, align); }

// A double-headed arrow, the sign of a stick's axis, centred on (cx, cy).
void axisArrow(Canvas& c, float cx, float cy, int axis, float len, Color col) {
    const float h = len * 0.5f, head = len * 0.3f;
    c.beginPath();
    if (axis == 1) {
        c.moveTo(cx - h, cy);
        c.lineTo(cx + h, cy);
        c.moveTo(cx - h + head, cy - head * 0.8f);
        c.lineTo(cx - h, cy);
        c.lineTo(cx - h + head, cy + head * 0.8f);
        c.moveTo(cx + h - head, cy - head * 0.8f);
        c.lineTo(cx + h, cy);
        c.lineTo(cx + h - head, cy + head * 0.8f);
    } else {
        c.moveTo(cx, cy - h);
        c.lineTo(cx, cy + h);
        c.moveTo(cx - head * 0.8f, cy - h + head);
        c.lineTo(cx, cy - h);
        c.lineTo(cx + head * 0.8f, cy - h + head);
        c.moveTo(cx - head * 0.8f, cy + h - head);
        c.lineTo(cx, cy + h);
        c.lineTo(cx + head * 0.8f, cy + h - head);
    }
    c.stroke(col, 2.f, Cap::Round, Join::Round);
}

int hueOfName(const char* name) {
    if (std::strcmp(name, "blue") == 0) return 0;
    if (std::strcmp(name, "green") == 0) return 1;
    if (std::strcmp(name, "white") == 0) return 2;
    if (std::strcmp(name, "orange") == 0) return 3;
    return -1;
}

void drawStick(Canvas& c, const BrickFrame& f, const Control& ctl, const BrickState& st, bool left) {
    const Theme& t = theme();
    const float cx = f.px(ctl.cx), cy = f.py(ctl.cy), r = ctl.r * f.k, cap = ctl.capR * f.k;
    const bool labelled = contains(st.labelled, ctl.id);
    const bool pressed = contains(st.labelled, left ? "l3" : "r3");
    c.strokeCircle(cx, cy, r, restLine(), stroke::kHair);
    c.strokeCircle(cx, cy, cap, labelled || pressed ? litLine() : restLine(), pressed ? 2.5f : 1.5f);
    // The four directions: in the axes' colours where the sticks move a colour here, else small
    // quiet marks on the cap.
    const int xBit = left ? 1 : 4, yBit = left ? 2 : 8;
    const int hx = hueOfName(ctl.axisX), hy = hueOfName(ctl.axisY);
    const float ds[4][2] = {{-1.f, 0.f}, {1.f, 0.f}, {0.f, -1.f}, {0.f, 1.f}};
    for (int i = 0; i < 4; ++i) {
        const bool horizontal = i < 2;
        const bool lit = (st.axes & (horizontal ? xBit : yBit)) != 0;
        const int hue = horizontal ? hx : hy;
        if (lit && hue >= 0) {
            // Close to the ring, so the lines the guide runs past the sticks stay clear of them.
            const float tip = r + 4.5f;
            triangle(c, cx + ds[i][0] * tip, cy + ds[i][1] * tip, ds[i][0], ds[i][1], 5.f, hueColor(hue));
        } else {
            triangle(c, cx + ds[i][0] * cap * 0.68f, cy + ds[i][1] * cap * 0.68f, ds[i][0], ds[i][1], 2.6f,
                     kit::faint());
        }
    }
    if (pressed) {
        // The click: a dot at the cap's middle.
        c.fillCircle(cx, cy, 3.f, t.neutral);
    }
}

}  // namespace

BrickFrame brickFrame(float cx, float stripTop, float k) {
    BrickFrame f;
    f.k = k;
    f.stripY = stripTop;
    f.stripH = kStripMm * k;
    f.x = std::floor(cx - kBrick.body.w * k * 0.5f) + 0.5f;
    f.y = std::floor(stripTop + f.stripH + kStripGapMm * k) + 0.5f;
    return f;
}

void screenRect(const BrickFrame& f, float* x, float* y, float* w, float* h) {
    const guide::Box& s = kBrick.screen;
    *x = f.px(s.x);
    *y = f.py(s.y);
    *w = s.w * f.k;
    *h = s.h * f.k;
}

void drawBrick(Canvas& c, const BrickFrame& f, const BrickState& st) {
    const Theme& t = theme();
    const guide::Body& b = kBrick.body;

    // ---- the shoulder strip, seen from above ----
    {
        const float x0 = f.x, w = b.w * f.k, y0 = f.stripY, h = f.stripH;
        c.fillRoundedRect(x0, y0, w, h, 2.2f * f.k, t.panel);
        c.strokeRoundedRect(x0, y0, w, h, 2.2f * f.k, restLine(), 1.5f);
        const float by = y0 + 1.5f * f.k, bh = h - 3.f * f.k;
        for (int i = 0; i < kBrick.controlCount; ++i) {
            const Control& ctl = kBrick.controls[i];
            if (ctl.view != View::Shoulders) continue;
            const float bx = f.px(ctl.x), bw = ctl.w * f.k;
            if (ctl.shape == Shape::PortBlock) {
                kit::caps(c, bx + bw * 0.5f, by + bh * 0.5f + 4.f, "from above", 10.f, kit::faint(),
                          AlignCenter | AlignBaseline);
                continue;
            }
            const bool held = contains(st.held, ctl.id), lit = contains(st.labelled, ctl.id);
            if (held) c.fillRoundedRect(bx, by, bw, bh, 1.0f * f.k, t.neutral);
            else c.strokeRoundedRect(bx, by, bw, bh, 1.0f * f.k, lit ? litLine() : restLine(), lit ? 2.f : 1.5f);
            c.text(bx + bw * 0.5f, by + bh * 0.5f + 0.5f, ctl.letter, Font::SemiBold, 15.f,
                   held ? t.background : (lit ? t.neutral : kit::dim()), AlignCenter | AlignMiddle);
            if (held) heldWord(c, bx + bw * 0.5f, y0 - 6.f, AlignCenter | AlignBaseline);
        }
    }

    // ---- the front ----
    bodyPath(c, f);
    c.fill(t.panel);
    bodyPath(c, f);
    c.stroke(t.neutral, 1.5f);

    const guide::Box& g = kBrick.glass;
    c.fillRoundedRect(f.px(g.x), f.py(g.y), g.w * f.k, g.h * f.k, g.r * f.k, mix(t.background, t.panel, 0.4f));
    c.strokeRoundedRect(f.px(g.x), f.py(g.y), g.w * f.k, g.h * f.k, g.r * f.k, t.body, stroke::kHair);
    float sx, sy, sw, sh;
    screenRect(f, &sx, &sy, &sw, &sh);
    c.fillRect(sx, sy, sw, sh, t.background);
    c.strokeRect(sx, sy, sw, sh, t.body, 1.f);

    // Quiet landmarks: the badge and the two speaker grilles.
    const guide::Box& bd = kBrick.badge;
    c.strokeRoundedRect(f.px(bd.x), f.py(bd.y), bd.w * f.k, bd.h * f.k, bd.r * f.k, kit::faint(), 1.f);
    // The dots as round-ended specks of one opaque stroke: one draw call for all of them.
    c.beginPath();
    for (const guide::Grille& gr : kBrick.grilles) {
        for (int row = 0; row < 2; ++row) {
            const float y = gr.cy + (float(row) - 0.5f) * gr.rowGap;
            for (int i = 0; i < gr.rows[row]; ++i) {
                const float x = gr.cx + (float(i) - float(gr.rows[row] - 1) * 0.5f) * gr.pitch;
                c.moveTo(f.px(x) - 0.25f, f.py(y));
                c.lineTo(f.px(x) + 0.25f, f.py(y));
            }
        }
    }
    c.stroke(kit::faint(), 2.f * kBrick.grilles[0].dotR * f.k, Cap::Round);

    // The D-pad: the cross, then the arms that have labels, brighter.
    dpadPath(c, f);
    c.stroke(restLine(), 1.5f);
    for (int i = 0; i < kBrick.controlCount; ++i) {
        const Control& ctl = kBrick.controls[i];
        if (ctl.shape != Shape::DpadArm) continue;
        float x, y, w, h, dx, dy;
        armRect(ctl.dir, &x, &y, &w, &h);
        dirOf(ctl.dir, &dx, &dy);
        const bool held = contains(st.held, ctl.id), lit = contains(st.labelled, ctl.id);
        if (held) c.fillRoundedRect(f.px(x), f.py(y), w * f.k, h * f.k, 0.9f * f.k, t.neutral);
        else if (lit) c.strokeRoundedRect(f.px(x), f.py(y), w * f.k, h * f.k, 0.9f * f.k, litLine(), 2.f);
        const float ax = f.px(x + w * 0.5f), ay = f.py(y + h * 0.5f);
        triangle(c, ax, ay, dx, dy, 1.0f * f.k, held ? t.background : (lit ? t.neutral : kit::faint()));
    }

    // Round and pill-shaped controls.
    for (int i = 0; i < kBrick.controlCount; ++i) {
        const Control& ctl = kBrick.controls[i];
        if (ctl.view != View::Front || (ctl.shape != Shape::Circle && ctl.shape != Shape::Pill)) continue;
        const bool held = contains(st.held, ctl.id), lit = contains(st.labelled, ctl.id);
        const Color line = lit || held ? litLine() : restLine();
        const float cx = f.px(ctl.cx), cy = f.py(ctl.cy);
        if (ctl.shape == Shape::Circle) {
            const float r = ctl.r * f.k;
            if (held) c.fillCircle(cx, cy, r, t.neutral);
            else c.strokeCircle(cx, cy, r, line, lit ? 2.f : 1.5f);
            markOf(c, ctl, cx, cy, r, held ? t.background : (lit ? t.neutral : kit::dim()));
            if (held) heldWord(c, cx, cy - r - 6.f, AlignCenter | AlignBaseline);
        } else {
            const float w = ctl.w * f.k, h = ctl.h * f.k;
            if (held) c.fillRoundedRect(cx - w * 0.5f, cy - h * 0.5f, w, h, h * 0.5f, t.neutral);
            else c.strokeRoundedRect(cx - w * 0.5f, cy - h * 0.5f, w, h, h * 0.5f, line, lit ? 2.f : 1.5f);
        }
    }

    // The sticks.
    for (int i = 0; i < kBrick.controlCount; ++i) {
        const Control& ctl = kBrick.controls[i];
        if (ctl.shape == Shape::Stick) drawStick(c, f, ctl, st, std::strcmp(ctl.id, "ls") == 0);
    }

    // The right edge: the slider, with its knob where it is, and the power key (not ours).
    for (int i = 0; i < kBrick.controlCount; ++i) {
        const Control& ctl = kBrick.controls[i];
        if (ctl.view != View::SideRight) continue;
        const float x0 = f.right(), y0 = f.py(ctl.cy - ctl.len * 0.5f), w = ctl.out * f.k + 1.5f, h = ctl.len * f.k;
        if (ctl.shape == Shape::Slider) {
            const bool lit = contains(st.labelled, ctl.id);
            c.strokeRoundedRect(x0, y0, w, h, 2.f, lit ? litLine() : restLine(), lit ? 2.f : 1.5f);
            const float ky = st.sliderPlay ? y0 + 2.f : y0 + h * 0.5f;
            c.fillRoundedRect(x0 + 1.f, ky, w + 1.5f, h * 0.5f - 2.f, 1.5f, t.neutral);
        } else {
            c.strokeRoundedRect(x0, y0, w, h, 2.f, kit::faint(), 1.f);
        }
    }
}

// ---- labels ----

namespace {

struct Item {
    LabelPlace place;
    float ty = 0.f;              // where its line arrives, before spreading
    int lines = 1;
};

// Where a line from the middle of a control's outline towards (tx, ty) leaves it.
void edgePoint(const BrickFrame& f, const Control& ctl, float tx, float ty, float* ex, float* ey) {
    if (ctl.shape == Shape::Circle || ctl.shape == Shape::Stick) {
        const float cx = f.px(ctl.cx), cy = f.py(ctl.cy), r = ctl.r * f.k;
        float d = std::hypot(tx - cx, ty - cy);
        if (d < 1e-3f) d = 1.f;
        *ex = cx + (tx - cx) / d * r;
        *ey = cy + (ty - cy) / d * r;
        return;
    }
    float x, y, w, h;
    if (ctl.shape == Shape::DpadArm) {
        armRect(ctl.dir, &x, &y, &w, &h);
    } else if (ctl.shape == Shape::Pill) {
        x = ctl.cx - ctl.w * 0.5f, y = ctl.cy - ctl.h * 0.5f, w = ctl.w, h = ctl.h;
    } else {   // slider, side key
        x = kBrick.body.w, y = ctl.cy - ctl.len * 0.5f, w = ctl.out + 0.4f, h = ctl.len;
    }
    const float cx = f.px(x + w * 0.5f), cy = f.py(y + h * 0.5f), hw = w * f.k * 0.5f, hh = h * f.k * 0.5f;
    const float dx = tx - cx, dy = ty - cy;
    float tt = 1e9f;
    if (std::fabs(dx) > 1e-4f) tt = std::min(tt, hw / std::fabs(dx));
    if (std::fabs(dy) > 1e-4f) tt = std::min(tt, hh / std::fabs(dy));
    if (tt > 1e8f) tt = 0.f;
    *ex = cx + dx * tt;
    *ey = cy + dy * tt;
}

// Spreads a column's labels so none overlaps the next, keeping them between top and bottom.
void spread(std::vector<Item>& items, float step, float gap, float top, float bottom) {
    std::sort(items.begin(), items.end(), [](const Item& a, const Item& b) { return a.ty < b.ty; });
    for (Item& it : items) it.place.y = it.ty;
    const int n = int(items.size());
    if (n == 0) return;
    for (int pass = 0; pass < 200; ++pass) {
        bool moved = false;
        for (int i = 1; i < n; ++i) {
            const float need = float(items[size_t(i - 1)].lines) * step + gap;
            const float have = items[size_t(i)].place.y - items[size_t(i - 1)].place.y;
            if (have < need - 0.01f) {
                const float push = (need - have) * 0.5f;
                items[size_t(i - 1)].place.y -= push;
                items[size_t(i)].place.y += push;
                moved = true;
            }
        }
        // The ends: nothing above the top or below the bottom.
        const float first = items[0].place.y - step * 0.5f;
        if (first < top) {
            const float d = top - first;
            for (Item& it : items) it.place.y += d;
            moved = true;
        }
        const Item& last = items[size_t(n - 1)];
        const float end = last.place.y + float(last.lines - 1) * step + step * 0.5f;
        if (end > bottom + 0.01f) {
            const float d = end - bottom;
            for (Item& it : items) it.place.y -= d;
            moved = true;
        }
        if (!moved) break;
    }
}

void drawItem(Canvas& c, const BrickLabel& L, const LabelPlace& it, bool left, float colX, float size, float step,
              float columnW) {
    const Theme& t = theme();
    const Color lineCol = kit::dim();
    const float endX = left ? colX + 8.f : colX - 8.f;
    // The leader: from the control, through its via points, to the label.
    c.beginPath();
    c.moveTo(it.sx, it.sy);
    float lx = it.sx, ly = it.sy;
    for (int v = 0; v < it.viaCount; ++v) {
        lx = it.via[v][0];
        ly = it.via[v][1];
        c.lineTo(lx, ly);
    }
    if (std::fabs(ly - it.y) > 0.5f) {
        // A short slant where the line steps to the label's height, near the column.
        const float elbow = left ? endX + 22.f : endX - 22.f;
        const float slant = std::min(std::fabs(ly - it.y), 14.f);
        c.lineTo(elbow, ly);
        c.lineTo(left ? elbow - slant : elbow + slant, it.y);
    }
    c.lineTo(endX, it.y);
    c.stroke(lineCol, 1.2f, Cap::Round, Join::Round);
    c.fillCircle(it.sx, it.sy, 2.2f, t.neutral);

    for (size_t i = 0; i < L.lines.size(); ++i) {
        const LabelLine& line = L.lines[i];
        const float y = it.y + float(i) * step;
        float tx = colX;
        if (line.axis > 0) {
            // The axis's arrow, in the colour it moves, at the end of the line nearest the drawing.
            const float aw = 16.f;
            const float ax = left ? colX - aw * 0.5f : colX + aw * 0.5f;
            axisArrow(c, ax, y, line.axis, aw, line.hue >= 0 ? hueColor(line.hue) : t.neutral);
            tx = left ? colX - aw - 6.f : colX + aw + 6.f;
        }
        const Color col = L.bright ? t.neutral : kit::dim();
        kit::fitText(c, tx, y + size * 0.36f, line.text, Font::Medium, size,
                     columnW - std::fabs(tx - colX), col, (left ? AlignRight : AlignLeft) | AlignBaseline);
    }
}

}  // namespace

std::vector<LabelPlace> placeBrickLabels(const BrickFrame& f, const std::vector<BrickLabel>& labels, float leftX,
                                         float rightX, float top, float bottom, float size) {
    const float step = std::floor(size * 1.22f + 0.5f);
    const float gap = 5.f;
    std::vector<Item> cols[2];   // left, right
    std::vector<LabelPlace> out;
    const float stripMid = f.stripY + f.stripH * 0.5f;
    const float gapMid = f.stripY + f.stripH + (f.y - f.stripY - f.stripH) * 0.5f;

    for (size_t li = 0; li < labels.size(); ++li) {
        const BrickLabel& L = labels[li];
        const Control* ctl = guide::findControl(L.control.c_str());
        if (!ctl || L.lines.empty()) continue;
        Item it;
        LabelPlace& p = it.place;
        p.label = int(li);
        it.lines = int(L.lines.size());
        if (ctl->view == View::Shoulders) {
            // L1 and R1 reach out sideways; L2 and R2, inside them, go down into the gap first.
            const bool left = ctl->x + ctl->w * 0.5f < kBrick.body.w * 0.5f;
            const bool outer = std::strcmp(ctl->id, "l1") == 0 || std::strcmp(ctl->id, "r1") == 0;
            const float bx = f.px(ctl->x), bw = ctl->w * f.k;
            if (outer) {
                p.sx = left ? bx : bx + bw;
                p.sy = stripMid;
                it.ty = stripMid;
            } else {
                p.sx = bx + bw * 0.5f;
                p.sy = f.stripY + f.stripH - 1.5f * f.k;
                p.via[0][0] = p.sx;
                p.via[0][1] = gapMid;
                p.viaCount = 1;
                it.ty = gapMid;
            }
            p.column = left ? 0 : 1;
            cols[p.column].push_back(it);
            continue;
        }
        if (ctl->side == guide::Side::Bottom) {
            // Below the body, under the control.
            p.column = 2;
            p.sx = f.px(ctl->cx);
            p.sy = f.py(ctl->cy + ctl->r);
            p.y = f.bottom() + size * 1.15f;
            out.push_back(p);
            continue;
        }
        if (ctl->side == guide::Side::None) continue;
        const bool left = ctl->side == guide::Side::Left;
        for (int v = 0; v < ctl->viaCount; ++v) {
            p.via[v][0] = f.px(ctl->via[v].x);
            p.via[v][1] = f.py(ctl->via[v].y);
        }
        p.viaCount = ctl->viaCount;
        // Where the line sets off: towards its first via point, or sideways to its column.
        float tx, ty;
        if (p.viaCount > 0) {
            tx = p.via[0][0];
            ty = p.via[0][1];
        } else {
            float cy = ctl->cy;
            if (ctl->shape == Shape::DpadArm) {
                float x, y, w, h;
                armRect(ctl->dir, &x, &y, &w, &h);
                cy = y + h * 0.5f;
            }
            ty = f.py(cy);
            tx = left ? leftX : rightX;
        }
        edgePoint(f, *ctl, tx, ty, &p.sx, &p.sy);
        it.ty = p.viaCount > 0 ? p.via[p.viaCount - 1][1] : p.sy;
        p.column = left ? 0 : 1;
        cols[p.column].push_back(it);
    }
    for (int side = 0; side < 2; ++side) {
        spread(cols[side], step, gap, top, bottom);
        for (const Item& it : cols[side]) out.push_back(it.place);
    }
    return out;
}

void drawBrickLabels(Canvas& c, const BrickFrame& f, const std::vector<BrickLabel>& labels,
                     const std::vector<LabelPlace>& places, float leftX, float rightX, float size, float columnW) {
    (void)f;
    const float step = std::floor(size * 1.22f + 0.5f);
    for (const LabelPlace& p : places) {
        if (p.label < 0 || size_t(p.label) >= labels.size()) continue;
        const BrickLabel& L = labels[size_t(p.label)];
        if (p.column < 2) {
            drawItem(c, L, p, p.column == 0, p.column == 0 ? leftX : rightX, size, step, columnW);
            continue;
        }
        c.line(p.sx, p.sy, p.sx, p.y - size * 0.95f, kit::dim(), 1.2f);
        c.fillCircle(p.sx, p.sy, 2.2f, theme().neutral);
        for (size_t i = 0; i < L.lines.size(); ++i)
            kit::fitText(c, p.sx, p.y + float(i) * step, L.lines[i].text, Font::Medium, size, columnW,
                         L.bright ? theme().neutral : kit::dim(), AlignCenter | AlignBaseline);
    }
}

}  // namespace nr
