// SPDX-License-Identifier: GPL-3.0-or-later
// nami.gull, the random source: a gull over a jetty. Its height is the output, and its flight
// over the last few seconds trails behind it: it hangs, then drops or climbs somewhere new at
// each step, gliding there or not.
//
//   blue    rate      the gull's wings: one beat a step, quick for a fast source
//   green   glide     its flight path: hard turns with no glide, long curves with a lot
//   white   chance    gusts in the sky: the more chance of a new value, the windier
//   orange  loop      the jetty's posts: one a step of the pattern, the step now lit; with no
//                     loop the jetty runs on out of sight
// R2 row:
//   blue    sync      the harbour clock: synced, its hand goes round once a step; free, it has
//                     no hand
//   green   trigger   a fishing boat below: with key trigger the gull follows its notes
//   white   polarity  the datum the flight is measured from: the middle of the sky when
//                     bipolar, the sea wall when unipolar
//   orange  seed      a signal flag on the jetty's end, its six stripes the seed's pattern
// Live: the height is the output (LiveState::v[0]), the flight path the scope, the wingbeat the
// step's progress (v[1]), and a chip floats where the glide is heading (v[2]).
#include <cmath>

#include "engines/mod/gull.h"
#include "ui/scene.h"
#include "ui/scenes/mod_scene_util.h"

