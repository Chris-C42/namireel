// SPDX-License-Identifier: GPL-3.0-or-later
// nami.tiller, the stick motion source: a small boat steered along a course between buoys. The
// course is the recorded gesture, once round the loop from left to right; the boat is where the
// loop is now, and it swings as the hand swung.
//
//   blue    length    the buoys along the foot: one a beat (at most 16; past that, one a bar)
//   green   smooth    the course itself: a cramped line for a raw gesture, a long easy one
//   white   start     a flag on the course where the loop begins
//   orange  steps     marker posts where the gesture is held; none when it runs free
// R2 row:
//   blue    axis      the compass: its needle up and down, across, or a ring for the reach
//   green   trigger   the bell on the first buoy: struck by a note with key and once
//   white   polarity  the datum: the middle of the channel, or its foot when unipolar
//   orange  way       chevrons on the course: the way the boat goes round it
// Live: the course is the source's own curve (LiveState::scope), the boat's place v[1] and
// height v[0]. With no gesture the water is still and the boat lies at its mooring. While the hand
// is steering (v[3]) the boat carries the record light.
#include <cmath>

#include "engines/mod/tiller.h"
#include "ui/scene.h"
#include "ui/scenes/mod_scene_util.h"

namespace nr {

namespace {

using namespace scenes;

const float kTop = 74.f, kBottom = 330.f;   // the channel
const float kBuoyY = 420.f;
const int kStepCounts[Tiller::kStepChoices] = {0, 2, 3, 4, 6, 8, 12, 16, 32};

struct State {
    float lean = 0.f, lastY = 0.f;
    Phase water;
};
State& state() {
    static State s;
    return s;
}

}  // namespace

void drawTillerScene(Canvas& c, const SceneInput& in) {
    const Theme& t = theme();
    const LiveState& l = *in.live;
    State& st = state();
    const bool mainRow = !in.altRow;
    const bool loaded = l.v[Tiller::kLiveLoaded] > 0.5f, hand = l.v[Tiller::kLiveHand] > 0.5f;
    const bool uni = unipolarAt(in, Tiller::kPolarity);
    const float start = pv(in, Tiller::kStart);
    const int steps = kStepCounts[stepOf(pv(in, Tiller::kSteps), Tiller::kStepChoices)];
    const int beats = int(Tiller::beatsOf(pv(in, Tiller::kLength)) + 0.5);
    const int axis = stepOf(pv(in, Tiller::kAxis), Tiller::kAxes);
    const int trigger = stepOf(pv(in, Tiller::kTrigger), Tiller::kTriggers);
    const int way = stepOf(pv(in, Tiller::kWay), Tiller::kWays);
    const float place = sat(l.v[Tiller::kLivePlace]);

    auto yOf = [&](float v) {
        const float u = uni ? sat(v) : 0.5f * (clamp(v, -1.f, 1.f) + 1.f);
        return kBottom - (kBottom - kTop) * u;
    };

    c.save();
    const float W = fitHeight(c, in.area);
    const float x0 = W * 0.07f, x1 = W * 0.93f;
    auto xOf = [&](float u) { return x0 + (x1 - x0) * u; };

    // ---- the water, from above ----
    c.beginPath();
    c.rect(0.f, 0.f, W, kModH);
    c.fillLinear(0.f, 0.f, 0.f, kModH, mix(t.background, t.body, 0.12f), mix(t.background, t.body, 0.42f));
    st.water.advance(in.dt, loaded ? 0.05f : 0.f);
    c.beginPath();
    for (int i = 0; i < 14; ++i) {
        const float x = fract(hash01(i + 5200) - st.water.frac()) * (W + 60.f) - 30.f, y = 40.f + 430.f * hash01(i + 5240);
        c.moveTo(x, y);
        c.lineTo(x + 14.f + 18.f * hash01(i + 5280), y);
    }
    c.stroke(shade(t.neutral, 0.24f), stroke::kHair);

    // ---- the datum (R2 white: polarity) ----
    drawDatum(c, in, 0.f, W, yOf(0.f));

    // ---- the marker posts (orange: steps) ----
    if (steps > 0) {
        c.beginPath();
        for (int k = 0; k < steps; ++k) {
            const float u = (float(k) + 0.5f) / float(steps), y = yOf(scopeLerp(l, u));
            c.moveTo(xOf(u), y + 5.f);
            c.lineTo(xOf(u), kBottom + 26.f);
        }
        c.stroke(mainRow ? hueColor(3) : shade(t.neutral, 0.35f), mainRow ? lineFor(in, 3, 0) * 0.7f : stroke::kHair, Cap::Butt);
    } else if (mainRow) {
        // Runs free: a single post, lying down.
        c.line(x1 - 34.f, kBottom + 26.f, x1, kBottom + 26.f, shade(hueColor(3), 0.6f), stroke::kLine);
    }

    // ---- the course (green: smooth) ----
    {
        c.beginPath();
        if (steps > 0) {
            for (int k = 0; k < steps; ++k) {
                const float y = yOf(scopeLerp(l, (float(k) + 0.5f) / float(steps)));
                c.moveTo(xOf(float(k) / float(steps)) + 2.f, y);
                c.lineTo(xOf(float(k + 1) / float(steps)) - 2.f, y);
            }
        } else {
            for (int i = 0; i < 128; ++i) {
                const float x = xOf((float(i) + 0.5f) / 128.f), y = yOf(l.scope[i]);
                if (i == 0) c.moveTo(x, y);
                else c.lineTo(x, y);
            }
        }
        c.stroke(mainRow ? hueColor(1) : shade(t.neutral, 0.5f), mainRow ? lineFor(in, 1, 0) : stroke::kLine);
    }

    // ---- the way round (R2 orange) ----
    if (in.altRow) {
        c.beginPath();
        for (int k = 0; k < 5; ++k) {
            const float u = 0.1f + 0.2f * float(k), x = xOf(u), y = yOf(scopeLerp(l, u)) - 26.f;
            const bool right = way == 0 || (way == 2 && (k & 1) == 0);
            const float d = right ? 7.f : -7.f;
            c.moveTo(x - d, y - 8.f);
            c.lineTo(x + d, y);
            c.lineTo(x - d, y + 8.f);
        }
        c.stroke(tint(in, 3, 1, t.neutral), lineFor(in, 3, 1) * 0.8f);
    }

    // ---- the flag (white: start) ----
    {
        const Color col = mainRow ? hueColor(2) : shade(t.neutral, 0.45f);
        const float x = xOf(start), y = yOf(scopeLerp(l, start));
        c.beginPath();
        c.moveTo(x, y);
        c.lineTo(x, y - 52.f);
        c.stroke(col, mainRow ? lineFor(in, 2, 0) * 0.8f : stroke::kHair * 1.5f);
        c.beginPath();
        c.moveTo(x, y - 52.f);
        c.lineTo(x + 26.f, y - 43.f);
        c.lineTo(x, y - 34.f);
        c.closePath();
        c.fill(col);
    }

    // ---- the buoys (blue: length), and the bell on the first (R2 green: trigger) ----
    {
        const int buoys = beats <= 16 ? beats : beats / 4;
        const Color col = mainRow ? hueColor(0) : shade(t.neutral, 0.45f);
        const float r = buoys > 8 ? 7.f : 10.f;
        c.beginPath();
        for (int k = 0; k < buoys; ++k) {
            const float x = xOf((float(k) + 0.5f) / float(buoys));
            c.moveTo(x - r, kBuoyY);
            c.lineTo(x - r * 0.4f, kBuoyY - 2.2f * r);
            c.lineTo(x + r * 0.4f, kBuoyY - 2.2f * r);
            c.lineTo(x + r, kBuoyY);
            c.closePath();
        }
        c.stroke(col, (mainRow ? lineFor(in, 0, 0) : stroke::kLine) * 0.7f);
        if (loaded) {
            const int now = int(place * float(buoys)) % buoys;
            const float x = xOf((float(now) + 0.5f) / float(buoys));
            glow(c, x, kBuoyY - 2.6f * r, 2.f, 22.f, col.alpha(0.5f));
            c.fillCircle(x, kBuoyY - 2.7f * r, 4.f, col);
        }
        if (trigger > 0) {
            const Color b = tint(in, 1, 1, shade(t.neutral, 0.6f));
            const float x = x0 - 22.f, y = kBuoyY - 34.f;
            c.beginPath();
            c.moveTo(x - 11.f, y + 14.f);
            c.quadTo(x - 8.f, y - 12.f, x, y - 12.f);
            c.quadTo(x + 8.f, y - 12.f, x + 11.f, y + 14.f);
            c.closePath();
            c.stroke(b, in.altRow ? lineFor(in, 1, 1) * 0.7f : stroke::kHair * 1.5f);
            c.fillCircle(x, y + 19.f, 3.5f, b);
            if (trigger == 2) c.line(x - 14.f, y + 30.f, x + 14.f, y + 30.f, b, stroke::kLine);   // rung once
        }
    }

    // ---- the compass (R2 blue: axis) ----
    {
        const Color col = tint(in, 0, 1, shade(t.neutral, 0.45f));
        const float cx = W - 46.f, cy = kModH - 46.f, r = 22.f, w = in.altRow ? lineFor(in, 0, 1) * 0.7f : stroke::kHair * 1.5f;
        c.strokeCircle(cx, cy, r + 6.f, shade(t.neutral, 0.35f), stroke::kHair);
        if (axis == 2) {
            c.strokeCircle(cx, cy, r * 0.62f, col, w);
            c.fillCircle(cx, cy, 3.f, col);
        } else {
            const float dx = axis == 1 ? r : 0.f, dy = axis == 1 ? 0.f : r;
            const float px = axis == 1 ? 0.f : 6.f, py = axis == 1 ? 6.f : 0.f;
            c.beginPath();
            c.moveTo(cx - dx, cy - dy);
            c.lineTo(cx + px, cy + py);
            c.lineTo(cx + dx, cy + dy);
            c.lineTo(cx - px, cy - py);
            c.closePath();
            c.stroke(col, w);
        }
    }

    // ---- the boat, seen from above, its tiller over ----
    {
        const float out = l.v[Tiller::kLiveOut];
        const float x = loaded || hand ? xOf(place) : x0 + 20.f;
        const float y = yOf(loaded || hand ? out : 0.f);
        // It leans the way it is being steered.
        const float slope = clamp((y - st.lastY) * 0.12f, -0.9f, 0.9f);
        st.lastY = y;
        st.lean += (slope - st.lean) * sat(in.dt * 9.f);
        c.save();
        c.translate(x, y);
        c.scale(way == 1 ? -1.f : 1.f, 1.f);
        c.rotate(st.lean);
        // The hull, bow to the right.
        c.beginPath();
        c.moveTo(-24.f, -9.f);
        c.quadTo(4.f, -15.f, 30.f, 0.f);
        c.quadTo(4.f, 15.f, -24.f, 9.f);
        c.closePath();
        c.fill(mix(t.background, t.neutral, 0.16f));
        c.stroke(t.neutral, stroke::kLine);
        c.line(-6.f, -11.f, -6.f, 11.f, shade(t.neutral, 0.6f), stroke::kHair);
        // The tiller arm: over by as much as the stick was pushed.
        c.save();
        c.translate(-24.f, 0.f);
        c.rotate(-0.7f * clamp(out, -1.f, 1.f));
        c.line(-12.f, 0.f, 16.f, 0.f, t.neutral, stroke::kBold);
        c.restore();
        if (hand) c.fillCircle(8.f, 0.f, 5.f, t.record);
        c.restore();
        if (!loaded && !hand) {
            // Moored: nothing has been recorded.
            c.beginPath();
            c.moveTo(x - 24.f, y);
            c.quadTo(x - 34.f, y + 40.f, x - 20.f, kBottom + 26.f);
            c.stroke(shade(t.neutral, 0.5f), stroke::kHair);
        }
    }

    c.restore();
}

}  // namespace nr
