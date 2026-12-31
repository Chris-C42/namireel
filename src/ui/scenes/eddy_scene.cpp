// SPDX-License-Identifier: GPL-3.0-or-later
// nami.eddy: the eddy behind a rock in a tidal stream, from the bank above it. What the stream
// carries past is caught and goes round: leaves, one for each grain sounding.
//
// ECHO, main row:
//   blue    time      the eddy's rim: a wide pool for a long delay
//   green   feedback  the current winding in: more turns before it is gone
//   white   size      the leaves: long ones for long grains
//   orange  mix       a paper boat: going by on the stream with the dry sound, in the eddy with the wet
// R2 row:
//   blue    sync      mooring posts round the rim, more for a longer note; none when free
//   green   tone      glitter on the water
//   white   density   how many leaves go round
//   orange  freeze    a frost star on the rock; with it on, the eddy is iced over and stands still
// GRAINS, main row:
//   blue    interval  rings over the water (up) or sunk in it (down), as far as grains are moved
//   green   share     the leaves riding those rings
//   white   reverse   the arrows along the rim, turned against the stream
//   orange  spread    two rocks either side
// R2 row:
//   blue    clock     pebbles along the bank: one for each grain in a beat; one big one when free
//   green   scatter   the foam outside the rim
//   white   shape     the wave at the bank: the window's outline, a block or a swell
//   orange  gaps      a row of reeds, some bent away
// Live: the water turns while it sounds; each leaf is a grain, round by how far back it reads, as
// bright as its window, pointing the way it plays, lifted off the water when it is moved up and
// under it when moved down. The stream's near edge is the output.
#include <cmath>

#include "engines/fx/eddy.h"
#include "ui/scene.h"
#include "ui/scenes/scene_util.h"

