// SPDX-License-Identifier: GPL-3.0-or-later
// nami.buoy, the LFO: a buoy riding a swell at night. The swell's profile is the LFO's own
// shape, laid out across the water and travelling past the buoy at the LFO's pace, and the buoy
// stands where the output is now: as the swell rolls under it, it rises and falls with the
// modulation.
//
//   blue    rate      the swell's line: a long, slow swell for a slow LFO, a short chop for a
//                     fast one
//   green   shape     the buoy's topmark: a ball for a sine, a diamond for a triangle, a cone up
//                     or down for a ramp up or down, a can for a square
//   white   phase     the moon: as full as the phase offset is far round the cycle
//   orange  fade      the sun on its track: the longer the fade, the further below it starts,
//                     and it climbs as the fade brings the LFO in
// R2 row:
//   blue    sync      stakes along the horizon, one a beat of the tempo the swell is locked to;
//                     free, a single stake lies flat on the far shore
//   green   trigger   a bell under the topmark: key trigger rings the cycle in from each note
//   white   polarity  the datum the swell rides about: through its middle when bipolar, along
//                     its troughs when unipolar
//   orange  smooth    an oil slick spread on the water, calming the swell's corners
// Live: the swell's phase is the LFO's (LiveState::v[1]), the sun's height its fade-in (v[2]),
// the swell's wavelength its rate (v[3]), and the buoy's height its output (v[0]).
#include <cmath>

#include "engines/mod/buoy.h"
#include "ui/scene.h"
#include "ui/scenes/mod_scene_util.h"

