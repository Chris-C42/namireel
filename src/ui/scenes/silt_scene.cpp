// SPDX-License-Identifier: GPL-3.0-or-later
// nami.silt: the sea floor by lamplight. The floor's profile is the sample's outline, a lamp on a
// line hangs over the place the grains come from, and the silt it stirs up is the grains
// themselves: one mote each, over the place in the sample it is reading.
//
// ENGINE:
//   blue    sample    the sea floor: every sample is a different one (none: bare rock)
//   green   position  the lamp and its line
//   white   size      the motes: specks for short grains, large soft ones for long
//   orange  density   a shoal: a fish for each grain that sounds at once
// R2 row:
//   blue    tune      the surface: the higher it is tuned, the shallower the water
//   green   scan      the lamp's drift: an arrow the way the place moves, long when quick; frozen,
//                     an anchor's ring
//   white   scatter   two stakes in the floor, as far each side as the grains fall
//   orange  spread    two strings of bubbles: together in the middle, apart when wide
// GRAINS:
//   blue    waver     the kelp: straight, or waving
//   green   reverse   the shoal: how many of it swim the other way
//   white   shape     a shell on the floor whose outline is the grain's own
//   orange  tone      light from above: bright and wide for an open filter
// R2 row:
//   blue    interval  rungs of bubbles over the lamp, one for each interval grains are moved to
//   green   share     ... how full they are
//   white   timing    a row of pebbles, as evenly laid as the grains are
//   orange  clock     a bell on the lamp's line, for a note length between grains
// Live: the floor (LiveState::scope), the lamp's light (v[0], where scanning has got to), and the
// motes (v[4] on): place, loudness, and direction.
#include <cmath>

#include "engines/inst/silt.h"
#include "ui/scene.h"
#include "ui/scenes/scene_util.h"