namespace nr {

namespace {

using namespace scenes;

const float kHorizon = 392.f;
const float kTop = 66.f, kBottom = 338.f;   // the flight's ceiling and floor
const float kDeck = 432.f;                  // the jetty's deck

const int kLoopSteps[Gull::kLoopChoices] = {0, 2, 3, 4, 6, 8, 12, 16, 32};

struct State {
    Phase gusts;
    float lastFrac = 0.f;
    int step = 0;
};
State& state() {
    static State s;
    return s;
}

// A gull from the side, facing right, centred on (0, 0): the body, then the wings at `flap`
// (-1 down .. 1 up) as a separate path, so the wings can wear their own colour.
void addGullBody(Canvas& c) {
    c.moveTo(-20.f, 2.f);
    c.quadTo(-6.f, -6.f, 12.f, -4.f);
    c.quadTo(20.f, -4.f, 24.f, -1.f);   // the beak
    c.quadTo(16.f, 4.f, 6.f, 5.f);
    c.quadTo(-8.f, 7.f, -20.f, 2.f);
    c.closePath();
}
void addGullWings(Canvas& c, float flap) {
    const float tipY = -30.f * flap, elbowY = -12.f * flap - 4.f;
    c.moveTo(-6.f, -3.f);
    c.quadTo(-16.f, elbowY, -38.f, tipY);
    c.moveTo(4.f, -3.f);
    c.quadTo(14.f, elbowY - 2.f, 32.f, tipY - 4.f);
}

}  // namespace

void drawGullScene(Canvas& c, const SceneInput& in) {
    const Theme& t = theme();
    const LiveState& l = *in.live;
    State& st = state();
    const bool mainRow = !in.altRow;
    const float rate = pv(in, Gull::kRate), glide = pv(in, Gull::kGlide), chance = pv(in, Gull::kChance);
    const int loop = kLoopSteps[stepOf(pv(in, Gull::kLoop), Gull::kLoopChoices)];
    const int sync = stepOf(pv(in, Gull::kSync), modsrc::kSyncSteps);
    const bool key = stepOf(pv(in, Gull::kTrigger), 2) == 1;
    const bool uni = unipolarAt(in, Gull::kPolarity);
    const int seed = stepOf(pv(in, Gull::kSeed), Gull::kSeeds);
    const float frac = sat(l.v[Gull::kLiveStep]);
    const bool running = l.v[Gull::kLiveRate] > 0.f;

    // Steps are counted as the step's progress wraps, so the jetty's lamp moves on with them.
    if (running && frac + 0.02f < st.lastFrac) ++st.step;
    st.lastFrac = frac;
    const float hz = running ? 30.f * l.v[Gull::kLiveRate] : 0.05f * std::pow(600.f, rate);
    st.gusts.advance(in.dt, running ? 0.04f + 0.02f * std::fmin(hz, 8.f) : 0.f);

    auto yOf = [&](float v) {
        const float u = uni ? sat(v) : 0.5f * (clamp(v, -1.f, 1.f) + 1.f);
        return kBottom - (kBottom - kTop) * u;
    };

    c.save();
    const float W = fitHeight(c, in.area);
    const float gx = W * 0.64f;

    // ---- sky and sea ----
    c.beginPath();
    c.rect(0.f, 0.f, W, kHorizon);
    c.fillLinear(0.f, 0.f, 0.f, kHorizon, t.background, mix(t.background, t.body, 0.4f));
    c.beginPath();
    for (int i = 0; i < 12; ++i) addDot(c, W * hash01(i + 3000), 10.f + 120.f * hash01(i + 3040));
    c.stroke(shade(t.neutral, 0.28f), 2.4f);
    c.beginPath();
    c.rect(0.f, kHorizon, W, kModH - kHorizon);
    c.fillLinear(0.f, kHorizon, 0.f, kModH, mix(t.background, t.body, 0.34f), t.background);
    c.line(0.f, kHorizon, W, kHorizon, shade(t.neutral, 0.3f), stroke::kHair);

    // ---- gusts (white: chance) ----
    {
        const int gusts = int(chance * 7.f + 0.5f);
        const Color col = mainRow ? hueColor(2) : shade(t.neutral, 0.4f);
        if (gusts > 0) {
            c.beginPath();
            for (int k = 0; k < gusts; ++k) {
                const float y = 40.f + 250.f * hash01(k + 3100);
                const float len = 40.f + 50.f * hash01(k + 3120);
                float x = fract(hash01(k + 3140) - st.gusts.frac() * (0.6f + 0.6f * hash01(k + 3160))) * (W + 120.f) - 60.f;
                c.moveTo(x, y);
                c.quadTo(x + len * 0.5f, y - 7.f, x + len, y - 2.f);
                c.quadTo(x + len + 9.f, y + 1.f, x + len + 4.f, y + 7.f);
            }
            c.stroke(col, mainRow ? lineFor(in, 2, 0) * 0.7f : stroke::kHair * 1.4f);
        } else if (mainRow) {
            c.line(W * 0.2f, 120.f, W * 0.2f + 30.f, 120.f, shade(col, 0.5f), stroke::kHair, Cap::Butt);   // still air
        }
    }

    // ---- the datum (R2 white: polarity) ----
    drawDatum(c, in, 0.f, W, yOf(0.f));

    // ---- the flight path (green: glide): the output over the last 2.7 s ----
    {
        const float x0 = W * 0.03f;
        c.beginPath();
        bool any = false;
        for (int i = 0; i < kHistColumns; ++i) {
            const float x = histX(l, i, x0, gx - 30.f);
            if (x < x0) continue;
            const float y = yOf(histValue(l, i));
            if (!any) c.moveTo(x, y);
            else c.lineTo(x, y);
            any = true;
        }
        if (any) {
            c.lineTo(gx - 26.f, yOf(l.v[Gull::kLiveOut]));
            c.stroke(mainRow ? hueColor(1) : shade(t.neutral, 0.45f), mainRow ? lineFor(in, 1, 0) * (0.7f + 0.3f * glide) : stroke::kHair * 1.5f);
        }
    }

    // ---- where it is heading: a chip on the wind ----
    const float gy = yOf(running ? l.v[Gull::kLiveOut] : 0.f);
    if (running) {
        const float ty = yOf(l.v[Gull::kLiveTarget]);
        c.beginPath();
        addDot(c, gx + 58.f, ty);
        c.stroke(shade(t.neutral, 0.75f), 7.f);
        if (std::fabs(ty - gy) > 6.f) {
            c.beginPath();
            for (float u = 0.15f; u < 0.9f; u += 0.18f) addDot(c, gx + 58.f * u, gy + (ty - gy) * u);
            c.stroke(shade(t.neutral, 0.35f), 2.5f);
        }
    }

    // ---- the gull: body at the output, wings beating once a step (blue: rate) ----
    {
        // Nose up when climbing to its next value, down when dropping.
        const float target = running ? yOf(l.v[Gull::kLiveTarget]) : gy;
        const float pitch = clamp((target - gy) * 0.004f, -0.35f, 0.35f);
        const float flap = running ? std::sin(kTau * frac) : 0.35f;
        c.save();
        c.translate(gx, gy);
        c.rotate(pitch);
        c.scale(1.6f, 1.6f);
        c.beginPath();
        addGullWings(c, flap);
        c.stroke(mainRow ? hueColor(0) : shade(t.neutral, 0.7f), (mainRow ? lineFor(in, 0, 0) + 0.5f : stroke::kLine) / 1.4f);
        c.beginPath();
        addGullBody(c);
        c.fill(mix(t.background, t.neutral, 0.85f));
        c.stroke(t.neutral, stroke::kHair);
        c.fillCircle(15.f, -2.5f, 1.6f, t.background);
        c.restore();
    }

    // ---- the fishing boat (R2 green: key trigger) ----
    if (key) {
        const Color col = tint(in, 1, 1, shade(t.neutral, 0.5f));
        const float x = gx - 30.f, y = kHorizon + 18.f;
        c.beginPath();
        c.moveTo(x - 40.f, y - 8.f);
        c.lineTo(x + 44.f, y - 10.f);
        c.lineTo(x + 32.f, y + 6.f);
        c.lineTo(x - 32.f, y + 6.f);
        c.closePath();
        c.fill(t.background);
        c.stroke(col, in.altRow ? lineFor(in, 1, 1) * 0.7f : stroke::kHair * 1.5f);
        c.beginPath();
        c.moveTo(x - 6.f, y - 9.f);   // the wheelhouse and the mast
        c.lineTo(x - 6.f, y - 24.f);
        c.lineTo(x + 10.f, y - 24.f);
        c.lineTo(x + 10.f, y - 9.f);
        c.moveTo(x - 24.f, y - 9.f);
        c.lineTo(x - 24.f, y - 46.f);
        c.stroke(col, stroke::kHair * 1.5f);
    }

    // ---- the jetty (orange: loop) ----
    float endX = W;
    {
        const Color col = mainRow ? hueColor(3) : shade(t.neutral, 0.45f);
        const float w = mainRow ? lineFor(in, 3, 0) : stroke::kLine;
        const float x0 = W * 0.05f;
        endX = loop > 0 ? W * 0.93f : W + 10.f;
        // The deck.
        c.beginPath();
        c.rect(x0, kDeck - 8.f, endX - x0, 8.f);
        c.fill(mix(t.panel, t.body, 0.55f));
        c.line(x0, kDeck - 8.f, endX, kDeck - 8.f, shade(t.neutral, 0.4f), stroke::kHair * 1.4f, Cap::Butt);
        // The posts: one a step of the pattern; with no loop, every 40 units and off the edge.
        const int posts = loop > 0 ? loop : int((endX - x0) / 40.f) + 1;
        const float gap = loop > 0 ? (endX - x0) / float(posts > 1 ? posts - 1 : 1) : 40.f;
        c.beginPath();
        for (int k = 0; k < posts; ++k) {
            const float x = x0 + gap * float(k);
            c.moveTo(x, kDeck - 2.f);
            c.lineTo(x, kDeck + 50.f);
        }
        c.stroke(col, w);
        if (loop > 0) {
            // The step now, lit on its post.
            const int now = ((st.step % loop) + loop) % loop;
            const float x = x0 + gap * float(now);
            glow(c, x, kDeck - 20.f, 3.f, 26.f, col.alpha(0.4f));
            c.line(x, kDeck - 8.f, x, kDeck - 16.f, col, w, Cap::Butt);
            c.fillCircle(x, kDeck - 21.f, 7.f, col);
        }
    }

    // ---- the harbour clock (R2 blue: sync), on a pole at the jetty's foot ----
    {
        const Color col = tint(in, 0, 1, shade(t.neutral, 0.45f));
        const float cx = W * 0.05f + 4.f, cy = kDeck - 70.f, r = 15.f;
        c.line(cx, cy + r, cx, kDeck - 8.f, shade(t.neutral, 0.35f), stroke::kHair * 1.4f, Cap::Butt);
        c.fillCircle(cx, cy, r, t.background);
        c.strokeCircle(cx, cy, r, col, in.altRow ? lineFor(in, 0, 1) * 0.6f : stroke::kHair * 1.5f);
        if (sync > 0) {
            const float a = -0.5f * kPi + kTau * frac;
            c.beginPath();
            for (int k = 0; k < 4; ++k) {
                const float q = kTau * float(k) / 4.f;
                c.moveTo(cx + 0.7f * r * std::cos(q), cy + 0.7f * r * std::sin(q));
                c.lineTo(cx + 0.9f * r * std::cos(q), cy + 0.9f * r * std::sin(q));
            }
            c.moveTo(cx, cy);
            c.lineTo(cx + 0.8f * r * std::cos(a), cy + 0.8f * r * std::sin(a));
            c.stroke(col, stroke::kHair * 1.5f);
        }
    }

    // ---- the signal flag (R2 orange: seed), on the jetty's end ----
    if (endX < W) {
        const Color col = tint(in, 3, 1, shade(t.neutral, 0.45f));
        const float x = endX, top = kDeck - 96.f, fw = 36.f, sh = 6.f;
        c.line(x, kDeck - 8.f, x, top, shade(t.neutral, 0.4f), stroke::kHair * 1.5f, Cap::Butt);
        // Six stripes, lit where the seed has a bit: each seed flies its own flag.
        c.beginPath();
        for (int b = 0; b < 6; ++b)
            if ((seed >> b) & 1) c.rect(x - fw + 2.f, top + sh * float(b) + 1.5f, fw - 4.f, sh - 3.f);
        c.fill(col);
        c.strokeRect(x - fw, top, fw, sh * 6.f, col, stroke::kHair);
    }

    c.restore();
}

}  // namespace nr