namespace nr {

namespace {

using namespace scenes;

const float kHorizon = 196.f;
const float kSwellY = 340.f;    // the swell's middle
const float kAmp = 86.f;        // its height, either way, at full swing
const float kSeabed = 512.f;

float hzOf(const SceneInput& in) {
    const LiveState& l = *in.live;
    if (l.v[Buoy::kLiveRate] > 0.f) return 20.f * l.v[Buoy::kLiveRate];
    return 0.02f * std::pow(1000.f, pv(in, Buoy::kRate));
}

// The topmark for a shape, centred on (0, 0) in the buoy's own frame, as one path.
void addTopmark(Canvas& c, int shape, float y) {
    switch (shape) {
    case Buoy::kTriangle:   // two cones, base to base
        c.moveTo(0.f, y - 15.f);
        c.lineTo(10.f, y);
        c.lineTo(0.f, y + 15.f);
        c.lineTo(-10.f, y);
        c.closePath();
        break;
    case Buoy::kRampUp:
        c.moveTo(0.f, y - 13.f);
        c.lineTo(11.f, y + 9.f);
        c.lineTo(-11.f, y + 9.f);
        c.closePath();
        break;
    case Buoy::kRampDown:
        c.moveTo(0.f, y + 11.f);
        c.lineTo(-11.f, y - 11.f);
        c.lineTo(11.f, y - 11.f);
        c.closePath();
        break;
    case Buoy::kSquare: c.rect(-9.f, y - 11.f, 18.f, 22.f); break;
    default: c.circle(0.f, y, 11.f); break;
    }
}

// The moon at (x, y), radius r, lit by `phase` (0 new, 0.5 full): waxing on the right, waning on
// the left. The lit part is one outline (a limb and the terminator).
void addMoonLight(Canvas& c, float x, float y, float r, float phase) {
    const bool waning = phase > 0.5f;
    const float k = std::cos(kTau * phase);   // 1 new, -1 full
    const float side = waning ? -1.f : 1.f;
    const int n = 14;
    for (int i = 0; i <= n; ++i) {   // the limb, top to bottom
        const float a = -0.5f * kPi + kPi * float(i) / float(n);
        const float px = x + side * r * std::cos(a), py = y + r * std::sin(a);
        if (i == 0) c.moveTo(px, py);
        else c.lineTo(px, py);
    }
    for (int i = n - 1; i > 0; --i) {   // the terminator, bottom to top
        const float a = -0.5f * kPi + kPi * float(i) / float(n);
        c.lineTo(x + side * k * r * std::cos(a), y + r * std::sin(a));
    }
    c.closePath();
}

}  // namespace

void drawBuoyScene(Canvas& c, const SceneInput& in) {
    const Theme& t = theme();
    const LiveState& l = *in.live;
    const bool mainRow = !in.altRow;
    const int shape = stepOf(pv(in, Buoy::kShape), 5);
    const float phaseOffset = pv(in, Buoy::kPhase), fadeTime = pv(in, Buoy::kFade);
    const int sync = stepOf(pv(in, Buoy::kSync), modsrc::kSyncSteps);
    const bool key = stepOf(pv(in, Buoy::kTrigger), 2) == 1;
    const bool uni = unipolarAt(in, Buoy::kPolarity);
    const float smooth = pv(in, Buoy::kSmooth);
    const float phaseNow = l.v[Buoy::kLivePhase];
    // Nothing published yet (a module that has not run): the fade is over.
    const bool running = l.v[Buoy::kLiveRate] > 0.f;
    const float fade = running ? sat(l.v[Buoy::kLiveFade]) : 1.f;
    const float out = running ? l.v[Buoy::kLiveOut] : 0.f;

    c.save();
    const float W = fitHeight(c, in.area);
    const float bx = W * 0.6f;
    // A slow LFO is a long swell, a fast one a short chop: about a box and a quarter a cycle at
    // 0.02 Hz down to a sixth of it at 20 Hz.
    const float rateT = sat(std::log(hzOf(in) / 0.02f) / std::log(1000.f));
    const float lambda = W * (1.25f - 1.08f * rateT);
    const float datumY = uni ? kSwellY + kAmp : kSwellY;
    auto yOf = [&](float v) { return uni ? kSwellY + kAmp - 2.f * kAmp * v : kSwellY - kAmp * v; };
    // The swell: what reaches the buoy later lies further to the right.
    auto waveAt = [&](float x) {
        const float p = fract(phaseNow + (x - bx) / lambda);
        float v = Buoy::smoothShapeAt(shape, p, smooth);
        if (uni) v = 0.5f * (v + 1.f);
        return v * fade;
    };

    // ---- sky ----
    c.beginPath();
    c.rect(0.f, 0.f, W, kHorizon);
    c.fillLinear(0.f, 0.f, 0.f, kHorizon, t.background, mix(t.background, t.body, 0.42f));
    c.beginPath();
    for (int i = 0; i < 16; ++i) addDot(c, W * hash01(i + 2000), 10.f + 150.f * hash01(i + 2040));
    c.stroke(shade(t.neutral, 0.3f), 2.4f);

    // ---- the moon (white: phase) ----
    {
        const float mx = W * 0.15f, my = 78.f, r = 25.f;
        const Color col = mainRow ? hueColor(2) : shade(t.neutral, 0.6f);
        c.fillCircle(mx, my, r, shade(t.neutral, 0.12f));
        if (phaseOffset > 0.004f && phaseOffset < 0.996f) {
            c.beginPath();
            addMoonLight(c, mx, my, r, phaseOffset);
            c.fill(mainRow ? mix(t.background, col, 0.85f) : shade(t.neutral, 0.45f));
        }
        c.strokeCircle(mx, my, r, col, mainRow ? lineFor(in, 2, 0) : stroke::kHair * 1.4f);
    }

    // ---- the sun on its track (orange: fade) ----
    {
        // The sun climbs an arc out of the sea as the fade brings the LFO in; the arc has a dot
        // for each second of fade, and with no fade it is simply up.
        const Color col = mainRow ? hueColor(3) : shade(t.neutral, 0.5f);
        const float topX = W * 0.88f, topY = 64.f;
        const float riseX = topX - 130.f, riseY = kHorizon + 8.f;
        auto arcAt = [&](float u, float* x, float* y) {
            *x = riseX + (topX - riseX) * u;
            *y = riseY + (topY - riseY) * std::sin(0.5f * kPi * u);
        };
        const int dots = int(fadeTime * 10.f + 0.5f);
        if (dots > 0) {
            c.beginPath();
            for (int k = 0; k <= dots; ++k) {
                float x, y;
                arcAt(float(k) / float(dots), &x, &y);
                addDot(c, x, y);
            }
            c.stroke(mainRow ? shade(col, 0.6f) : shade(t.neutral, 0.32f), 4.f);
        }
        float sx, sy;
        arcAt(dots > 0 ? fade : 1.f, &sx, &sy);
        glow(c, sx, sy, 6.f, 46.f, col.alpha(mainRow ? 0.22f : 0.1f));
        c.fillCircle(sx, sy, 17.f, col);
        c.beginPath();
        for (int k = 0; k < 8; ++k) {
            const float a = kTau * float(k) / 8.f + 0.2f;
            c.moveTo(sx + 23.f * std::cos(a), sy + 23.f * std::sin(a));
            c.lineTo(sx + (isTouched(in, 3, 0) ? 33.f : 29.f) * std::cos(a), sy + (isTouched(in, 3, 0) ? 33.f : 29.f) * std::sin(a));
        }
        c.stroke(col, lineFor(in, 3, 0) * 0.8f);
    }

    // ---- the horizon, and the tempo's stakes along it (R2 blue: sync) ----
    {
        c.beginPath();
        c.rect(0.f, kHorizon, W, kSeabed - kHorizon);
        c.fillLinear(0.f, kHorizon, 0.f, kSwellY - kAmp, mix(t.background, t.body, 0.3f), mix(t.background, t.body, 0.12f));
        c.line(0.f, kHorizon, W, kHorizon, shade(t.neutral, 0.3f), stroke::kHair);
        const Color col = tint(in, 0, 1, shade(t.neutral, 0.4f));
        const float w = in.altRow ? lineFor(in, 0, 1) + 1.f : stroke::kHair * 1.5f;
        c.beginPath();
        if (sync > 0) {
            // One stake a beat; a long length has too many to tell apart, so every so many.
            const float perCycle = float(modsrc::kSyncBeats[sync]);
            float gap = lambda / perCycle;
            int skip = 1;
            while (gap * float(skip) < 22.f) skip *= 2;
            gap *= float(skip);
            const float first = bx - gap * (fract((phaseNow * perCycle) / float(skip)) + std::floor(bx / gap) + 1.f);
            int drawn = 0;
            for (float x = first; x < W && drawn < 64; x += gap, ++drawn) {
                if (x < 0.f) continue;
                c.moveTo(x, kHorizon + 4.f);
                c.lineTo(x, kHorizon - 22.f);
            }
        } else {
            c.moveTo(W * 0.04f, kHorizon - 3.f);   // free: one stake lying on the far shore
            c.lineTo(W * 0.04f + 26.f, kHorizon - 6.f);
        }
        c.stroke(col, w);
    }

    // ---- the swell (blue: rate) ----
    const int n = 200;
    float sy[n + 1];
    for (int i = 0; i <= n; ++i) sy[i] = yOf(waveAt(W * float(i) / float(n)));
    c.beginPath();
    c.moveTo(0.f, kSeabed);
    for (int i = 0; i <= n; ++i) c.lineTo(W * float(i) / float(n), sy[i]);
    c.lineTo(W, kSeabed);
    c.closePath();
    c.fillLinear(0.f, kSwellY - kAmp, 0.f, kSeabed, mix(t.background, t.body, 0.5f), t.background);
    // The same line, settling, below: the body of the water.
    c.beginPath();
    for (int k = 0; k < 2; ++k) {
        for (int i = 0; i <= n; i += 2) {
            const float x = W * float(i) / float(n);
            const float y = kSwellY + kAmp + 34.f + 30.f * float(k) + (sy[i] - kSwellY) * (0.35f - 0.15f * float(k));
            if (i == 0) c.moveTo(x, y);
            else c.lineTo(x, y);
        }
    }
    c.stroke(mix(t.background, t.body, 0.9f), stroke::kHair);

    // ---- the datum (R2 white: polarity) ----
    drawDatum(c, in, 0.f, W, datumY);

    {
        c.beginPath();
        c.moveTo(0.f, sy[0]);
        for (int i = 1; i <= n; ++i) c.lineTo(W * float(i) / float(n), sy[i]);
        c.stroke(mainRow ? hueColor(0) : shade(t.neutral, 0.7f), mainRow ? lineFor(in, 0, 0) : stroke::kLine);
    }

    // ---- the slick (R2 orange: smooth) ----
    const float by = yOf(out);
    if (smooth > 0.005f) {
        const Color col = tint(in, 3, 1, shade(t.neutral, 0.38f));
        const float rx = 30.f + 170.f * smooth;
        c.beginPath();
        // Lying on the water either side of the buoy, just under the swell's line.
        const int m = 30;
        for (int i = 0; i <= m; ++i) {
            const float x = bx - rx + 2.f * rx * float(i) / float(m);
            const float y = yOf(waveAt(x)) + 9.f;
            if (i == 0) c.moveTo(x, y);
            else c.lineTo(x, y);
        }
        c.stroke(col, in.altRow ? lineFor(in, 3, 1) + 3.f : stroke::kLine + 2.f);
    }

    // ---- the buoy: its mooring, its body at the output, the bell, and the topmark ----
    {
        const float slope = (yOf(waveAt(bx + 10.f)) - yOf(waveAt(bx - 10.f))) / 20.f;
        const float lean = clamp(std::atan(slope) * 0.45f, -0.3f, 0.3f);
        // The mooring chain, slack to the seabed.
        c.beginPath();
        c.moveTo(bx, by + 8.f);
        c.quadTo(bx + 10.f, (by + kSeabed) * 0.5f + 40.f, bx - 60.f, kSeabed);
        c.stroke(shade(t.neutral, 0.22f), stroke::kHair * 1.4f);

        c.save();
        c.translate(bx, by);
        c.rotate(lean);
        c.scale(1.35f, 1.35f);
        // The body: a spar buoy, its waterline at the output.
        c.beginPath();
        c.moveTo(-17.f, 10.f);
        c.lineTo(-10.f, -46.f);
        c.lineTo(10.f, -46.f);
        c.lineTo(17.f, 10.f);
        c.closePath();
        c.fill(mix(t.background, t.neutral, 0.22f));
        c.stroke(t.neutral, stroke::kLine);
        // A band round its middle, and the mast.
        c.beginPath();
        c.moveTo(-13.5f, -18.f);
        c.lineTo(13.5f, -18.f);
        c.moveTo(0.f, -46.f);
        c.lineTo(0.f, -80.f);
        c.stroke(t.neutral, stroke::kLine);
        // The bell (R2 green: key trigger), hung from the mast: it swings with the swell.
        if (key) {
            const Color col = tint(in, 1, 1, shade(t.neutral, 0.55f));
            c.save();
            c.translate(0.f, -62.f);
            c.rotate(-lean * 1.6f);
            c.beginPath();
            c.moveTo(-5.f, 0.f);
            c.quadTo(-6.f, 10.f, -11.f, 16.f);
            c.lineTo(11.f, 16.f);
            c.quadTo(6.f, 10.f, 5.f, 0.f);
            c.closePath();
            c.fill(mix(t.background, col, 0.35f));
            c.stroke(col, in.altRow ? lineFor(in, 1, 1) * 0.6f : stroke::kHair * 1.4f);
            c.fillCircle(0.f, 19.f, 3.f, col);
            c.restore();
        }
        // The topmark (green: shape).
        const Color tm = mainRow ? hueColor(1) : shade(t.neutral, 0.6f);
        c.beginPath();
        addTopmark(c, shape, -94.f);
        c.fill(mainRow ? mix(t.background, tm, 0.5f) : shade(t.neutral, 0.25f));
        c.stroke(tm, mainRow ? lineFor(in, 1, 0) : stroke::kLine);
        c.restore();
        // A ring of disturbed water where it sits.
        c.beginPath();
        c.ellipse(bx, by + 9.f, 26.f, 4.f);
        c.stroke(shade(t.neutral, 0.4f), stroke::kHair);
    }

    c.restore();
}

}  // namespace nr
