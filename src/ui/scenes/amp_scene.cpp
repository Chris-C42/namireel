// SPDX-License-Identifier: GPL-3.0-or-later
// The AMP page shared by every synth: the envelope as a harbour breakwater seen side on.
//
//   blue    attack    the slope up out of the water to the summit
//   green   decay     the slope down from the summit to the deck
//   white   sustain   the deck: its height above the water
//   orange  release   the ramp from the end of the deck back into the water
// Widths follow the times on the controls' own (logarithmic) scale and heights follow the
// level, so the outline is the envelope plot with the water as zero.
// R2 row:
//   blue    mode      lamps on the deck: four for poly, one for mono, one with bunting for legato
//   green   glide     a gull, and how long its glide is
//   white   velocity  how high the spray jumps at the foot of the slope
//   orange  volume    how far the pier-head light reaches
// Live: the water rises with the output level, lamps light one per sounding voice, and the
// pier-head light burns while it sounds.
#include "ui/scenes/amp_scene.h"

#include <cmath>
#include <cstdio>

#include "ui/scenes/scene_util.h"

namespace nr {

namespace {

using namespace scenes;

const float kW = 1024.f, kH = 512.f;
const float kWater = 432.f;   // zero level
const float kTop = 118.f;     // full level
const float kX0 = 86.f;       // where the attack leaves the water
const float kSpan = 226.f;    // width of a time segment at the top of its control
const float kMinSpan = 14.f;
const float kDeck = 180.f;    // the sustain deck's length

struct State {
    Phase water, gull;
};
State& state() {
    static State s;
    return s;
}

struct Profile {
    float x0, x1, x2, x3, x4, yS;
};

// A point on one of the profile's curves, t in 0..1. seg: 0 attack, 1 decay, 2 deck, 3 release.
void curvePoint(const Profile& p, int seg, float t, float& x, float& y) {
    const float u = 1.f - t;
    if (seg == 0) {   // quadratic: quick at first, easing into the summit
        const float cx = p.x0 + (p.x1 - p.x0) * 0.45f, cy = kTop + (kWater - kTop) * 0.25f;
        x = u * u * p.x0 + 2.f * u * t * cx + t * t * p.x1;
        y = u * u * kWater + 2.f * u * t * cy + t * t * kTop;
        return;
    }
    if (seg == 2) {
        x = p.x2 + (p.x3 - p.x2) * t;
        y = p.yS;
        return;
    }
    // Decay and release: cubic falls, steep first and settling.
    const float ax = seg == 1 ? p.x1 : p.x3, ay = seg == 1 ? kTop : p.yS;
    const float bx = seg == 1 ? p.x2 : p.x4, by = seg == 1 ? p.yS : kWater;
    const float w = bx - ax;
    const float c1x = ax + w * 0.18f, c1y = ay + (by - ay) * 0.72f;
    const float c2x = ax + w * 0.45f, c2y = by;
    x = u * u * u * ax + 3.f * u * u * t * c1x + 3.f * u * t * t * c2x + t * t * t * bx;
    y = u * u * u * ay + 3.f * u * u * t * c1y + 3.f * u * t * t * c2y + t * t * t * by;
}

void addSegment(Canvas& c, const Profile& p, int seg, bool move) {
    float x, y;
    curvePoint(p, seg, 0.f, x, y);
    if (move) c.moveTo(x, y);
    if (seg == 0) {
        c.quadTo(p.x0 + (p.x1 - p.x0) * 0.45f, kTop + (kWater - kTop) * 0.25f, p.x1, kTop);
    } else if (seg == 2) {
        c.lineTo(p.x3, p.yS);
    } else {
        const float ax = seg == 1 ? p.x1 : p.x3, ay = seg == 1 ? kTop : p.yS;
        const float bx = seg == 1 ? p.x2 : p.x4, by = seg == 1 ? p.yS : kWater;
        const float w = bx - ax;
        c.cubicTo(ax + w * 0.18f, ay + (by - ay) * 0.72f, ax + w * 0.45f, by, bx, by);
    }
}

void drawLamp(Canvas& c, float x, float deckY, bool lit, float act, Color col, float width) {
    const Theme& t = theme();
    c.line(x, deckY, x, deckY - 30.f, col, width);
    if (lit) {
        glow(c, x, deckY - 37.f, 3.f, 26.f, t.neutral.alpha(0.22f + 0.3f * act));
        c.fillRoundedRect(x - 5.f, deckY - 43.f, 10.f, 12.f, 2.f, t.neutral);
    }
    c.strokeRoundedRect(x - 5.f, deckY - 43.f, 10.f, 12.f, 2.f, col, stroke::kHair * 1.4f);
    c.line(x - 7.f, deckY - 45.f, x + 7.f, deckY - 45.f, col, stroke::kHair * 1.4f);
}

void drawGull(Canvas& c, float x, float y, float glide, Color col, float width) {
    // Two arched wings meeting at the body. With no glide they are raised mid-beat; as the
    // glide grows they spread out flat.
    const float g = sat(glide * 3.f);
    const float tipY = lerp(-7.f, 3.f, g), tipX = lerp(15.f, 22.f, g), arch = lerp(-22.f, -9.f, g);
    c.beginPath();
    c.moveTo(x - tipX, y + tipY);
    c.quadTo(x - tipX * 0.5f, y + arch, x, y + 2.f);
    c.quadTo(x + tipX * 0.5f, y + arch, x + tipX, y + tipY);
    c.stroke(col, width);
    // The glide: a dashed path back to where it stopped flapping.
    const float len = 300.f * glide;
    const float dash = 9.f, gap = 9.f;
    c.beginPath();
    for (float d = 30.f; d < 30.f + len; d += dash + gap) {
        const float e = std::fmin(d + dash, 30.f + len);
        c.moveTo(x - d, y - d * 0.06f);
        c.lineTo(x - e, y - e * 0.06f);
    }
    c.stroke(col.alpha(0.8f), stroke::kHair * 1.6f);
}

}  // namespace

void drawAmpScene(Canvas& c, const SceneInput& in) {
    const Theme& t = theme();
    const LiveState& l = *in.live;
    State& st = state();
    const int base = in.page * 8;
    const float att = pv(in, base + 0), dec = pv(in, base + 1), sus = pv(in, base + 2), rel = pv(in, base + 3);
    const int mode = stepOf(pv(in, base + 4), 3);
    const float glide = pv(in, base + 5), vel = pv(in, base + 6), vol = pv(in, base + 7);
    const float act = activity(l);
    const bool mainRow = !in.altRow;

    st.water.advance(in.dt, 0.08f + 0.9f * act);
    st.gull.advance(in.dt, 0.25f);

    Profile p;
    p.x0 = kX0;
    p.x1 = p.x0 + kMinSpan + kSpan * att;
    p.x2 = p.x1 + kMinSpan + kSpan * dec;
    p.x3 = p.x2 + kDeck;
    p.x4 = p.x3 + kMinSpan + kSpan * rel;
    p.yS = kWater - (kWater - kTop) * sus;

    const float waterY = kWater - 32.f * sat(l.level);

    c.save();
    fitBox(c, in.area, kW, kH);

    // Sky: a faint glow low down.
    c.beginPath();
    c.rect(0.f, 0.f, kW, kWater);
    c.fillLinear(0.f, 0.f, 0.f, kWater, t.background, mix(t.background, t.body, 0.22f));

    // The gull (R2 green: glide).
    {
        const Color col = tint(in, 1, 1, t.body);
        const float bob = 2.5f * std::sin(float(st.gull.v) * 2.f);
        drawGull(c, 650.f, 34.f + bob, glide, col, in.altRow ? lineFor(in, 1, 1) : stroke::kLine);
    }

    // The pier-head light's beam (R2 orange: volume), behind the structure.
    const float lampX = p.x3 - 12.f, lampY = p.yS - 58.f;
    {
        // Longer and brighter with the volume; it stops short of the picture's edge.
        const float len = std::fmin(50.f + 320.f * vol, kW - 8.f - lampX);
        const float spread = 4.f + 0.045f * len;
        const Color col = in.altRow ? hueDim(3) : t.neutral;
        const float a = (in.altRow ? (isTouched(in, 3, 1) ? 0.7f : 0.5f) : 0.16f + 0.2f * act) * (0.55f + 0.45f * vol);
        c.beginPath();
        c.moveTo(lampX, lampY - 3.f);
        c.lineTo(lampX + len, lampY - spread);
        c.lineTo(lampX + len, lampY + spread);
        c.lineTo(lampX, lampY + 3.f);
        c.closePath();
        c.fillLinear(lampX, lampY, lampX + len, lampY, col.alpha(a), col.alpha(0.f));
    }

    // The breakwater's body, down to the sea bed.
    c.beginPath();
    c.moveTo(p.x0 - 30.f, kH);
    c.lineTo(p.x0, kWater);
    addSegment(c, p, 0, false);
    addSegment(c, p, 1, false);
    addSegment(c, p, 2, false);
    addSegment(c, p, 3, false);
    c.lineTo(p.x4 + 30.f, kH);
    c.closePath();
    c.fillLinear(0.f, kTop, 0.f, kH, mix(t.panel, t.body, 0.7f), mix(t.background, t.panel, 0.6f));

    // Courses of stone: each one spans the body at its height.
    {
        const int n = 96;
        float px[n], py[n];
        for (int i = 0; i < n; ++i) {
            const int seg = i * 4 / n;
            const float tt = float(i - seg * (n / 4)) / float(n / 4 - 1);
            curvePoint(p, seg, tt, px[i], py[i]);
        }
        // Laid in courses with staggered joints. The courses are one stroke and the joints
        // another, the joints stopping at the edge of the course lines: no two marks of a
        // stroke touch, so the canvas can send each stroke to the GPU in one draw call
        // instead of three per mark (these see-through lines were most of this scene's calls).
        const Color mortar = mix(t.body, t.neutral, 0.1f).alpha(0.4f);
        const float half = stroke::kHair * 0.5f;
        const int kRows = 16;
        float rowA[kRows], rowB[kRows];
        bool rowOn[kRows];
        int rows = 0;
        for (float y = kWater - 34.f; y > kTop + 10.f && rows < kRows; y -= 34.f, ++rows) {
            int first = -1, last = -1;
            for (int i = 0; i < n; ++i)
                if (py[i] <= y - 6.f) {
                    if (first < 0) first = i;
                    last = i;
                }
            rowOn[rows] = first >= 0 && px[last] - px[first] >= 16.f;
            rowA[rows] = rowOn[rows] ? px[first] + 8.f : 0.f;
            rowB[rows] = rowOn[rows] ? px[last] - 8.f : 0.f;
        }
        bool any = false;
        for (int r = 0; r < rows; ++r) {
            if (!rowOn[r]) continue;
            const float y = kWater - 34.f * float(r + 1);
            if (!any) c.beginPath();
            any = true;
            c.moveTo(rowA[r], y);
            c.lineTo(rowB[r], y);
        }
        if (any) c.stroke(mortar, stroke::kHair);
        any = false;
        for (int r = 0; r < rows; ++r) {
            if (!rowOn[r]) continue;
            const float y = kWater - 34.f * float(r + 1);
            for (float j = rowA[r] + ((r & 1) ? 26.f : 52.f); j < rowB[r] - 10.f; j += 52.f) {
                // A joint hangs from its own course and stands on the one below, where that
                // one reaches under it; a free end keeps its rounded tip's length.
                const bool stands = r > 0 && rowOn[r - 1] && j >= rowA[r - 1] && j <= rowB[r - 1];
                if (!any) c.beginPath();
                any = true;
                c.moveTo(j, y + half);
                c.lineTo(j, stands ? y + 34.f - half : y + 34.f + half * 0.5f);
            }
        }
        if (any) c.stroke(mortar, stroke::kHair, Cap::Butt);
    }

    // Where one stage hands over to the next.
    {
        const float xs[3] = {p.x1, p.x2, p.x3};
        const float ys[3] = {kTop, p.yS, p.yS};
        c.beginPath();
        for (int i = 0; i < 3; ++i)
            for (float y = ys[i] + 10.f; y < kWater - 4.f; y += 12.f) {
                c.moveTo(xs[i], y);
                c.lineTo(xs[i], std::fmin(y + 5.f, kWater - 4.f));
            }
        c.stroke(t.body, stroke::kHair);
    }

    // The water: zero level at rest, rising with the output. The outline is drawn over it,
    // so a deck at zero sustain still shows.
    {
        const int n = 41;
        float xy[n * 2];
        const float ph = float(st.water.v) * 2.4f;
        const float amp = 1.5f + 3.5f * act;
        for (int i = 0; i < n; ++i) {
            const float x = kW * float(i) / float(n - 1);
            xy[i * 2] = x;
            xy[i * 2 + 1] = waterY + amp * std::sin(x * 0.03f + ph) + 0.8f * std::sin(x * 0.071f - ph * 0.6f);
        }
        c.beginPath();
        c.moveTo(0.f, kH);
        for (int i = 0; i < n; ++i) c.lineTo(xy[i * 2], xy[i * 2 + 1]);
        c.lineTo(kW, kH);
        c.closePath();
        c.fill(mix(t.background, t.body, 0.22f).alpha(0.8f));
        c.polyline(xy, n, t.neutral.alpha(0.8f), stroke::kLine);
    }

    // The outline: four stages, four colours.
    for (int seg = 0; seg < 4; ++seg) {
        c.beginPath();
        addSegment(c, p, seg, true);
        const Color col = mainRow ? hueColor(seg) : t.neutral.alpha(0.75f);
        c.stroke(col, mainRow ? lineFor(in, seg, 0) : stroke::kLine);
    }

    // Lamps on the deck (R2 blue: mode).
    {
        const Color col = tint(in, 0, 1, t.neutral);
        const float w = in.altRow ? lineFor(in, 0, 1) : stroke::kLine;
        const int lamps = mode == 0 ? 4 : 1;
        for (int i = 0; i < lamps; ++i) {
            const float x = lamps == 1 ? p.x2 + kDeck * 0.42f : p.x2 + 22.f + 38.f * float(i);
            drawLamp(c, x, p.yS, i < int(l.voices), act, col, w);
        }
        if (mode == 2) {   // legato: one lamp, strung to both ends of the deck
            const float lx = p.x2 + kDeck * 0.42f, ly = p.yS - 44.f;
            const float ends[2] = {p.x2 + 6.f, p.x3 - 26.f};
            for (int s = 0; s < 2; ++s) {
                const float ex = ends[s], ey = p.yS - 16.f;
                const float mx = (lx + ex) * 0.5f, my = std::fmax(ly, ey) + 12.f;
                c.beginPath();
                c.moveTo(lx, ly);
                c.quadTo(mx, my, ex, ey);
                c.stroke(col, stroke::kHair * 1.4f);
                for (int k = 1; k < 5; ++k) {
                    const float tt = float(k) / 5.f, u = 1.f - tt;
                    const float fx = u * u * lx + 2.f * u * tt * mx + tt * tt * ex;
                    const float fy = u * u * ly + 2.f * u * tt * my + tt * tt * ey;
                    c.beginPath();
                    c.moveTo(fx - 4.f, fy);
                    c.lineTo(fx + 4.f, fy);
                    c.lineTo(fx, fy + 9.f);
                    c.closePath();
                    c.fill(col);
                }
            }
        }
    }

    // The pier-head light: a little tower at the end of the deck, lit while it sounds.
    {
        const Color col = in.altRow ? hueDim(3) : t.neutral;
        const float w = in.altRow ? lineFor(in, 3, 1) : stroke::kLine;
        c.beginPath();
        c.moveTo(lampX - 7.f, p.yS);
        c.lineTo(lampX - 4.f, lampY + 9.f);
        c.lineTo(lampX + 4.f, lampY + 9.f);
        c.lineTo(lampX + 7.f, p.yS);
        c.fill(t.panel);
        c.stroke(col, w);
        if (act > 0.f) glow(c, lampX, lampY, 3.f, 24.f, t.neutral.alpha(0.5f * act));
        c.fillRoundedRect(lampX - 5.f, lampY - 6.f, 10.f, 13.f, 2.f, act > 0.f ? t.neutral : t.body);
        c.strokeRoundedRect(lampX - 5.f, lampY - 6.f, 10.f, 13.f, 2.f, col, stroke::kHair * 1.4f);
        c.beginPath();
        c.moveTo(lampX - 7.f, lampY - 6.f);
        c.lineTo(lampX, lampY - 13.f);
        c.lineTo(lampX + 7.f, lampY - 6.f);
        c.closePath();
        c.fill(col);
    }

    // Spray at the foot of the slope (R2 white: velocity); it jumps with each note.
    {
        const Color col = tint(in, 2, 1, t.neutral.alpha(0.5f));
        const float w = in.altRow ? lineFor(in, 2, 1) : stroke::kHair * 1.6f;
        const float hs = (10.f + 150.f * vel) * (0.55f + 0.45f * act);
        const float x = p.x0 - 3.f, y = waterY;
        // A splash crown where the wave meets the slope, and four fans of drops thrown back
        // from it, thinning out towards the top.
        static const float kJet[4][3] = {{0.f, 1.f, 0.08f}, {-5.f, 0.78f, 0.16f}, {-10.f, 0.55f, 0.24f}, {-15.f, 0.34f, 0.3f}};
        c.beginPath();
        c.moveTo(x - 22.f, y + 1.f);
        c.quadTo(x - 14.f, y - 9.f - 6.f * vel, x - 8.f, y - 1.f);
        c.quadTo(x - 4.f, y - 12.f - 8.f * vel, x + 1.f, y - 2.f);
        c.stroke(col, w);
        for (int j = 0; j < 4; ++j) {
            const float bx = x + kJet[j][0], top = hs * kJet[j][1], lean = hs * kJet[j][2];
            for (int d = 0; d < 5; ++d) {
                const float tt = 0.28f + 0.18f * float(d), u = 1.f - tt;
                const float px = u * u * bx + 2.f * u * tt * (bx - lean * 0.3f) + tt * tt * (bx - lean);
                const float py = u * u * y + 2.f * u * tt * (y - top * 0.75f) + tt * tt * (y - top);
                c.fillCircle(px, py, (1.4f + 1.4f * vel) * (1.15f - 0.12f * float(d)), col);
            }
        }
    }

    c.restore();
}

void registerAmpScene(const char* synthId, int page) {
    char key[96];
    std::snprintf(key, sizeof key, "%s#%d", synthId, page);
    registerScene(key, drawAmpScene);
}

}  // namespace nr