namespace nr {

namespace {

using namespace scenes;

const float kW = 1024.f, kH = 512.f;
const float kCx = 520.f, kCy = 268.f;
const float kSquash = 0.42f;
const float kHalfTurn = 0.5f * kTau;
const float kFar = 96.f;       // the far bank
const float kNear = 428.f;     // the near bank's edge

struct State {
    Phase turn;
};
State& state() {
    static State s;
    return s;
}

void ellipsePoint(float r, float a, float* x, float* y) {
    *x = kCx + r * std::cos(a);
    *y = kCy + r * kSquash * std::sin(a);
}

// A leaf of length len at (x, y), pointing along `angle` (screen radians), squashed like the water.
void addLeaf(Canvas& c, float x, float y, float len, float angle) {
    const float ux = std::cos(angle), uy = std::sin(angle) * (kSquash + 0.15f);
    const float vx = -std::sin(angle) * 0.34f, vy = std::cos(angle) * 0.34f * (kSquash + 0.25f);
    const float h = 0.5f * len;
    c.moveTo(x - ux * h, y - uy * h);
    c.quadTo(x + vx * h, y + vy * h, x + ux * h, y + uy * h);
    c.quadTo(x - vx * h, y - vy * h, x - ux * h, y - uy * h);
}

void addEllipse(Canvas& c, float cx, float cy, float r) {
    const int n = 72;
    for (int i = 0; i <= n; ++i) {
        const float a = kTau * float(i) / float(n);
        const float x = cx + r * std::cos(a), y = cy + r * kSquash * std::sin(a);
        if (i == 0) c.moveTo(x, y);
        else c.lineTo(x, y);
    }
}

void addRock(Canvas& c, float x, float y, float s) {
    c.moveTo(x - 1.0f * s, y);
    c.lineTo(x - 0.72f * s, y - 0.62f * s);
    c.lineTo(x - 0.1f * s, y - 0.95f * s);
    c.lineTo(x + 0.58f * s, y - 0.66f * s);
    c.lineTo(x + 1.0f * s, y);
    c.closePath();
}

}  // namespace

void drawEddyScene(Canvas& c, const SceneInput& in) {
    const Theme& t = theme();
    const LiveState& l = *in.live;
    State& st = state();
    const bool grains = in.page == 1;
    const bool mainRow = !in.altRow;
    const float time = pv(in, Eddy::kTime), feedback = pv(in, Eddy::kFeedback), size = pv(in, Eddy::kSize);
    const float mixv = pv(in, Eddy::kMix), tone = pv(in, Eddy::kTone), density = pv(in, Eddy::kDensity);
    const int sync = stepOf(pv(in, Eddy::kSync), Eddy::kSyncs);
    const bool freeze = stepOf(pv(in, Eddy::kFreeze), 2) == 1;
    const int interval = stepOf(pv(in, Eddy::kInterval), Eddy::kIntervals);
    const float share = pv(in, Eddy::kShare), reverse = pv(in, Eddy::kReverse), spread = pv(in, Eddy::kSpread);
    const int clock = stepOf(pv(in, Eddy::kClock), Eddy::kClocks);
    const float scatter = pv(in, Eddy::kScatter), shape = pv(in, Eddy::kShape), gaps = pv(in, Eddy::kGaps);
    const float act = activity(l);
    const bool sounding = l.level > 0.f || l.v[Eddy::kLiveCount] > 0.f;
    const float ice = freeze ? 1.f : sat(l.v[Eddy::kLiveFrozen]);
    // With sync on the pool is as wide as the delay it comes to.
    const float wide = sync > 0 && sounding ? sat(l.v[Eddy::kLiveTime]) : time;
    const float rim = 120.f + 210.f * wide;
    st.turn.advance(in.dt, sounding ? (0.32f - 0.2f * wide) * (1.f - 0.97f * ice) : 0.f);
    const float turn = kTau * st.turn.frac();

    c.save();
    fitBox(c, in.area, kW, kH);

    // ---- the far bank and the stream ----
    c.beginPath();
    c.rect(0.f, 0.f, kW, kFar);
    c.fillLinear(0.f, 0.f, 0.f, kFar, t.background, mix(t.background, t.body, 0.5f));
    c.beginPath();
    c.rect(0.f, kFar, kW, kH - kFar);
    c.fillLinear(0.f, kFar, 0.f, kH, mix(t.background, t.body, 0.42f), t.background);
    c.beginPath();
    c.moveTo(0.f, kFar);
    for (int i = 0; i <= 16; ++i) {
        const float x = kW * float(i) / 16.f;
        c.lineTo(x, kFar - 14.f - 22.f * hash01(i + 5100));
    }
    c.lineTo(kW, kFar);
    c.closePath();
    c.fill(mix(t.background, t.body, 0.75f));
    c.beginPath();
    c.moveTo(0.f, kFar);
    c.lineTo(kW, kFar);
    c.stroke(shade(t.neutral, 0.35f), stroke::kHair);

    // Streaks of the stream going by, right to left behind the rock and round the pool.
    c.beginPath();
    for (int i = 0; i < 16; ++i) {
        const float y = kFar + 14.f + 300.f * hash01(i + 5200);
        const float x = kW * fract(hash01(i + 5220) + st.turn.frac() * (1.f + float(i % 3)));
        const float len = 30.f + 60.f * hash01(i + 5240);
        const float dx = (x - kCx) / (rim + 60.f), dy = (y - kCy) / ((rim + 60.f) * kSquash);
        if (dx * dx + dy * dy < 1.f) continue;
        c.moveTo(x, y);
        c.lineTo(x + len, y);
    }
    c.stroke(shade(t.neutral, 0.22f), stroke::kHair * 1.3f);

    // ---- the pool ----
    glowEllipse(c, kCx, kCy, rim * 1.05f, rim * 1.05f * kSquash, t.neutral.alpha(0.05f + 0.06f * act));
    if (grains && in.altRow) {
        // The foam outside the rim (R2 green: scatter).
        const int specks = int(10.f + 90.f * scatter);
        c.beginPath();
        for (int k = 0; k < specks; ++k) {
            const float a = kTau * hash01(k + 5300) + 0.5f * turn;
            const float r = rim + (6.f + 90.f * scatter) * hash01(k + 5320);
            float x, y;
            ellipsePoint(r, a, &x, &y);
            addDot(c, x, y);
        }
        c.stroke(hueDim(1), isTouched(in, 1, 1) ? 5.f : 3.6f);
    }
    {
        // The rim (blue: time).
        const bool mine = !grains;
        c.beginPath();
        addEllipse(c, kCx, kCy, rim);
        c.stroke(mine ? tint(in, 0, 0, shade(t.neutral, 0.42f)) : shade(t.neutral, 0.42f),
                 mine && mainRow ? lineFor(in, 0, 0) : stroke::kLine);
    }
    {
        // The current winding in (green: feedback): one turn with no feedback, five at the full.
        const float turns = 0.8f + 4.2f * feedback;
        const int n = int(28.f * turns);
        const Color col = grains ? shade(t.neutral, 0.3f) : tint(in, 1, 0, shade(t.neutral, 0.3f));
        c.beginPath();
        for (int i = 0; i <= n; ++i) {
            const float u = float(i) / float(n);
            float x, y;
            ellipsePoint(rim * (0.94f - 0.84f * u), turn + kTau * turns * u, &x, &y);
            if (i == 0) c.moveTo(x, y);
            else c.lineTo(x, y);
        }
        c.stroke(col, !grains && mainRow ? lineFor(in, 1, 0) * 0.8f : stroke::kHair * 1.4f);
    }

    // ---- the posts round the rim (R2 blue: sync) ----
    if (!grains && (sync > 0 || in.altRow)) {
        const Color col = tint(in, 0, 1, shade(t.neutral, 0.45f));
        const float w = in.altRow ? lineFor(in, 0, 1) : stroke::kHair * 1.6f;
        c.beginPath();
        const int posts = sync > 0 ? sync : 1;
        for (int k = 0; k < posts; ++k) {
            float x, y;
            ellipsePoint(rim + 14.f, -0.5f * kHalfTurn + kTau * float(k) / float(posts), &x, &y);
            const float h = sync > 0 ? 34.f : 6.f;   // free: a stump
            c.moveTo(x, y);
            c.lineTo(x, y - h);
        }
        c.stroke(col, w * 1.3f);
    }

    // ---- the rings of the moved grains (GRAINS, blue: interval) ----
    static const float kUp[Eddy::kIntervals] = {0.f, 0.f, 0.f, 7.f, 12.f, 12.f, 12.f, 12.f};
    static const float kDown[Eddy::kIntervals] = {0.f, 12.f, 7.f, 0.f, 0.f, 12.f, 0.f, 12.f};
    static const float kSecond[Eddy::kIntervals] = {0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 7.f, 7.f};
    const float lift = kUp[interval] * 6.5f, sink = kDown[interval] * 5.f;
    if (grains && mainRow) {
        c.beginPath();
        if (kUp[interval] > 0.f) addEllipse(c, kCx, kCy - lift, rim * 0.72f);
        if (kSecond[interval] > 0.f) addEllipse(c, kCx, kCy - 45.f, rim * 0.82f);
        if (kDown[interval] > 0.f) addEllipse(c, kCx, kCy + sink, rim * 0.6f);
        if (interval == 0) addEllipse(c, kCx, kCy, rim * 0.72f);   // on the water: not moved
        c.stroke(hueColor(0), lineFor(in, 0, 0));
        // The leaves riding them (green: share).
        const int riders = interval > 0 ? int(9.f * share + 0.5f) : int(3.f * share + 0.5f);
        c.beginPath();
        for (int k = 0; k < riders; ++k) {
            const float a = turn + kTau * float(k) / 9.f;
            const bool down = kDown[interval] > 0.f && (kUp[interval] == 0.f || k % 2 == 1);
            const float r = down ? rim * 0.6f : rim * 0.72f;
            addLeaf(c, kCx + r * std::cos(a), kCy + (down ? sink : -lift) + r * kSquash * std::sin(a), 30.f, a + 0.5f * kHalfTurn);
        }
        if (riders > 0) c.stroke(hueColor(1), lineFor(in, 1, 0) * 0.8f);
    }

    // ---- the leaves (white: size; R2 white: density): the grains themselves ----
    {
        const float len = 16.f + 58.f * size;
        const Color col = grains ? shade(t.neutral, 0.85f)
                                 : (mainRow ? hueColor(2) : hueDim(2));
        const float w = !grains && (isTouched(in, 2, 0) || isTouched(in, 2, 1)) ? stroke::kBold : stroke::kLine;
        // How many go round: at rest as many as the density; sounding, one for each grain shown.
        const int still = 1 + int(7.f * density + 0.5f);
        c.beginPath();
        int drawn = 0;
        for (int k = 0; k < (sounding ? (int)Eddy::kLiveGrainCount : still); ++k) {
            float a, r = rim * (0.5f + 0.34f * hash01(k + 5400)), y0 = 0.f, bright = 1.f;
            bool back = false;
            if (sounding) {
                const float where = l.v[Eddy::kLiveGrains + 2 * k], info = 3.f * l.v[Eddy::kLiveGrains + 2 * k + 1];
                if (where == 0.f) continue;
                back = where < 0.f;
                const int cls = info >= 2.f ? 2 : (info >= 1.f ? 1 : 0);
                bright = sat(info - float(cls));
                a = turn + kTau * std::fabs(where) * 3.f + 1.1f * float(k);
                if (cls == 1) y0 = -34.f;
                if (cls == 2) y0 = 26.f;
            } else {
                a = turn + kTau * float(k) / float(still);
            }
            float x, y;
            ellipsePoint(r, a, &x, &y);
            addLeaf(c, x, y + y0, len * (0.35f + 0.65f * bright), a + 0.5f * kHalfTurn + (back ? kHalfTurn : 0.f));
            ++drawn;
        }
        if (drawn > 0) c.stroke(col, w);
    }

    // ---- which way it goes (GRAINS, white: reverse): arrows along the near rim ----
    if (grains && mainRow) {
        c.beginPath();
        const int arrows = 9;
        for (int k = 0; k < arrows; ++k) {
            const float a = kHalfTurn * (0.12f + 0.76f * float(k) / float(arrows - 1));
            float x, y;
            ellipsePoint(rim + 20.f, a, &x, &y);
            const bool back = float(k) + 0.5f < reverse * float(arrows);
            const float d = back ? 9.f : -9.f;
            c.moveTo(x - d, y - 8.f);
            c.lineTo(x + d * 0.4f, y);
            c.lineTo(x - d, y + 8.f);
        }
        c.stroke(hueColor(2), lineFor(in, 2, 0) * 0.8f);
        // The two rocks (orange: spread).
        const float apart = 60.f + 400.f * spread;
        c.beginPath();
        addRock(c, kCx - apart, 408.f, 38.f);
        addRock(c, kCx + apart, 408.f, 38.f);
        c.fill(mix(t.background, hueColor(3), 0.25f));
        c.stroke(hueColor(3), lineFor(in, 3, 0));
    }

    // ---- glitter (R2 green: tone) ----
    if (!grains) {
        const int n = int(26.f * tone + 0.5f);
        const Color col = tint(in, 1, 1, shade(t.neutral, 0.4f));
        c.beginPath();
        for (int k = 0; k < n; ++k) {
            const float x = 60.f + 900.f * hash01(k + 5500), y = kFar + 16.f + 290.f * hash01(k + 5520);
            const float r = 3.f + 6.f * hash01(k + 5540) * (0.6f + 0.4f * std::sin(3.f * turn + float(k)));
            c.moveTo(x - r, y);
            c.lineTo(x + r, y);
            c.moveTo(x, y - 0.7f * r);
            c.lineTo(x, y + 0.7f * r);
        }
        if (n > 0) c.stroke(col, in.altRow ? lineFor(in, 1, 1) * 0.6f : stroke::kHair);
    }

    // ---- the rock the eddy lies behind, and the frost star on it (R2 orange: freeze) ----
    {
        const float rx = kCx + rim + 96.f < 930.f ? kCx + rim + 96.f : 930.f;
        c.beginPath();
        addRock(c, rx, kCy - 40.f, 78.f);
        c.fill(mix(t.panel, t.body, 0.7f));
        c.stroke(shade(t.neutral, 0.5f), stroke::kHair * 1.6f);
        if (ice > 0.f) {
            // Ice over the pool: a pale sheet with its cracks.
            c.save();
            c.translate(kCx, kCy);
            c.scale(1.f, kSquash);
            c.beginPath();
            c.circle(0.f, 0.f, rim);
            c.fill(mix(t.background, t.neutral, 0.7f).alpha(0.22f * ice));
            c.restore();
            c.beginPath();
            for (int k = 0; k < 7; ++k) {
                float a = kTau * (float(k) + 0.6f * hash01(k + 5600)) / 7.f, r = rim * 0.12f, x, y;
                ellipsePoint(r, a, &x, &y);
                c.moveTo(x, y);
                for (int j = 0; j < 4; ++j) {
                    a += 0.5f * (hash01(k * 7 + j + 5620) - 0.5f);
                    r += rim * 0.2f;
                    ellipsePoint(r, a, &x, &y);
                    c.lineTo(x, y);
                }
            }
            c.stroke(!grains && in.altRow ? hueDim(3) : shade(t.neutral, 0.75f), stroke::kHair * 1.5f);
        }
        if (!grains && in.altRow) {
            const float s = freeze ? 34.f : 14.f, sx = rx, sy = kCy - 78.f;
            c.beginPath();
            for (int k = 0; k < 6; ++k) {
                const float a = kTau * float(k) / 6.f + 0.25f;
                const float ex = std::cos(a), ey = std::sin(a);
                c.moveTo(sx, sy);
                c.lineTo(sx + s * ex, sy + s * ey);
                for (int side = -1; side <= 1; side += 2) {
                    const float b = a + 0.7f * float(side);
                    c.moveTo(sx + 0.6f * s * ex, sy + 0.6f * s * ey);
                    c.lineTo(sx + 0.6f * s * ex + 0.3f * s * std::cos(b), sy + 0.6f * s * ey + 0.3f * s * std::sin(b));
                }
            }
            c.stroke(hueDim(3), lineFor(in, 3, 1));
        }
    }

    // ---- the paper boat (orange: mix) ----
    if (!grains) {
        const Color col = tint(in, 3, 0, shade(t.neutral, 0.55f));
        const float w = mainRow ? lineFor(in, 3, 0) : stroke::kLine;
        const float bx = lerp(118.f, kCx, mixv), by = lerp(168.f, kCy + 6.f, mixv);
        const float bob = (sounding ? 3.f * act : 0.f) * std::sin(4.f * turn);
        c.save();
        c.translate(bx, by + bob);
        c.beginPath();
        c.moveTo(-34.f, -10.f);
        c.lineTo(-20.f, 10.f);
        c.lineTo(20.f, 10.f);
        c.lineTo(34.f, -10.f);
        c.lineTo(12.f, -4.f);
        c.lineTo(0.f, -32.f);
        c.lineTo(-12.f, -4.f);
        c.closePath();
        c.fill(mix(t.background, col, 0.3f));
        c.stroke(col, w);
        c.restore();
    }

    // ---- the near bank ----
    c.beginPath();
    c.moveTo(0.f, kH);
    const int n = 96;
    for (int i = 0; i <= n; ++i) {
        const float u = float(i) / float(n);
        const float v = sounding ? scopeLerp(l, u) : 0.f;
        c.lineTo(kW * u, kNear + 6.f * std::sin(9.f * u) - 16.f * v);
    }
    c.lineTo(kW, kH);
    c.closePath();
    c.fill(mix(t.background, t.body, 0.55f));
    c.beginPath();
    for (int i = 0; i <= n; ++i) {
        const float u = float(i) / float(n);
        const float v = sounding ? scopeLerp(l, u) : 0.f;
        const float x = kW * u, y = kNear + 6.f * std::sin(9.f * u) - 16.f * v;
        if (i == 0) c.moveTo(x, y);
        else c.lineTo(x, y);
    }
    c.stroke(shade(t.neutral, 0.5f + 0.35f * act), stroke::kLine);

    if (grains && in.altRow) {
        // Pebbles (blue: clock): how many grains in a beat.
        static const int kPebbles[Eddy::kClocks] = {1, 1, 2, 2, 3, 4, 6, 8, 12};
        c.beginPath();
        for (int k = 0; k < kPebbles[clock]; ++k)
            c.circle(70.f + 22.f * float(k), kNear + 46.f, clock == 0 ? 15.f : 7.f);
        c.stroke(hueDim(0), lineFor(in, 0, 1));
        // The window's outline (white: shape).
        const float x0 = 410.f, w = 200.f, edge = 0.03f + 0.47f * shape;
        c.beginPath();
        c.moveTo(x0 - 16.f, kNear + 66.f);
        for (int i = 0; i <= 40; ++i) {
            const float u = float(i) / 40.f, near = u < 0.5f ? u : 1.f - u;
            c.lineTo(x0 + w * u, kNear + 66.f - 44.f * smoothstep01(near / edge));
        }
        c.lineTo(x0 + w + 16.f, kNear + 66.f);
        c.stroke(hueDim(2), lineFor(in, 2, 1));
        // Reeds (orange: gaps), some bent away.
        c.beginPath();
        for (int k = 0; k < 10; ++k) {
            const float x = 700.f + 28.f * float(k), y = kNear + 68.f;
            const bool gone = hash01(k + 5700) < gaps;
            c.moveTo(x, y);
            if (gone) c.quadTo(x + 2.f, y - 14.f, x + 18.f, y - 8.f);
            else c.lineTo(x, y - 48.f);
        }
        c.stroke(hueDim(3), lineFor(in, 3, 1));
    }

    c.restore();
}

}  // namespace nr
