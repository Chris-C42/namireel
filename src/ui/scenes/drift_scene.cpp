// SPDX-License-Identifier: GPL-3.0-or-later
// nami.drift, page 0 (ENGINE): a log of driftwood afloat at sunset. Its silhouette is the
// sample's outline, so every sample washes up as a different piece of wood.
//
//   blue    sample    a buoy among the flotsam strung along the horizon: which piece this is
//                     (an empty slot leaves open water)
//   green   start     a lashing round the log where playing starts
//   white   length    a second lashing where it stops; the stretch between is the wood that
//                     plays, drawn lighter
//   orange  tone      the sun: high and bright for an open filter, setting for a dark one
// R2 row:
//   blue    tune      the current under the log: which way it runs and how hard
//   green   loop      a rope from the end lashing back to the start: one arrow for forward, two
//                     for back and forth, a loose end when off
//   white   reverse   a fish under the log, swimming the way the sample plays
//   orange  fade      the stretch's ends glow where they fade in and out
// Live: the outline (LiveState::scope), the played stretch (v[0], v[1]), and the play
// position (v[2]): a light runs along the log, the fish follows it, and rings spread on the
// water while it sounds.
#include <cmath>

#include "ui/scene.h"
#include "ui/scenes/scene_util.h"

namespace nr {

namespace {

using namespace scenes;

const float kW = 1024.f, kH = 512.f;
const float kHorizon = 196.f;
const float kLogY = 332.f;                 // the water at the log
const float kLogX0 = 112.f, kLogX1 = 912.f;
const float kAbove = 90.f, kBelow = 36.f;  // the log's height above and below the water at full outline
const float kSunX = 842.f;

// Drift's parameters and live values (engines/inst/drift.h).
const int kSample = 0, kStart = 1, kLength = 2, kTone = 3, kTune = 4, kLoop = 5, kReverse = 6, kFade = 7;
const int kLiveStart = 0, kLiveEnd = 1, kLivePlay = 2, kLiveLoaded = 4;
const int kSlots = 32;

struct State {
    Phase bob, rings;
};
State& state() {
    static State s;
    return s;
}

float logX(float u) { return kLogX0 + (kLogX1 - kLogX0) * u; }

// The outline at u, a little smoothed so it reads as wood rather than as a meter. The root
// end is sawn off square; the far end tapers to a point.
float girth(const LiveState& l, float u) {
    const float d = 1.f / 127.f;
    const float o = 0.25f * scopeLerp(l, u - d) + 0.5f * scopeLerp(l, u) + 0.25f * scopeLerp(l, u + d);
    const float tip = std::sqrt(sat((1.f - u) / 0.03f));
    return (0.12f + 0.88f * sat(o)) * tip;
}

void addLog(Canvas& c, const LiveState& l, float bob) {
    const int n = 64;
    for (int i = 0; i <= n; ++i) {
        const float u = float(i) / float(n);
        const float y = kLogY + bob - 5.f - kAbove * girth(l, u);
        if (i == 0) c.moveTo(logX(u), y);
        else c.lineTo(logX(u), y);
    }
    for (int i = n; i >= 0; --i) {
        const float u = float(i) / float(n);
        c.lineTo(logX(u), kLogY + bob + 5.f + kBelow * girth(l, u));
    }
    c.closePath();
}

// The sawn root end (rings of end grain) and a broken branch stub, added to an outline path.
void addEndAndStub(Canvas& c, const LiveState& l, float bob) {
    const float g0 = girth(l, 0.f);
    const float top = kLogY + bob - 5.f - kAbove * g0, bot = kLogY + bob + 5.f + kBelow * g0;
    const float cy = (top + bot) * 0.5f, ry = (bot - top) * 0.5f;
    c.ellipse(kLogX0, cy, ry * 0.24f, ry);
    c.ellipse(kLogX0, cy, ry * 0.12f, ry * 0.5f);
    const float us = 0.46f, xs = logX(us), ys = kLogY + bob - 5.f - kAbove * girth(l, us);
    c.moveTo(xs - 6.f, ys + 2.f);
    c.lineTo(xs + 10.f, ys - 18.f);
    c.lineTo(xs + 16.f, ys - 17.f);
    c.moveTo(xs + 3.f, ys - 9.f);
    c.lineTo(xs - 4.f, ys - 17.f);
}

// A lashing: three turns of rope round the log at u (never shorter than a hand's width, so it
// shows even at the thin end).
void addLashing(Canvas& c, const LiveState& l, float u, float bob) {
    const float x = logX(u), g = std::fmax(girth(l, u), 0.2f);
    const float top = kLogY + bob - 9.f - kAbove * g, bot = kLogY + bob + 9.f + kBelow * g;
    for (int k = -1; k <= 1; ++k) {
        const float dx = 7.f * float(k);
        c.moveTo(x + dx - 4.f, top);
        c.lineTo(x + dx + 4.f, bot);
    }
}

}  // namespace

void drawDriftScene(Canvas& c, const SceneInput& in) {
    const Theme& t = theme();
    const LiveState& l = *in.live;
    State& st = state();
    const int base = in.page * 8;
    const int slot = stepOf(pv(in, base + kSample), kSlots);
    const float start = pv(in, base + kStart), length = pv(in, base + kLength), tone = pv(in, base + kTone);
    const int tune = stepOf(pv(in, base + kTune), 49) - 24;
    const int loop = stepOf(pv(in, base + kLoop), 3);
    const bool reverse = stepOf(pv(in, base + kReverse), 2) == 1;
    const float fade = pv(in, base + kFade);
    const bool mainRow = !in.altRow;
    const bool loaded = l.v[kLiveLoaded] > 0.5f;
    const bool sounding = l.voices > 0 && l.level > 0.f;
    const float act = activity(l);

    // The played stretch: as the engine works it out when it has a sample, else from the knobs.
    float s0 = start, s1 = start + length * (1.f - start);
    if (loaded) {
        s0 = sat(l.v[kLiveStart]);
        s1 = sat(l.v[kLiveEnd]);
    }
    if (s1 < s0 + 0.004f) s1 = std::fmin(1.f, s0 + 0.004f);

    st.bob.advance(in.dt, sounding ? 0.5f : 0.f);
    st.rings.advance(in.dt, sounding ? 0.6f + 0.8f * act : 0.f);
    const float bob = sounding ? 2.5f * act * std::sin(st.bob.frac() * kTau) : 0.f;

    c.save();
    fitBox(c, in.area, kW, kH);

    // Sky, warm near the horizon, and the sea.
    c.beginPath();
    c.rect(0.f, 0.f, kW, kHorizon);
    c.fillLinear(0.f, 0.f, 0.f, kHorizon, t.background, mix(t.background, t.body, 0.4f));
    c.beginPath();
    c.rect(0.f, kHorizon, kW, kH - kHorizon);
    c.fillLinear(0.f, kHorizon, 0.f, kH, mix(t.background, t.body, 0.3f), t.background);
    // Far swell lines, behind everything afloat.
    c.beginPath();
    for (int k = 0; k < 3; ++k) {
        const float y = kHorizon + 26.f + 22.f * float(k) * (1.f + 0.4f * float(k));
        for (int j = 0; j < 4; ++j) {
            const float xa = 60.f + 240.f * float(j) + 120.f * hash01(k * 7 + j), xb = xa + 40.f + 50.f * float(k);
            if (xb > kSunX - 70.f && xa < kSunX + 70.f) continue;
            c.moveTo(xa, y);
            c.lineTo(xb, y);
        }
    }
    c.stroke(shade(t.neutral, 0.3f), stroke::kHair);

    // ---- the sun (orange: tone): a high sun is an open filter, a setting one a dark filter ----
    {
        const Color col = mainRow ? hueColor(3) : shade(t.neutral, 0.55f);
        const float sunY = lerp(kHorizon + 22.f, 64.f, tone);
        const bool touched = isTouched(in, 3, 0);
        c.save();
        c.clip(0.f, 0.f, kW, kHorizon);
        glow(c, kSunX, sunY, 20.f, 60.f + 100.f * tone + (touched ? 30.f : 0.f),
             col.alpha((mainRow ? 0.16f : 0.08f) + 0.18f * tone));
        c.fillCircle(kSunX, sunY, 30.f, col);
        if (touched) c.strokeCircle(kSunX, sunY, 38.f, col, stroke::kLine);
        c.restore();
        // Its path on the water: wider and longer the higher it stands.
        c.beginPath();
        const int rows = 7;
        for (int k = 0; k < rows; ++k) {
            const float u = float(k) / float(rows - 1);
            const float y = kHorizon + 8.f + (kLogY - kHorizon - 46.f) * u * (0.4f + 0.6f * u);
            const float half = (8.f + 50.f * tone) * (0.35f + 0.65f * u) * (0.6f + 0.4f * hash01(k + 7));
            const float off = 14.f * (hash01(k + 17) - 0.5f);
            c.moveTo(kSunX + off - half, y);
            c.lineTo(kSunX + off + half, y);
        }
        c.stroke(shade(col, mainRow ? 0.25f + 0.45f * tone : 0.3f), stroke::kLine);
    }

    // ---- flotsam on the horizon, and the buoy that picks a piece (blue: sample) ----
    const float fx0 = 120.f, fx1 = 640.f;
    const float bx = fx0 + (fx1 - fx0) * float(slot) / float(kSlots - 1);
    {
        // Odds and ends: a float, a plank, a bottle, in no order.
        c.beginPath();
        for (int i = 0; i < kSlots; ++i) {
            if (i == slot) continue;
            const float x = fx0 + (fx1 - fx0) * float(i) / float(kSlots - 1);
            const float y = kHorizon + 10.f + 3.f * hash01(i + 70);
            const int kind = int(hash01(i + 90) * 3.f);
            if (kind == 0) {
                addDot(c, x, y - 1.f);
            } else if (kind == 1) {
                c.moveTo(x - 5.f, y);
                c.lineTo(x + 5.f, y - 1.f);
            } else {
                c.moveTo(x, y);
                c.lineTo(x + 1.f, y - 7.f);
            }
        }
        c.stroke(shade(t.neutral, 0.45f), 3.5f);
        const Color col = mainRow ? hueColor(0) : shade(t.neutral, 0.6f);
        const float w = mainRow ? lineFor(in, 0, 0) : stroke::kLine;
        // The buoy: a float with a staff and a ring; hollow when the slot is empty.
        const float by = kHorizon + 8.f;
        c.beginPath();
        c.moveTo(bx - 9.f, by);
        c.lineTo(bx + 9.f, by);
        c.quadTo(bx + 7.f, by + 8.f, bx, by + 8.f);
        c.quadTo(bx - 7.f, by + 8.f, bx - 9.f, by);
        c.closePath();
        if (loaded) c.fill(col);
        c.stroke(col, w);
        c.beginPath();
        c.moveTo(bx, by);
        c.lineTo(bx, by - 26.f);
        c.stroke(col, w);
        c.strokeCircle(bx, by - 31.f, 5.f, col, w * 0.8f);
    }

    // ---- the log ----
    const float xs = logX(s0), xe = logX(s1);
    if (loaded) {
        c.beginPath();
        addLog(c, l, bob);
        c.fill(mix(t.background, t.body, 0.75f));
        // The stretch that plays, lighter.
        c.save();
        c.clip(xs, 0.f, xe - xs, kH);
        c.beginPath();
        addLog(c, l, bob);
        c.fill(mix(t.panel, t.neutral, 0.24f));
        c.restore();
        // Fades (R2 orange): each end of the stretch glows where it fades in or out.
        if (in.altRow && fade > 0.005f) {
            const float fw = (xe - xs) * 0.5f * fade;
            const Color col = hueDim(3);
            c.save();
            c.clip(xs, 0.f, fw, kH);
            c.beginPath();
            addLog(c, l, bob);
            c.fillLinear(xs, 0.f, xs + fw, 0.f, col, col.alpha(0.f));
            c.restore();
            c.save();
            c.clip(xe - fw, 0.f, fw, kH);
            c.beginPath();
            addLog(c, l, bob);
            c.fillLinear(xe, 0.f, xe - fw, 0.f, col, col.alpha(0.f));
            c.restore();
        }
        // The sawn face.
        {
            const float g0 = girth(l, 0.f);
            const float top = kLogY + bob - 5.f - kAbove * g0, bot = kLogY + bob + 5.f + kBelow * g0;
            c.beginPath();
            c.ellipse(kLogX0, (top + bot) * 0.5f, (bot - top) * 0.12f, (bot - top) * 0.5f);
            c.fill(mix(t.panel, t.neutral, s0 <= 0.01f ? 0.3f : 0.16f));
        }
        // Grain: the outline again, smaller, inside the wood, and two knots.
        c.beginPath();
        for (int g = 0; g < 2; ++g) {
            const float k = 0.35f + 0.3f * float(g);
            for (int i = 2; i <= 62; ++i) {
                const float u = float(i) / 64.f;
                const float y = kLogY + bob - 5.f - kAbove * girth(l, u) * k;
                if (i == 2) c.moveTo(logX(u), y);
                else c.lineTo(logX(u), y);
            }
        }
        for (int k = 0; k < 2; ++k) {
            const float u = 0.28f + 0.36f * float(k);
            c.ellipse(logX(u), kLogY + bob - 5.f - kAbove * girth(l, u) * 0.5f, 7.f, 3.f);
        }
        c.stroke(mix(t.body, t.neutral, 0.16f), stroke::kHair);
        // The outline, end grain, and stub: bright along the stretch, dim elsewhere.
        c.beginPath();
        addLog(c, l, bob);
        addEndAndStub(c, l, bob);
        c.stroke(shade(t.neutral, 0.45f), stroke::kLine);
        c.save();
        c.clip(xs - 2.f, 0.f, xe - xs + 4.f, kH);
        c.beginPath();
        addLog(c, l, bob);
        addEndAndStub(c, l, bob);
        c.stroke(t.neutral, stroke::kLine);
        c.restore();
    }

    // ---- the loop rope (R2 green: loop) ----
    {
        const Color col = tint(in, 1, 1, shade(t.neutral, 0.35f));
        const float w = in.altRow ? lineFor(in, 1, 1) : stroke::kHair * 1.6f;
        const float ys = kLogY + bob - 14.f - kAbove * (loaded ? girth(l, s0) : 0.1f);
        const float ye = kLogY + bob - 14.f - kAbove * (loaded ? girth(l, s1) : 0.1f);
        if (loop == 0) {
            // A loose end hanging from the start lashing.
            if (in.altRow) {
                c.beginPath();
                c.moveTo(xs, ys + 4.f);
                c.quadTo(xs - 26.f, ys - 6.f, xs - 30.f, ys + 26.f);
                c.stroke(col, w);
            }
        } else if (in.altRow || loop > 0) {
            const float lift = 40.f + 0.12f * (xe - xs);
            const float my = std::fmin(ys, ye) - lift;
            c.beginPath();
            c.moveTo(xe, ye);
            c.quadTo((xs + xe) * 0.5f, my, xs, ys);
            // Arrowheads: at the start for forward, at both ends for back and forth.
            const float ah = 13.f;
            c.moveTo(xs - ah * 0.7f, ys - ah * 1.2f);
            c.lineTo(xs, ys);
            c.lineTo(xs + ah * 1.2f, ys - ah * 0.6f);
            if (loop == 2) {
                c.moveTo(xe + ah * 0.7f, ye - ah * 1.2f);
                c.lineTo(xe, ye);
                c.lineTo(xe - ah * 1.2f, ye - ah * 0.6f);
            }
            c.stroke(col, w);
        }
    }

    // ---- the lashings: start (green), end (white) ----
    if (loaded) {
        c.beginPath();
        addLashing(c, l, s0, bob);
        c.stroke(mainRow ? hueColor(1) : shade(t.neutral, 0.6f), mainRow ? lineFor(in, 1, 0) : stroke::kLine);
        c.beginPath();
        addLashing(c, l, s1, bob);
        c.stroke(mainRow ? hueColor(2) : shade(t.neutral, 0.6f), mainRow ? lineFor(in, 2, 0) : stroke::kLine);
    } else {
        // Open water: two stakes mark where the stretch would be.
        c.line(xs, kLogY - 30.f, xs, kLogY + 10.f, mainRow ? hueColor(1) : shade(t.neutral, 0.6f),
               mainRow ? lineFor(in, 1, 0) : stroke::kLine);
        c.line(xe, kLogY - 30.f, xe, kLogY + 10.f, mainRow ? hueColor(2) : shade(t.neutral, 0.6f),
               mainRow ? lineFor(in, 2, 0) : stroke::kLine);
    }

    // ---- the play position ----
    const float play = sat(l.v[kLivePlay]);
    const bool playing = loaded && sounding && play > 0.f;
    const float px = logX(play);
    if (playing) {
        const float g = girth(l, play);
        glow(c, px, kLogY + bob - kAbove * g * 0.5f, 4.f, 40.f + 40.f * act, t.neutral.alpha(0.35f + 0.3f * act));
        c.line(px, kLogY + bob - 12.f - kAbove * g, px, kLogY + bob + 8.f + kBelow * g, t.neutral, stroke::kLine);
    }

    // ---- the water over the log's underside, and its surface ----
    c.beginPath();
    c.rect(0.f, kLogY + 2.f, kW, kH - kLogY - 2.f);
    c.fillLinear(0.f, kLogY, 0.f, kH, mix(t.background, t.body, 0.3f).alpha(0.72f), t.background.alpha(0.9f));
    {
        // Rings spread from the light while it sounds.
        if (playing) {
            const float ph = st.rings.frac();
            c.beginPath();
            for (int k = 0; k < 3; ++k) {
                const float r = 20.f + 60.f * (float(k) + ph) / 3.f * (0.5f + act);
                c.ellipse(px, kLogY + 2.f, r, r * 0.16f);
            }
            c.stroke(shade(t.neutral, 0.3f + 0.3f * act), stroke::kHair * 1.4f);
        }
        // Near swell lines.
        c.beginPath();
        for (int j = 0; j < 5; ++j) {
            const float y = 492.f + 10.f * float(j & 1);
            const float xa = 30.f + 200.f * float(j) + 60.f * hash01(j + 50), xb = xa + 110.f + 40.f * hash01(j + 55);
            c.moveTo(xa, y);
            c.lineTo(xb, y);
        }
        c.stroke(shade(t.neutral, 0.22f), stroke::kHair);
        c.beginPath();
        c.moveTo(0.f, kLogY);
        c.lineTo(kW, kLogY);
        c.stroke(shade(t.neutral, 0.55f), stroke::kHair * 1.4f);
    }

    // ---- the current (R2 blue: tune), in the water over everything sunk ----
    {
        const Color col = tint(in, 0, 1, shade(t.neutral, 0.3f));
        const float w = in.altRow ? lineFor(in, 0, 1) + 1.f : stroke::kHair * 1.4f;
        const float k = float(tune) / 24.f;            // -1 .. 1
        const float len = 8.f + 130.f * std::fabs(k);
        const float dir = k < 0.f ? -1.f : 1.f;
        const float head = 7.f + 5.f * std::fabs(k);
        c.beginPath();
        for (int i = 0; i < 6; ++i) {
            const float y = 424.f + 26.f * float(i % 3) + 4.f * hash01(i + 3);
            const float x = 130.f + 156.f * float(i) + 40.f * hash01(i + 11);
            if (tune == 0) {
                addDot(c, x, y);
                continue;
            }
            c.moveTo(x - dir * len * 0.5f, y);
            c.lineTo(x + dir * len * 0.5f, y);
            c.moveTo(x + dir * (len * 0.5f - head), y - head * 0.7f);
            c.lineTo(x + dir * len * 0.5f, y);
            c.lineTo(x + dir * (len * 0.5f - head), y + head * 0.7f);
        }
        c.stroke(col, tune == 0 ? w + 3.f : w);
    }

    // ---- the fish (R2 white: reverse) swims under the log the way it plays ----
    {
        const Color col = tint(in, 2, 1, shade(t.neutral, 0.32f));
        const float w = in.altRow ? lineFor(in, 2, 1) : stroke::kHair * 1.6f;
        const float x = playing ? px : (reverse ? xe : xs);
        const float y = kLogY + 62.f;
        const float d = reverse ? -1.f : 1.f;
        c.beginPath();
        c.moveTo(x + d * 22.f, y);
        c.quadTo(x + d * 6.f, y - 13.f, x - d * 14.f, y);
        c.quadTo(x + d * 6.f, y + 13.f, x + d * 22.f, y);
        c.moveTo(x - d * 14.f, y);
        c.lineTo(x - d * 28.f, y - 10.f);
        c.lineTo(x - d * 28.f, y + 10.f);
        c.closePath();
        c.stroke(col, w);
        c.fillCircle(x + d * 12.f, y - 3.f, 2.2f, col);
    }

    c.restore();
}

// Page 2 (SAMPLE, wave 6): the same log, seen for how it is played.
//   blue    loop from   a third lashing where the loop begins; the rope runs from the end back to it
//   green   release     the rope's end: knotted to that lashing (loop), or let go past the end (play out)
//   white   rate        the log's outline drawn in steps, coarser as the rate falls
//   orange  bits        bands across the log, fewer as the bits fall
void drawDriftSampleScene(Canvas& c, const SceneInput& in) {
    const Theme& t = theme();
    const LiveState& l = *in.live;
    State& st = state();
    const int base = in.page * 8;
    const float from = pv(in, base + 0), rate = pv(in, base + 2);
    const bool playOut = stepOf(pv(in, base + 1), 2) == 1;
    const int bitsStep = stepOf(pv(in, base + 3), 9);
    const bool reverse = stepOf(pv(in, kReverse), 2) == 1;   // page 0's values are in the array too
    const bool loaded = l.v[kLiveLoaded] > 0.5f;
    const bool sounding = l.voices > 0 && l.level > 0.f;
    const float act = activity(l);
    st.bob.advance(in.dt, sounding ? 0.5f : 0.f);
    const float bob = sounding ? 2.5f * act * std::sin(st.bob.frac() * kTau) : 0.f;

    float s0 = loaded ? sat(l.v[kLiveStart]) : 0.f, s1 = loaded ? sat(l.v[kLiveEnd]) : 1.f;
    if (s1 < s0 + 0.004f) s1 = std::fmin(1.f, s0 + 0.004f);
    // Where the loop begins (from the end, in reverse).
    const float lf = reverse ? s1 - from * (s1 - s0) : s0 + from * (s1 - s0);

    c.save();
    fitBox(c, in.area, kW, kH);
    c.beginPath();
    c.rect(0.f, 0.f, kW, kHorizon);
    c.fillLinear(0.f, 0.f, 0.f, kHorizon, t.background, mix(t.background, t.body, 0.4f));
    c.beginPath();
    c.rect(0.f, kHorizon, kW, kH - kHorizon);
    c.fillLinear(0.f, kHorizon, 0.f, kH, mix(t.background, t.body, 0.3f), t.background);

    const float xs = logX(s0), xe = logX(s1), xl = logX(lf);
    if (loaded) {
        c.beginPath();
        addLog(c, l, bob);
        c.fill(mix(t.background, t.body, 0.75f));
        // The loop, lighter.
        c.save();
        c.clip(std::fmin(xl, reverse ? xs : xe), 0.f, std::fabs((reverse ? xs : xe) - xl), kH);
        c.beginPath();
        addLog(c, l, bob);
        c.fill(mix(t.panel, t.neutral, 0.24f));
        c.restore();
        c.beginPath();
        addLog(c, l, bob);
        c.stroke(shade(t.neutral, 0.55f), stroke::kLine);
    }

    // Rate (white): the outline again, in steps.
    if (loaded && rate > 0.0005f) {
        const int steps = int(8.f + 88.f * (1.f - rate) * (1.f - rate));
        c.beginPath();
        for (int k = 0; k < steps; ++k) {
            const float u0 = float(k) / float(steps), u1 = float(k + 1) / float(steps);
            const float y = kLogY + bob - 5.f - kAbove * girth(l, (u0 + u1) * 0.5f);
            if (k == 0) c.moveTo(logX(u0), y);
            else c.lineTo(logX(u0), y);
            c.lineTo(logX(u1), y);
        }
        c.stroke(rowShowing(in, 0) ? hueColor(2) : shade(t.neutral, 0.5f), lineFor(in, 2, 0));
    }
    // Bits (orange): bands across the log, one a level.
    if (loaded && bitsStep > 0) {
        const int levels = 10 - bitsStep;
        c.beginPath();
        for (int k = 1; k <= levels; ++k) {
            const float y = kLogY + bob - 5.f - kAbove * float(k) / float(levels + 1);
            c.moveTo(kLogX0, y);
            c.lineTo(kLogX1, y);
        }
        c.stroke(rowShowing(in, 0) ? hueDim(3) : shade(t.neutral, 0.35f), stroke::kHair * 1.5f);
    }

    // The lashings: start and end in neutral, the loop's in blue.
    if (loaded) {
        c.beginPath();
        addLashing(c, l, s0, bob);
        addLashing(c, l, s1, bob);
        c.stroke(shade(t.neutral, 0.6f), stroke::kLine);
        c.beginPath();
        addLashing(c, l, lf, bob);
        c.stroke(hueColor(0), lineFor(in, 0, 0));
    }
    // The rope (green): from the end it loops back to the loop's lashing, knotted; playing out,
    // its end is let go past the end.
    {
        const float ya = kLogY + bob - 14.f - kAbove * (loaded ? girth(l, reverse ? s0 : s1) : 0.1f);
        const float yb = kLogY + bob - 14.f - kAbove * (loaded ? girth(l, lf) : 0.1f);
        const float xa = reverse ? xs : xe;
        const Color col = hueColor(1);
        const float w = lineFor(in, 1, 0);
        c.beginPath();
        c.moveTo(xa, ya);
        c.quadTo((xa + xl) * 0.5f, std::fmin(ya, yb) - 40.f - 0.1f * std::fabs(xa - xl), xl, yb);
        c.stroke(col, w);
        if (playOut) {
            const float d = reverse ? -1.f : 1.f;
            c.beginPath();
            c.moveTo(xa, ya);
            c.quadTo(xa + d * 30.f, ya - 10.f, xa + d * 40.f, ya + 26.f);
            c.stroke(col, w);
        } else {
            c.strokeCircle(xl, yb - 4.f, 6.f, col, w);
        }
    }
    // The play position.
    const float play = sat(l.v[kLivePlay]);
    if (loaded && sounding && play > 0.f) {
        const float px = logX(play);
        glow(c, px, kLogY + bob - kAbove * girth(l, play) * 0.5f, 4.f, 40.f + 40.f * act, t.neutral.alpha(0.35f + 0.3f * act));
    }
    c.beginPath();
    c.moveTo(0.f, kLogY);
    c.lineTo(kW, kLogY);
    c.stroke(shade(t.neutral, 0.55f), stroke::kHair * 1.4f);
    c.restore();
}

}  // namespace nr
