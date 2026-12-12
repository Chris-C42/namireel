// SPDX-License-Identifier: GPL-3.0-or-later
// nami.swell, page 0: a long swell running in to a harbour. The swell is the LFO: it rolls by
// at the LFO's rate, and two buoys ride it, one for each side of the stereo picture, so the
// left and right modulation are where the buoys are on the wave.
//
//   blue    rate      the swell: long and slow, or short and quick
//   green   depth     the buoys: how high they ride (the swell's height)
//   white   colour    whitecaps on the crests: none for a clean sound, breaking for a resonant one
//   orange  mix       a rowing boat: moored in the calm of the harbour it hears the dry sound,
//                     rowed out onto the swell it hears the effect
// R2 row:
//   blue    kind      the swells behind: one for chorus, three for ensemble, a doubled one for
//                     phaser, a close, sharp one for flanger
//   green   spread    how far apart the buoys ride: together, or half a wave apart
//   white   sync      marker posts: none when free, one, two, or four to a wave for 1, 2, 4 bars
//   orange  stages    the boat's oars, more of them for more stages, and a longer boat
// Live: the swell's travel is the LFO phase (LiveState::v[0]); the buoys stand at the left and
// right modulation (v[2], v[3]); the chop in the foreground is the recent output (scope).
#include <cmath>

#include "ui/scene.h"
#include "ui/scenes/scene_util.h"

