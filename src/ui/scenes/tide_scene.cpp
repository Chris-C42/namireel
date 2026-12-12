// SPDX-License-Identifier: GPL-3.0-or-later
// nami.tide, page 0 (ENGINE): a night sea.
//
//   blue    shape      a frieze of distant crests whose outline is the oscillator's wave
//   green   cutoff     the moon: its height over the horizon, and the width of its path on
//                      the water; it bobs with the effective cutoff on every note
//   white   resonance  a bell buoy and the rings it throws: more and wider as it rises
//   orange  sweep      a small sailing boat: its sail, and how far each note's filter
//                      envelope drives it forward
// R2 row, same objects:
//   blue    detune     a second row of crests, spread, then at a fifth, then an octave
//   green   sub        a halo round the moon
//   white   contour    how far the buoy's rings carry before they fade
//   orange  drive      the bow wave the boat pushes
// Live: the near water's surface is the waveform itself (LiveState::scope), and one star is
// lit for each sounding voice.
#include <cmath>

#include "ui/scene.h"
#include "ui/scenes/scene_util.h"

namespace nr {

namespace {

using namespace scenes;

const float kW = 1024.f, kH = 512.f;
const float kHorizon = 248.f;
const float kFriezeY = 284.f;   // the troughs of the distant crests
const float kSurface = 440.f;   // the near water at rest
const float kSurfaceAmp = 46.f;
const float kMoonX = 792.f, kMoonR = 29.f;
const float kMoonTop = 100.f;   // the moon's centre at the top of the cutoff
const float kBuoyX = 214.f, kBuoyY = 350.f;
const float kBoatX = 450.f;     // the boat's mooring, before any surge

// Tide's live values (engines/tide.h, Tide::Live).
const int kLiveCutoff = 0, kLiveFilterEnv = 2;

struct State {
    Phase frieze, rings, rock, shimmer, ambient;
};
State& state() {
    static State s;
    return s;
}

// One cycle of the oscillator outline for a shape value: rise, hold at the top, fall, and rest
// at the bottom for what is left. Triangle -> saw -> square -> narrow pulse.
void shapeKeys(float s, float& rise, float& hold, float& fall) {
    static const float k[4][3] = {
        {0.50f, 0.00f, 0.50f}, {0.94f, 0.00f, 0.06f}, {0.04f, 0.46f, 0.04f}, {0.03f, 0.07f, 0.03f}};
    const float x = sat(s) * 3.f;
    int i = int(x);
    if (i > 2) i = 2;
    const float t = x - float(i);
    rise = lerp(k[i][0], k[i + 1][0], t);
    hold = lerp(k[i][1], k[i + 1][1], t);
    fall = lerp(k[i][2], k[i + 1][2], t);
}

// The detune control as Tide plays it: a spread in cents, then the second oscillator slides
// to a fifth and on to an octave. Returned as (phase offset in cycles, frequency ratio).
void detuneLook(float v, float& offset, float& ratio) {
    if (v <= 0.70f) {
        const float t = v / 0.70f;
        offset = 0.42f * t * t;
        ratio = 1.f;
        return;
    }
    if (v <= 0.88f) {
        const float t = smoothstep01((v - 0.70f) / 0.08f);
        offset = 0.42f;
        ratio = lerp(1.f, 1.5f, t);
        return;
    }
    const float t = smoothstep01((v - 0.88f) / 0.07f);
    offset = 0.42f;
    ratio = lerp(1.5f, 2.f, t);
}

// A row of crests across the whole width.
void frieze(Canvas& c, float baseY, float amp, float wavelength, float phase, float shape, Color col, float width) {
    float rise, hold, fall;
    shapeKeys(shape, rise, hold, fall);
    const float start = -wavelength * (1.f + fract(phase));
    c.beginPath();
    bool first = true;
    for (float x0 = start; x0 < kW + wavelength; x0 += wavelength) {
        const float xs[4] = {x0, x0 + rise * wavelength, x0 + (rise + hold) * wavelength,
                             x0 + (rise + hold + fall) * wavelength};
        const float ys[4] = {baseY, baseY - amp, baseY - amp, baseY};
        for (int i = 0; i < 4; ++i) {
            if (first) c.moveTo(xs[i], ys[i]);
            else c.lineTo(xs[i], ys[i]);
            first = false;
        }
    }
    c.stroke(col, width);
}

float scopeAt(const LiveState& l, float u) {
    // u in cycles; linear interpolation round the 128-point cycle.
    const float f = fract(u) * 128.f;
    const int i0 = int(f) & 127;
    const int i1 = (i0 + 1) & 127;
    const float t = f - std::floor(f);
    const float a = clamp(l.scope[i0], -1.f, 1.f), b = clamp(l.scope[i1], -1.f, 1.f);
    return a + (b - a) * t;
}

// The near water at x: two cycles of the waveform across the width, plus a faint swell.
float surfaceY(const LiveState& l, float x, float ambient) {
    return kSurface - scopeAt(l, x / (kW * 0.5f)) * kSurfaceAmp + 1.4f * std::sin(x * 0.011f + ambient);
}

void drawStars(Canvas& c, const LiveState& l, float act) {
    const Theme& t = theme();
    // Lit one per sounding voice, in this order.
    static const float kStars[8][2] = {{318.f, 54.f}, {470.f, 128.f}, {214.f, 150.f}, {600.f, 46.f},
                                       {96.f, 74.f},  {660.f, 170.f}, {930.f, 64.f},  {982.f, 186.f}};
    // Dust: never lit.
    static const float kDust[10][2] = {{40.f, 180.f}, {150.f, 30.f}, {262.f, 96.f}, {388.f, 196.f}, {420.f, 30.f},
                                       {540.f, 150.f}, {700.f, 96.f}, {878.f, 150.f}, {1000.f, 30.f}, {12.f, 112.f}};
    for (int i = 0; i < 10; ++i) c.fillCircle(kDust[i][0], kDust[i][1], 1.2f, t.body);
    const int lit = l.voices;
    for (int i = 0; i < 8; ++i) {
        const float x = kStars[i][0], y = kStars[i][1];
        if (i < lit) {
            const float b = 0.6f + 0.4f * act;
            glow(c, x, y, 1.f, 16.f, t.neutral.alpha(0.30f * b));
            c.line(x - 7.f, y, x + 7.f, y, t.neutral.alpha(b), stroke::kHair);
            c.line(x, y - 7.f, x, y + 7.f, t.neutral.alpha(b), stroke::kHair);
            c.fillCircle(x, y, 2.6f, t.neutral);
        } else {
            c.fillCircle(x, y, 1.8f, mix(t.body, t.neutral, 0.25f));
        }
    }
}

void drawBuoy(Canvas& c, const SceneInput& in, float act, float res, float contour) {
    const Theme& t = theme();
    State& st = state();
    const bool mainRow = !in.altRow;
    const Color ringCol = tint(in, 2, mainRow ? 0 : 1, t.neutral);
    const Color buoyCol = mainRow ? hueColor(2) : t.neutral;
    const float ringW = isTouched(in, 2, mainRow ? 0 : 1) ? stroke::kBold : stroke::kLine;

    // Rings: resonance sets how many and how wide; contour how far apart they spread and how
    // long they carry before fading.
    const float spacing = (13.f + 8.f * res) * (0.6f + 0.6f * contour);
    const float count = 1.f + 4.f * res + 1.5f * contour;
    const float reach = 40.f + 200.f * contour;
    const float ph = st.rings.frac();
    const float strength = 0.55f + 0.45f * act;
    const int n = int(std::ceil(count)) + 1;
    for (int k = 0; k < n; ++k) {
        const float pos = float(k) + ph;          // rings move outwards while it rings
        if (pos > count) break;
        const float r = 24.f + spacing * pos;
        float a = std::exp(-(r - 24.f) / reach) * strength;
        if (k == 0) a *= sat(ph * 3.f + (act > 0.f ? 0.f : 1.f));   // the newest ring fades in
        a *= sat(count - pos + 0.6f);                                 // the last one fades out
        if (a < 0.02f) continue;
        c.beginPath();
        c.ellipse(kBuoyX, kBuoyY + 3.f, r, r * 0.2f);
        c.stroke(ringCol.alpha(a), ringW);
    }

    // The buoy itself rocks a little while it rings.
    const float rockA = 0.07f * act * std::sin(st.rock.frac() * kTau) + 0.012f * std::sin(float(st.ambient.v) * 0.7f);
    c.save();
    c.translate(kBuoyX, kBuoyY);
    c.rotate(rockA);
    const float w = isTouched(in, 2, 0) ? stroke::kBold : stroke::kLine;
    // Float.
    c.beginPath();
    c.moveTo(-24.f, -2.f);
    c.lineTo(24.f, -2.f);
    c.quadTo(22.f, 10.f, 0.f, 11.f);
    c.quadTo(-22.f, 10.f, -24.f, -2.f);
    c.closePath();
    c.fill(t.panel);
    c.stroke(buoyCol, w);
    // Tower.
    c.beginPath();
    c.moveTo(-15.f, -2.f);
    c.lineTo(-6.f, -46.f);
    c.moveTo(15.f, -2.f);
    c.lineTo(6.f, -46.f);
    c.moveTo(-8.f, -46.f);
    c.lineTo(8.f, -46.f);
    c.moveTo(-12.f, -17.f);
    c.lineTo(12.f, -17.f);
    c.stroke(buoyCol, w);
    // Bell.
    c.beginPath();
    c.moveTo(-8.f, -18.f);
    c.quadTo(-8.f, -36.f, 0.f, -36.f);
    c.quadTo(8.f, -36.f, 8.f, -18.f);
    c.closePath();
    c.fill(buoyCol.alpha(0.35f));
    c.stroke(buoyCol, stroke::kHair * 1.4f);
    // Lamp.
    if (act > 0.f) glow(c, 0.f, -53.f, 2.f, 24.f, hueColor(2).alpha(mainRow ? 0.45f * act : 0.f));
    c.fillCircle(0.f, -53.f, 4.5f, buoyCol);
    c.restore();
}

void drawBoat(Canvas& c, const SceneInput& in, float x, float y, float tilt, float sweep, float drive, float act) {
    const Theme& t = theme();
    const bool mainRow = !in.altRow;
    const Color col = mainRow ? hueColor(3) : hueDim(3);
    const float w = isTouched(in, 3, mainRow ? 0 : 1) ? stroke::kBold : stroke::kLine;
    c.save();
    c.translate(x, y);
    c.rotate(tilt);

    // Sail: its size is the sweep.
    const float sailH = 14.f + 66.f * sweep, sailW = 10.f + 34.f * sweep;
    c.beginPath();
    c.moveTo(-6.f, -16.f - sailH);
    c.lineTo(-6.f - sailW, -17.f);
    c.lineTo(-6.f, -17.f);
    c.closePath();
    c.fill(col.alpha(0.28f));
    c.stroke(col, w);
    // Mast.
    c.line(-2.f, -10.f, -2.f, -98.f, col, w);
    c.fillCircle(-2.f, -98.f, 2.5f, col);
    // Hull.
    c.beginPath();
    c.moveTo(-42.f, -10.f);
    c.lineTo(40.f, -12.f);
    c.quadTo(32.f, 6.f, 14.f, 11.f);
    c.lineTo(-30.f, 11.f);
    c.quadTo(-41.f, 4.f, -42.f, -10.f);
    c.closePath();
    c.fill(t.background);
    c.stroke(col, w);
    c.restore();
}

void drawBowWave(Canvas& c, const SceneInput& in, float x, float y, float tilt, float drive, float act) {
    const Theme& t = theme();
    // On the main row it is only spray thrown while the boat sounds; on R2 it is the drive.
    if (!in.altRow && act <= 0.f) return;
    const Color col = tint(in, 3, 1, t.neutral.alpha(0.55f * act));
    const float w = isTouched(in, 3, 1) ? stroke::kBold : stroke::kLine;
    const float s = (5.f + 30.f * drive) * (0.75f + 0.25f * act);
    c.save();
    c.translate(x, y);
    c.rotate(tilt);
    c.beginPath();
    c.moveTo(36.f, -2.f);
    c.quadTo(36.f + s * 0.7f, -2.f - s * 0.25f, 38.f + s, -s * 0.8f);
    c.moveTo(30.f, 4.f);
    c.quadTo(30.f + s * 0.9f, 3.f, 34.f + s * 1.35f, -s * 0.3f);
    c.stroke(col, w);
    c.fillCircle(42.f + s * 1.05f, -s * 1.05f, 2.2f + drive * 1.5f, col);
    c.fillCircle(40.f + s * 1.5f, -s * 0.62f, 1.8f + drive * 1.2f, col);
    c.restore();
}

}  // namespace

void drawTideScene(Canvas& c, const SceneInput& in) {
    const Theme& t = theme();
    const LiveState& l = *in.live;
    State& st = state();
    const int base = in.page * 8;
    const float shape = pv(in, base + 0), cutoff = pv(in, base + 1), res = pv(in, base + 2), sweep = pv(in, base + 3);
    const float detune = pv(in, base + 4), sub = pv(in, base + 5), contour = pv(in, base + 6), drive = pv(in, base + 7);
    const float act = activity(l);
    const bool sounding = l.voices > 0 || l.level > 0.f;
    const bool mainRow = !in.altRow;

    // Time moves the picture only while it sounds; a quiet sea barely drifts.
    st.ambient.advance(in.dt, 0.35f);
    st.frieze.advance(in.dt, 0.02f + 0.55f * act);
    st.rings.advance(in.dt, act > 0.f ? 0.55f + 0.9f * act : 0.f);
    st.rock.advance(in.dt, act > 0.f ? 0.8f : 0.f);
    st.shimmer.advance(in.dt, 0.15f + 2.2f * act);
    const float ambient = float(st.ambient.v);

    c.save();
    fitBox(c, in.area, kW, kH);

    // Sky and the far sea: two soft gradients meeting at a faintly lit horizon.
    const Color haze = mix(t.background, t.body, 0.30f);
    c.beginPath();
    c.rect(0.f, 0.f, kW, kHorizon);
    c.fillLinear(0.f, 0.f, 0.f, kHorizon, t.background, haze);
    c.beginPath();
    c.rect(0.f, kHorizon, kW, kH - kHorizon);
    c.fillLinear(0.f, kHorizon, 0.f, kSurface - 30.f, mix(t.background, t.body, 0.22f), t.background);

    drawStars(c, l, act);

    // The moon (green): cutoff is its height; the effective cutoff nudges it on each note.
    float h = cutoff;
    if (sounding) h = sat(cutoff + (sat(l.v[kLiveCutoff]) - cutoff) * 0.4f);
    const float my = lerp(kHorizon + 8.f, kMoonTop, h);
    const Color moonCol = mainRow ? hueColor(1) : t.neutral;
    const bool moonTouched = isTouched(in, 1, 0);
    c.save();
    c.clip(0.f, 0.f, kW, kHorizon);
    // Halo (sub, R2 green): only drawn while the R2 row shows.
    if (in.altRow) {
        const float haloR = kMoonR + 12.f + 56.f * sub;
        glow(c, kMoonX, my, kMoonR, haloR + 8.f, hueDim(1).alpha(0.16f + 0.14f * sub));
        c.strokeCircle(kMoonX, my, haloR, hueDim(1), isTouched(in, 1, 1) ? stroke::kBold : stroke::kLine);
    }
    glow(c, kMoonX, my, kMoonR * 0.8f, kMoonR * (3.2f + (moonTouched ? 1.2f : 0.f)),
         moonCol.alpha(mainRow ? (moonTouched ? 0.34f : 0.2f) : 0.1f));
    c.fillCircle(kMoonX, my, kMoonR, moonCol);
    c.fillCircle(kMoonX - 9.f, my - 6.f, 7.f, mix(moonCol, t.background, 0.22f));
    c.fillCircle(kMoonX + 10.f, my + 9.f, 4.5f, mix(moonCol, t.background, 0.22f));
    if (moonTouched) c.strokeCircle(kMoonX, my, kMoonR + 6.f, moonCol, stroke::kLine);
    c.restore();

    c.line(0.f, kHorizon, kW, kHorizon, t.neutral.alpha(0.35f), stroke::kHair, Cap::Butt);

    // The moon's path on the water: glints, closer together near the horizon, and wider the
    // higher the moon stands. They shimmer while it sounds.
    {
        const int rows = 9;
        const float y0 = kFriezeY + 24.f, y1 = kSurface - 34.f;
        const float wide = 10.f + 64.f * h;
        const float sh = st.shimmer.frac() * kTau;
        c.beginPath();
        for (int k = 0; k < rows; ++k) {
            const float u = float(k) / float(rows - 1);
            const float y = y0 + (y1 - y0) * u * (0.55f + 0.45f * u);
            const float half = wide * (0.3f + 0.7f * u);
            // Two or three glints per row, placed by a fixed pattern that drifts while sounding.
            const int glints = 2 + (k % 2);
            for (int g = 0; g < glints; ++g) {
                const float seed = float(k * 3 + g);
                const float centre = std::sin(seed * 2.7f + 0.4f) * 0.8f +
                                     (0.15f + 0.25f * act) * std::sin(sh + seed * 1.3f);
                const float len = half * (0.22f + 0.2f * (0.5f + 0.5f * std::sin(seed * 4.1f)));
                const float x = kMoonX + centre * half;
                c.moveTo(x - len * 0.5f, y);
                c.lineTo(x + len * 0.5f, y);
            }
        }
        c.stroke(moonCol.alpha(mainRow ? 0.62f : 0.35f), stroke::kLine);
    }

    // Distant crests (blue): the oscillator's outline. The second row behind is the detune.
    {
        float off, ratio;
        detuneLook(detune, off, ratio);
        const float wl = 72.f;
        const float ph = float(st.frieze.v);
        const Color backCol = in.altRow ? hueDim(0) : t.body;
        const float backW = in.altRow ? lineFor(in, 0, 1) : stroke::kHair;
        frieze(c, kFriezeY - 9.f, 10.f, wl / ratio, ph * ratio + off, shape, backCol, backW);
        const Color frontCol = mainRow ? hueColor(0) : t.neutral.alpha(0.6f);
        frieze(c, kFriezeY, 14.f, wl, ph, shape, frontCol, mainRow ? lineFor(in, 0, 0) : stroke::kHair * 1.4f);
        // Swell lines under them.
        for (int i = 0; i < 2; ++i) {
            const float y = kFriezeY + 12.f + 9.f * float(i);
            c.beginPath();
            for (int j = 0; j <= 16; ++j) {
                const float x = kW * float(j) / 16.f;
                const float yy = y + 1.5f * std::sin(x * 0.02f + ambient * 0.5f + float(i) * 2.f);
                if (j == 0) c.moveTo(x, yy);
                else c.lineTo(x, yy);
            }
            c.stroke(t.body.alpha(0.7f - 0.25f * float(i)), stroke::kHair);
        }
    }

    // The bell buoy (white).
    drawBuoy(c, in, act, res, contour);

    // The boat (orange) rides the near water; each note's filter envelope drives it forward.
    const float fenv = sounding ? sat(l.v[kLiveFilterEnv]) : 0.f;
    const float bx = kBoatX + 250.f * sweep * fenv;
    // It rides on the highest water under its hull, so a steep wave lifts it instead of
    // swallowing it, and leans with the water from stern to bow.
    float by, tilt;
    {
        float hi = 1e9f, sum = 0.f;
        for (int i = -2; i <= 2; ++i) {
            const float y = surfaceY(l, bx + 17.f * float(i), ambient);
            hi = std::fmin(hi, y);
            sum += y;
        }
        by = 0.65f * hi + 0.35f * sum / 5.f - 4.f;
        const float slope = (surfaceY(l, bx + 34.f, ambient) - surfaceY(l, bx - 34.f, ambient)) / 68.f;
        tilt = clamp(std::atan(slope) * 0.7f, -0.22f, 0.22f);
    }
    // Wake while it surges.
    if (sweep * fenv > 0.03f) {
        const float a = sat(sweep * fenv * 2.f);
        for (int i = 0; i < 3; ++i) {
            const float x1 = bx - 50.f - 22.f * float(i);
            c.line(x1 - 16.f * a, by + 2.f + 5.f * float(i), x1, by + 1.f + 5.f * float(i), t.neutral.alpha(0.6f * a), stroke::kHair * 1.4f);
        }
    }
    drawBoat(c, in, bx, by, tilt, sweep, drive, act);

    // The near water: the waveform itself.
    {
        const int n = 97;
        float xy[n * 2];
        for (int i = 0; i < n; ++i) {
            const float x = kW * float(i) / float(n - 1);
            xy[i * 2] = x;
            xy[i * 2 + 1] = surfaceY(l, x, ambient);
        }
        c.beginPath();
        c.moveTo(0.f, kH);
        for (int i = 0; i < n; ++i) c.lineTo(xy[i * 2], xy[i * 2 + 1]);
        c.lineTo(kW, kH);
        c.closePath();
        c.fillLinear(0.f, kSurface - kSurfaceAmp, 0.f, kH, mix(t.background, t.body, 0.55f), t.panel);
        // The body of the wave: the same line again, lower and fainter, settling towards flat.
        static const float kUnder[3][3] = {{13.f, 0.55f, 0.36f}, {28.f, 0.3f, 0.22f}, {46.f, 0.12f, 0.12f}};
        for (int k = 0; k < 3; ++k) {
            c.beginPath();
            for (int i = 0; i < n; i += 3) {
                const float y = kSurface + kUnder[k][0] + (xy[i * 2 + 1] - kSurface) * kUnder[k][1];
                if (i == 0) c.moveTo(xy[i * 2], y);
                else c.lineTo(xy[i * 2], y);
            }
            c.stroke(t.neutral.alpha(kUnder[k][2] * (0.5f + 0.5f * act)), stroke::kHair);
        }
        c.polyline(xy, n, t.neutral, stroke::kLine);
    }

    drawBowWave(c, in, bx, by, tilt, drive, act);

    c.restore();
}

}  // namespace nr