namespace nr {

namespace {

using namespace scenes;

const float kW = 1024.f, kH = 512.f;
const float kBedX0 = 64.f, kBedX1 = 960.f;
const float kBedY = 452.f, kBedTall = 120.f;
const float kLampY = 236.f;

struct State {
    Phase swim, sway, rise;
    float light = 0.f;
};
State& state() {
    static State s;
    return s;
}

float bedX(float u) { return kBedX0 + (kBedX1 - kBedX0) * sat(u); }

// The floor's height at u: the outline, smoothed so it reads as sand.
float bedY(const LiveState& l, float u) {
    const float d = 1.5f / 127.f;
    const float o = 0.25f * scopeLerp(l, u - d) + 0.5f * scopeLerp(l, u) + 0.25f * scopeLerp(l, u + d);
    return kBedY - kBedTall * sat(o);
}

void addFish(Canvas& c, float x, float y, float dir, float size) {
    c.moveTo(x + dir * size, y);
    c.quadTo(x, y - 0.62f * size, x - dir * 0.8f * size, y);
    c.quadTo(x, y + 0.62f * size, x + dir * size, y);
    c.moveTo(x - dir * 0.8f * size, y);
    c.lineTo(x - dir * 1.35f * size, y - 0.45f * size);
    c.lineTo(x - dir * 1.35f * size, y + 0.45f * size);
    c.lineTo(x - dir * 0.8f * size, y);
}

// The grain's window as the engine shapes it (Silt::window), for the shell.
float windowAt(float shape, float x) {
    const float s = 2.f * shape - 1.f;
    float rise = s <= 0.f ? 0.5f + (0.06f - 0.5f) * -s : 0.5f * (1.f - s);
    if (rise < 0.02f) rise = 0.02f;
    const float fall = s <= 0.f ? rise : 1.f - rise;
    if (x < rise) return smoothstep01(x / rise);
    const float f = smoothstep01((1.f - x) / fall);
    return s > 0.f ? f * (1.f + (f * f - 1.f) * s) : f;
}

}  // namespace

void drawSiltScene(Canvas& c, const SceneInput& in) {
    const Theme& t = theme();
    const LiveState& l = *in.live;
    State& st = state();
    const bool grains = in.page == 2;          // the GRAINS page's colours; else ENGINE's
    const bool eMain = !grains && !in.altRow, eAlt = !grains && in.altRow;
    const bool gMain = grains && !in.altRow, gAlt = grains && in.altRow;
    const bool loaded = l.v[Silt::kLiveLoaded] > 0.5f, sounding = l.voices > 0;
    const float act = activity(l);
    st.swim.advance(in.dt, sounding ? 0.12f : 0.f);
    st.sway.advance(in.dt, sounding ? 0.35f : 0.f);
    st.rise.advance(in.dt, sounding ? 0.22f : 0.f);
    st.light += ((sounding ? 0.35f + 0.65f * act : 0.12f) - st.light) * sat(in.dt * 8.f);

    const float position = pv(in, Silt::kPosition), size = pv(in, Silt::kSize), density = pv(in, Silt::kDensity);
    const float scan = 2.f * pv(in, Silt::kScan) - 1.f, spread = pv(in, Silt::kSpread);
    const float reverse = pv(in, Silt::kReverse);
    const Color dimLine = shade(t.neutral, 0.4f);

    c.save();
    fitBox(c, in.area, kW, kH);

    // ---- the water: light from above (GRAINS orange: tone), the surface (R2 blue: tune) ----
    c.beginPath();
    c.rect(0.f, 0.f, kW, kH);
    c.fillLinear(0.f, 0.f, 0.f, kH, mix(t.background, t.body, 0.5f), t.background);
    {
        const float tone = pv(in, Silt::kTone);
        const Color col = gMain ? hueColor(3) : t.neutral;
        const float wide = 60.f + 190.f * tone;
        c.beginPath();
        c.moveTo(700.f - 0.3f * wide, 0.f);
        c.lineTo(700.f + 0.3f * wide, 0.f);
        c.lineTo(620.f + wide, 400.f);
        c.lineTo(620.f - wide, 400.f);
        c.closePath();
        const float bright = (gMain ? 0.05f + 0.22f * tone : 0.03f + 0.05f * tone);
        c.fillLinear(0.f, 0.f, 0.f, 400.f, col.alpha(bright), col.alpha(0.f));
        if (gMain) {
            c.beginPath();
            c.moveTo(700.f - 0.3f * wide, 58.f);
            c.lineTo(620.f - wide, 58.f + 60.f + 240.f * tone);
            c.moveTo(700.f + 0.3f * wide, 58.f);
            c.lineTo(620.f + wide, 58.f + 60.f + 240.f * tone);
            c.stroke(shade(col, 0.35f + 0.5f * tone), lineFor(in, 3, 0) * 0.6f);
        }
    }
    {
        const int tune = stepOf(pv(in, Silt::kTune), 49) - 24;
        const float y = 84.f + 1.6f * float(tune);   // tuned up: the surface comes down towards the floor
        c.beginPath();
        for (int k = 0; k <= 16; ++k) {
            const float x = kW * float(k) / 16.f;
            if (k == 0) c.moveTo(x, y);
            else c.quadTo(x - 32.f, y + ((k & 1) ? 7.f : -7.f), x, y);
        }
        c.stroke(eAlt ? tint(in, 0, 1, dimLine) : shade(t.neutral, 0.22f), eAlt ? lineFor(in, 0, 1) : stroke::kHair);
    }

    // ---- kelp (GRAINS blue: waver) ----
    {
        const float waver = pv(in, Silt::kWaver);
        const Color col = gMain ? hueColor(0) : shade(t.neutral, 0.28f);
        c.beginPath();
        for (int k = 0; k < 5; ++k) {
            const float x = 40.f + (k < 3 ? 34.f * float(k) : 830.f + 40.f * float(k - 3)), tall = 130.f + 60.f * hash01(k + 6100);
            c.moveTo(x, kH);
            for (int j = 1; j <= 10; ++j) {
                const float u = float(j) / 10.f;
                const float sway = std::sin(kTau * (st.sway.frac() + 0.9f * u + 0.21f * float(k)));
                c.lineTo(x + sway * u * (3.f + 34.f * waver), kH - 20.f - tall * u);
            }
        }
        c.stroke(col, gMain ? lineFor(in, 0, 0) : stroke::kLine);
    }

    // ---- the floor (blue: sample) ----
    {
        c.beginPath();
        c.moveTo(0.f, kH);
        c.lineTo(0.f, kBedY);
        for (int i = 0; i <= 96; ++i) {
            const float u = float(i) / 96.f;
            c.lineTo(bedX(u), loaded ? bedY(l, u) : kBedY - 14.f * hash01(i + 6200));
        }
        c.lineTo(kW, kBedY);
        c.lineTo(kW, kH);
        c.closePath();
        c.fill(mix(t.background, t.body, 0.55f));
        c.beginPath();
        c.moveTo(0.f, kBedY);
        for (int i = 0; i <= 96; ++i) {
            const float u = float(i) / 96.f;
            c.lineTo(bedX(u), loaded ? bedY(l, u) : kBedY - 14.f * hash01(i + 6200));
        }
        c.lineTo(kW, kBedY);
        c.stroke(eMain ? hueColor(0) : shade(t.neutral, 0.5f), eMain ? lineFor(in, 0, 0) : stroke::kLine);
        c.beginPath();
        for (int i = 0; i < 26; ++i) addDot(c, kW * hash01(i + 6300), kBedY + 12.f + 40.f * hash01(i + 6340));
        c.stroke(shade(t.neutral, 0.3f), 3.f);
    }

    const float headU = sat(l.v[Silt::kLiveHead]), lampX = bedX(sounding ? headU : position);
    const float floorY = loaded ? bedY(l, sounding ? headU : position) : kBedY;

    // ---- scatter's stakes (R2 white), the shell (GRAINS white: shape), the pebbles (R2 white: timing) ----
    if (eAlt) {
        const float reach = pv(in, Silt::kScatter);
        const float du = 0.01f + 0.45f * reach * reach;
        c.beginPath();
        for (int s = -1; s <= 1; s += 2) {
            const float u = sat(position + du * float(s)), x = bedX(u), y = loaded ? bedY(l, u) : kBedY;
            c.moveTo(x, y + 12.f);
            c.lineTo(x, y - 40.f);
            c.moveTo(x, y - 40.f);
            c.lineTo(x - 12.f * float(s), y - 34.f);
        }
        c.stroke(tint(in, 2, 1, dimLine), lineFor(in, 2, 1));
    }
    if (grains) {
        const Color col = gMain ? hueColor(2) : shade(t.neutral, 0.4f);
        const float x0 = 150.f, w = 170.f, base = 494.f, tall = 70.f;
        c.beginPath();
        c.moveTo(x0, base);
        for (int i = 1; i <= 40; ++i) c.lineTo(x0 + w * float(i) / 40.f, base - tall * windowAt(pv(in, Silt::kShape), float(i) / 40.f));
        c.closePath();
        c.fill(mix(t.background, t.body, 0.8f));
        c.stroke(col, gMain ? lineFor(in, 2, 0) : stroke::kLine);
        const float timing = pv(in, Silt::kTiming);
        c.beginPath();
        for (int i = 0; i < 9; ++i) {
            const float off = 0.9f * timing * (2.f * hash01(i + 6400) - 1.f);
            addDot(c, 440.f + 46.f * (float(i) + 0.5f * off), 492.f);
        }
        c.stroke(gAlt ? tint(in, 2, 1, dimLine) : dimLine, gAlt && isTouched(in, 2, 1) ? 13.f : 10.f);
    }

    // ---- the lamp on its line (green: position), and its light ----
    {
        const Color col = eMain ? hueColor(1) : shade(t.neutral, 0.75f);
        c.beginPath();
        c.moveTo(lampX - 8.f, kLampY + 14.f);
        c.lineTo(lampX + 8.f, kLampY + 14.f);
        c.lineTo(lampX + 74.f, floorY + 6.f);
        c.lineTo(lampX - 74.f, floorY + 6.f);
        c.closePath();
        c.fillLinear(0.f, kLampY, 0.f, floorY + 6.f, col.alpha(0.10f + 0.30f * st.light), col.alpha(0.02f));
        c.line(lampX, 0.f, lampX, kLampY - 16.f, shade(col, 0.6f), stroke::kHair * 1.5f, Cap::Butt);
        c.beginPath();
        c.moveTo(lampX - 7.f, kLampY - 16.f);
        c.lineTo(lampX + 7.f, kLampY - 16.f);
        c.lineTo(lampX + 14.f, kLampY + 12.f);
        c.lineTo(lampX - 14.f, kLampY + 12.f);
        c.closePath();
        c.fill(t.background);
        c.stroke(col, eMain ? lineFor(in, 1, 0) : stroke::kLine);
        c.fillCircle(lampX, kLampY + 1.f, 3.5f + 2.5f * st.light, col);
    }
    if (eAlt) {
        // Scan: which way the place moves, and how fast; frozen, a ring.
        const Color col = tint(in, 1, 1, dimLine);
        const float y = kLampY - 40.f, w = lineFor(in, 1, 1);
        if (std::fabs(scan) < 0.009f) {
            c.strokeCircle(lampX, y, 9.f, col, w);
        } else {
            const float d = scan > 0.f ? 1.f : -1.f, len = 26.f + 110.f * std::fabs(scan);
            c.beginPath();
            c.moveTo(lampX, y);
            c.lineTo(lampX + d * len, y);
            c.moveTo(lampX + d * (len - 11.f), y - 9.f);
            c.lineTo(lampX + d * len, y);
            c.lineTo(lampX + d * (len - 11.f), y + 9.f);
            c.stroke(col, w);
        }
    }
    if (const int clock = stepOf(pv(in, Silt::kClock), Silt::kClocks)) {
        // The bell on the line: quicker lengths hang lower.
        const Color col = gAlt ? tint(in, 3, 1, dimLine) : dimLine;
        const float y = 96.f + 9.f * float(clock);
        c.beginPath();
        c.moveTo(lampX - 14.f, y + 16.f);
        c.quadTo(lampX - 10.f, y - 14.f, lampX, y - 14.f);
        c.quadTo(lampX + 10.f, y - 14.f, lampX + 14.f, y + 16.f);
        c.closePath();
        c.fill(t.background);
        c.stroke(col, gAlt ? lineFor(in, 3, 1) * 0.8f : stroke::kHair * 1.5f);
        c.fillCircle(lampX, y + 21.f, 4.f, col);
    } else if (gAlt) {
        c.strokeCircle(lampX, 104.f, 5.f, tint(in, 3, 1, dimLine), stroke::kHair * 1.5f);   // an empty hook
    }

    // ---- bubbles: apart by spread (R2 orange); rungs for the interval (GRAINS R2 blue, green) ----
    {
        const Color col = eAlt ? tint(in, 3, 1, dimLine) : shade(t.neutral, 0.3f);
        c.beginPath();
        for (int s = -1; s <= 1; s += 2)
            for (int k = 0; k < 6; ++k) {
                const float u = fract(st.rise.frac() + float(k) / 6.f + (s > 0 ? 0.08f : 0.f));
                c.circle(512.f + float(s) * (12.f + 330.f * spread) + 5.f * std::sin(9.f * u), 420.f - 320.f * u, 3.f + 4.f * u);
            }
        c.stroke(col, eAlt ? lineFor(in, 3, 1) * 0.6f : stroke::kHair);
    }
    if (const int interval = stepOf(pv(in, Silt::kInterval), Silt::kIntervals)) {
        static const int kA[Silt::kIntervals] = {0, -12, 12, -12, 24, 7, 7, 5, 12};
        static const int kB[Silt::kIntervals] = {0, -12, 12, 12, 24, 7, 12, 12, 19};
        const float share = pv(in, Silt::kShare);
        const Color rung = gAlt ? tint(in, 0, 1, dimLine) : shade(t.neutral, 0.3f);
        const Color full = gAlt ? tint(in, 1, 1, dimLine) : shade(t.neutral, 0.3f);
        for (int side = 0; side < (kA[interval] == kB[interval] ? 1 : 2); ++side) {
            const float y = kLampY - 3.4f * float(side ? kB[interval] : kA[interval]);
            c.beginPath();
            for (int k = 0; k < 6; ++k) c.circle(lampX + 40.f + 22.f * float(k), y, 7.f);
            c.stroke(rung, gAlt ? lineFor(in, 0, 1) * 0.7f : stroke::kHair);
            const int filled = int(share * 6.f + 0.5f);
            if (filled > 0) {
                c.beginPath();
                for (int k = 0; k < filled; ++k) addDot(c, lampX + 40.f + 22.f * float(k), y);
                c.stroke(full, 7.f);
            }
        }
    }

    // ---- the shoal (orange: density; GRAINS green: reverse) ----
    {
        const float at = 0.25f * std::pow(32.f, density);
        const int fish = at < 1.f ? 1 : int(at + 0.5f);
        const int back = int(reverse * float(fish) + 0.5f);
        const Color one = eMain ? hueColor(3) : (gMain ? hueColor(1) : shade(t.neutral, 0.5f));
        const float w = eMain ? lineFor(in, 3, 0) * 0.7f : (gMain ? lineFor(in, 1, 0) * 0.7f : stroke::kHair * 1.4f);
        c.beginPath();
        for (int k = 0; k < fish; ++k) {
            const float dir = k < back ? -1.f : 1.f;
            const float u = fract(hash01(k + 6500) + dir * st.swim.frac());
            addFish(c, -30.f + (kW + 60.f) * u, 132.f + 26.f * float(k % 4) + 14.f * hash01(k + 6540), dir, at < 1.f ? 8.f + 6.f * at : 14.f);
        }
        c.stroke(one, w);
    }

    // ---- the motes: the grains themselves (white: size) ----
    {
        const Color col = eMain ? hueColor(2) : t.neutral;
        const float r = 4.f + 22.f * size * size;
        int k = 0;
        for (int i = 0; i < Silt::kLiveGrainCount; ++i) {
            float v = l.v[Silt::kLiveGrains + i];
            if (v < 0.f) continue;
            const bool back = v >= 2000.f;
            if (back) v -= 2000.f;
            const float where = std::floor(v) / 1000.f, loud = sat((v - std::floor(v)) / 0.98f);
            const float x = bedX(where), base = loaded ? bedY(l, where) : kBedY;
            const float y = base - 16.f - r - (60.f * hash01(i + 6600) + 34.f) * (0.4f + 0.6f * loud);
            glow(c, x, y, 0.f, r * 1.5f, col.alpha(0.10f + 0.5f * loud));
            c.fillCircle(x, y, 2.f + 0.25f * r * (0.4f + loud), col.alpha(0.35f + 0.65f * loud));
            c.line(x, y, x + (back ? -1.f : 1.f) * (5.f + r), y, col.alpha(0.3f + 0.4f * loud), stroke::kHair);
            ++k;
        }
        if (k == 0 && loaded) {
            // At rest: three motes lying on the floor under the lamp, as large as the grains are.
            c.beginPath();
            for (int i = -1; i <= 1; ++i) c.circle(lampX + 30.f * float(i), floorY - 5.f - 0.4f * r, 2.f + 0.4f * r);
            c.stroke(eMain ? hueColor(2) : shade(t.neutral, 0.4f), eMain ? lineFor(in, 2, 0) * 0.6f : stroke::kHair);
        }
    }

    c.restore();
}

}  // namespace nr