namespace nr {

namespace {

using namespace scenes;

const float kW = 1024.f, kH = 512.f;
const float kHorizon = 150.f;
const float kSwellY = 318.f;         // the swell's middle
const float kQuay = 74.f;            // the harbour wall's face
const float kBuoyL = 430.f;          // where the left buoy rides

// Swell's parameters and live values (engines/fx/swell.h).
const int kRate = 0, kDepth = 1, kColour = 2, kMix = 3, kKind = 4, kSpread = 5, kSync = 6, kStages = 7;
const int kLivePhase = 0, kLiveKind = 4;

struct State {
    Phase oars;
};
State& state() {
    static State s;
    return s;
}

struct Swell {
    float phase, lambda, amp;
    // How much of the swell reaches x: none inside the harbour, all of it out at sea.
    static float reach(float x) { return smoothstep01((x - kQuay - 40.f) / 260.f); }
    float y(float x, float extraPhase = 0.f, float ratio = 1.f) const {
        return kSwellY - amp * reach(x) * std::sin(kTau * (phase * ratio + extraPhase + (x - kBuoyL) / lambda * ratio));
    }
    float slope(float x) const { return (y(x + 6.f) - y(x - 6.f)) / 12.f; }
};

// A spar buoy with a ball topmark, standing on the water at (x, y), leaning with the slope.
void drawBuoy(Canvas& c, float x, float y, float lean, Color col, float width) {
    const Theme& t = theme();
    c.save();
    c.translate(x, y);
    c.rotate(lean);
    c.beginPath();
    c.moveTo(-11.f, 4.f);
    c.lineTo(-7.f, -38.f);
    c.lineTo(7.f, -38.f);
    c.lineTo(11.f, 4.f);
    c.closePath();
    c.fill(mix(t.background, col, 0.35f));
    c.stroke(col, width);
    c.beginPath();
    c.moveTo(0.f, -38.f);
    c.lineTo(0.f, -50.f);
    c.stroke(col, width);
    c.fillCircle(0.f, -56.f, 6.f, col);
    c.restore();
}

// A rowing gig side on, bow right, `oars` a side, length by `len`.
void drawGig(Canvas& c, float x, float y, float lean, float len, int oars, float stroke01, Color col, float width) {
    const Theme& t = theme();
    c.save();
    c.translate(x, y);
    c.rotate(lean);
    const float h = len * 0.5f;
    // Oars first, so the hull hides their middles: handles above the gunwale, blades in the
    // water below the keel, swinging with the stroke.
    c.beginPath();
    for (int k = 0; k < oars; ++k) {
        const float ox = -h + 16.f + (2.f * h - 32.f) * (oars > 1 ? float(k) / float(oars - 1) : 0.5f);
        const float sw = 9.f * stroke01;
        c.moveTo(ox + 6.f + sw * 0.4f, -20.f);
        c.lineTo(ox - 14.f - sw, 20.f);
    }
    c.stroke(col, width * 0.8f);
    c.beginPath();
    c.moveTo(-h, -9.f);
    c.lineTo(h + 6.f, -12.f);
    c.quadTo(h - 2.f, 4.f, h - 14.f, 6.f);
    c.lineTo(-h + 10.f, 6.f);
    c.quadTo(-h - 2.f, 2.f, -h, -9.f);
    c.closePath();
    c.fill(t.background);
    c.stroke(col, width);
    // A rower at each oar.
    c.beginPath();
    for (int k = 0; k < oars; ++k) {
        const float ox = -h + 16.f + (2.f * h - 32.f) * (oars > 1 ? float(k) / float(oars - 1) : 0.5f);
        addDot(c, ox + 9.f + 2.f * stroke01, -20.f);
    }
    c.stroke(col, 8.f);
    c.restore();
}

}  // namespace

void drawSwellScene(Canvas& c, const SceneInput& in) {
    const Theme& t = theme();
    const LiveState& l = *in.live;
    State& st = state();
    const int base = in.page * 8;
    const float rate = pv(in, base + kRate), depth = pv(in, base + kDepth), colour = pv(in, base + kColour);
    const float mixv = pv(in, base + kMix);
    const int kindStep = stepOf(pv(in, base + kKind), 4);
    const float spread = pv(in, base + kSpread);
    const int sync = stepOf(pv(in, base + kSync), 4);
    const float stages = pv(in, base + kStages);
    const bool mainRow = !in.altRow;
    const float act = activity(l);
    const bool sounding = l.level > 0.f;
    const float kind = sounding ? clamp(l.v[kLiveKind] * 3.f, 0.f, 3.f) : float(kindStep);

    st.oars.advance(in.dt, sounding ? 0.6f : 0.f);

    Swell sw;
    sw.phase = fract(l.v[kLivePhase]);
    sw.lambda = 920.f * std::pow(110.f / 920.f, rate);
    // Short waves cannot stand as tall as long ones: the height is held under 0.4 of a wave.
    sw.amp = std::fmin(6.f + 62.f * depth, 6.f + 0.4f * sw.lambda * depth);

    c.save();
    fitBox(c, in.area, kW, kH);

    // Sky and sea.
    c.beginPath();
    c.rect(0.f, 0.f, kW, kHorizon);
    c.fillLinear(0.f, 0.f, 0.f, kHorizon, t.background, mix(t.background, t.body, 0.4f));
    c.beginPath();
    c.rect(0.f, kHorizon, kW, kH - kHorizon);
    c.fillLinear(0.f, kHorizon, 0.f, kSwellY, mix(t.background, t.body, 0.3f), mix(t.background, t.body, 0.12f));
    c.beginPath();
    for (int i = 0; i < 14; ++i) addDot(c, 20.f + 980.f * hash01(i + 1000), 12.f + 110.f * hash01(i + 1020));
    c.stroke(shade(t.neutral, 0.3f), 2.4f);
    // The horizon and far swell lines.
    c.beginPath();
    c.moveTo(0.f, kHorizon);
    c.lineTo(kW, kHorizon);
    for (int k = 0; k < 3; ++k) {
        const float y = kHorizon + 16.f + 20.f * float(k) * (1.f + 0.3f * float(k));
        for (int j = 0; j < 5; ++j) {
            const float xa = 140.f + 180.f * float(j) + 60.f * hash01(k * 5 + j + 1040);
            c.moveTo(xa, y);
            c.lineTo(xa + 40.f + 24.f * float(k), y);
        }
    }
    c.stroke(shade(t.neutral, 0.26f), stroke::kHair);

    // ---- the swells behind (R2 blue: kind) ----
    {
        const Color col = tint(in, 0, 1, mix(t.background, t.body, 0.9f));
        const float w = in.altRow ? lineFor(in, 0, 1) : stroke::kHair * 1.4f;
        float wk[4] = {0.f, 0.f, 0.f, 0.f};
        int k0 = int(kind);
        if (k0 > 2) k0 = 2;
        wk[k0] = 1.f - (kind - float(k0));
        wk[k0 + 1] = kind - float(k0);
        // Each kind's back lines: (rise above the swell, phase offset, frequency ratio, sharpness).
        const int n = 48;
        auto line = [&](float rise, float off, float ratio) {
            for (int i = 0; i <= n; ++i) {
                const float x = kW * float(i) / float(n);
                const float y = sw.y(x, off, ratio) * 0.7f + (kSwellY - rise) * 0.3f - rise * 0.7f;
                if (i == 0) c.moveTo(x, y);
                else c.lineTo(x, y);
            }
        };
        c.beginPath();
        if (wk[0] > 0.3f) line(30.f, 0.12f, 1.f);                    // chorus: one, a little behind
        if (wk[1] > 0.3f) {                                           // ensemble: three voices
            line(26.f, 1.f / 3.f, 1.f);
            line(48.f, 2.f / 3.f, 1.f);
        }
        if (wk[2] > 0.3f) line(34.f, 0.f, 2.f);                      // phaser: a doubled swell
        if (wk[3] > 0.3f) line(16.f, 0.04f, 1.f);                    // flanger: close behind
        c.stroke(col, w);
    }

    // ---- the marker posts (R2 white: sync): one, two, or four to a wave ----
    if (sync > 0) {
        const Color col = tint(in, 2, 1, shade(t.neutral, 0.35f));
        const float w = in.altRow ? lineFor(in, 2, 1) : stroke::kHair * 1.6f;
        static const int kPer[4] = {0, 1, 2, 4};
        const float gap = sw.lambda / float(kPer[sync]);
        c.beginPath();
        int drawn = 0;
        for (float x = kBuoyL - gap * std::floor((kBuoyL - kQuay - 120.f) / gap); x < kW - 10.f && drawn < 24; x += gap) {
            if (std::fabs(x - kBuoyL) < 14.f) continue;
            c.moveTo(x, kSwellY - 92.f);
            c.lineTo(x, kSwellY + 60.f);
            ++drawn;
        }
        c.stroke(col, w);
    } else if (in.altRow) {
        // Free: one post lying down on the quay, unused.
        c.line(kQuay - 60.f, kSwellY - 24.f, kQuay - 14.f, kSwellY - 30.f, hueDim(2), lineFor(in, 2, 1));
    }

    // ---- the sea body and the swell (blue: rate) ----
    const int n = 160;
    float sy[n + 1];
    for (int i = 0; i <= n; ++i) sy[i] = sw.y(kW * float(i) / float(n));
    c.beginPath();
    c.moveTo(0.f, kH);
    for (int i = 0; i <= n; ++i) c.lineTo(kW * float(i) / float(n), sy[i]);
    c.lineTo(kW, kH);
    c.closePath();
    c.fillLinear(0.f, kSwellY - sw.amp, 0.f, kH, mix(t.background, t.body, 0.5f), t.background);
    // The same line again below, settling, for the body of the wave.
    c.beginPath();
    for (int k = 0; k < 2; ++k) {
        for (int i = 0; i <= n; i += 2) {
            const float x = kW * float(i) / float(n);
            const float y = kSwellY + 30.f + 32.f * float(k) + (sy[i] - kSwellY) * (0.5f - 0.25f * float(k));
            if (i == 0) c.moveTo(x, y);
            else c.lineTo(x, y);
        }
    }
    c.stroke(mix(t.background, t.body, 0.9f), stroke::kHair);
    {
        const Color col = mainRow ? hueColor(0) : shade(t.neutral, 0.7f);
        c.beginPath();
        for (int i = 0; i <= n; ++i) {
            if (i == 0) c.moveTo(0.f, sy[0]);
            else c.lineTo(kW * float(i) / float(n), sy[i]);
        }
        c.stroke(col, mainRow ? lineFor(in, 0, 0) : stroke::kLine);
    }

    // ---- whitecaps (white: colour) on every crest out at sea ----
    {
        const Color col = mainRow ? hueColor(2) : shade(t.neutral, 0.55f);
        const float w = mainRow ? lineFor(in, 2, 0) : stroke::kHair * 1.6f;
        const float s = 4.f + 22.f * colour;
        c.beginPath();
        bool any = false;
        // Crests are where the swell is highest: sin(...) = 1.
        const float first = kBuoyL + sw.lambda * (0.25f - sw.phase) - sw.lambda * std::ceil((kBuoyL) / sw.lambda + 1.f);
        for (float x = first; x < kW + s; x += sw.lambda) {
            if (Swell::reach(x) < 0.3f || x < -s) continue;
            const float y = sw.y(x);
            const float r = Swell::reach(x);
            // A curl breaking forward (to the left, the way the swell runs).
            c.moveTo(x + s * 1.2f * r, y + s * 0.15f);
            c.quadTo(x + s * 0.2f, y - s * 0.55f * r, x - s * 0.6f * r, y - s * 0.2f * r);
            c.quadTo(x - s * 0.9f * r, y + s * 0.15f * r, x - s * 0.55f * r, y + s * 0.3f * r);
            if (colour > 0.4f) {
                // Spray flung off the top.
                addDot(c, x - s * 1.1f * r, y - s * 0.55f * r);
                addDot(c, x - s * 0.5f * r, y - s * 0.9f * r);
            }
            any = true;
        }
        if (any) c.stroke(col, w);
    }

    // ---- the harbour wall ----
    {
        c.beginPath();
        c.rect(0.f, kSwellY - 40.f, kQuay, kH - kSwellY + 40.f);
        c.fill(mix(t.panel, t.body, 0.6f));
        c.beginPath();
        c.moveTo(kQuay, kSwellY - 40.f);
        c.lineTo(kQuay, kH);
        c.moveTo(0.f, kSwellY - 40.f);
        c.lineTo(kQuay, kSwellY - 40.f);
        for (float y = kSwellY - 14.f; y < kH; y += 26.f) {
            c.moveTo(4.f, y);
            c.lineTo(kQuay - 4.f, y);
        }
        // A bollard on top.
        c.moveTo(kQuay - 26.f, kSwellY - 40.f);
        c.lineTo(kQuay - 26.f, kSwellY - 54.f);
        c.stroke(shade(t.neutral, 0.45f), stroke::kHair * 1.6f);
    }

    // ---- the buoys (green: depth; R2 green: spread) ----
    {
        const Color col = mainRow ? hueColor(1) : hueDim(1);
        const float w = lineFor(in, 1, mainRow ? 0 : 1);
        // The right buoy rides spread / 2 of a wave further on, so it sits at the right
        // channel's modulation; past the edge it wraps back by whole waves.
        float xr = kBuoyL + 0.5f * spread * sw.lambda;
        while (xr > kW - 30.f) xr -= sw.lambda;
        if (xr < kBuoyL + 26.f && spread > 0.01f) xr = kBuoyL + 26.f;
        const float xs[2] = {kBuoyL, xr};
        for (int i = 1; i >= 0; --i) {
            const float x = xs[i];
            const float lean = clamp(std::atan(sw.slope(x)) * 0.8f, -0.5f, 0.5f);
            drawBuoy(c, x, sw.y(x) + 2.f, lean, i == 0 ? col : shade(col, 0.8f), w);
        }
    }

    // ---- the rowing gig (orange: mix; R2 orange: stages) ----
    {
        const Color col = mainRow ? hueColor(3) : hueDim(3);
        const float w = lineFor(in, 3, mainRow ? 0 : 1);
        // It rides the nearer water, in front of the buoys, where the swell is half as tall.
        const float x = lerp(kQuay + 70.f, 900.f, mixv);
        const float y = kSwellY + 30.f + (sw.y(x) - kSwellY) * 0.5f;
        const float lean = clamp(std::atan(sw.slope(x) * 0.5f) * 0.8f, -0.4f, 0.4f);
        const int oars = 1 + int(stages * 5.f + 0.5f);
        const float len = 66.f + 80.f * stages;
        const float stroke01 = sounding && mixv > 0.05f ? std::sin(st.oars.frac() * kTau) : 0.f;
        drawGig(c, x, y - 2.f, lean, len, oars, stroke01, col, w);
    }

    // ---- the chop in the foreground: the recent output ----
    {
        const int m = 64;
        c.beginPath();
        for (int i = 0; i <= m; ++i) {
            const float u = float(i) / float(m);
            const float x = kQuay + (kW - kQuay) * u;
            const float y = 486.f - 12.f * scopeLerp(l, u);
            if (i == 0) c.moveTo(x, y);
            else c.lineTo(x, y);
        }
        c.stroke(shade(t.neutral, sounding ? 0.35f + 0.4f * act : 0.25f), stroke::kHair * 1.4f);
    }

    c.restore();
}

}  // namespace nr
