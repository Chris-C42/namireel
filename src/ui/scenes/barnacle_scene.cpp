// SPDX-License-Identifier: GPL-3.0-or-later
// nami.barnacle, page 0 (LOFI): the riveted side of an old steamer, crusted with barnacles
// where it lies in the water. Its plating is the lo-fi grid: plates as wide as a held sample
// and as tall as a step of the bit depth, and the water against it is the stair-stepped output.
//
//   blue    rate      the butts between plates: further apart as the sample rate falls
//   green   bits      the seams between strakes: further apart as the bits run out
//   white   wear      barnacles: how thick the crust
//   orange  mix       the load line: how deep she sits in the water, dry to wet
// R2 row:
//   blue    kind      on deck: a crumpled funnel (crush), a gramophone horn (vinyl), a radio mast
//                     with its aerial (radio)
//   green   jitter    the strakes buckle out of line
//   white   filter    the water clouds over as the filter closes
//   orange  gate      a grille over the bow: it drops into the water as the gate shuts
// Live: the waterline is the recent output (LiveState::scope); the butts follow the hold
// length in use, twitching with jitter (v[0]); the noise being added rises as bubbles (v[3]);
// each crackle flashes on a barnacle (v[7]); the grille follows the gate (v[6]).
#include <cmath>

#include "ui/scene.h"
#include "ui/scenes/scene_util.h"

namespace nr {

namespace {

using namespace scenes;

const float kW = 1024.f, kH = 512.f;
const float kDeck = 112.f;            // the deck edge amidships
const float kBow = 846.f;             // where the plating gives way to the curve of the bow
const float kAmp = 70.f;              // how far a full-scale signal moves the water
const int kBarnacles = 110;

// Barnacle's parameters and live values (engines/fx/barnacle.h).
const int kRate = 0, kBits = 1, kWear = 2, kMix = 3, kKind = 4, kJitter = 5, kFilter = 6, kGate = 7;
const int kLiveHold = 0, kLiveBits = 1, kLiveNoise = 3, kLiveKind = 4, kLiveGate = 6, kLiveCrackle = 7;

struct State {
    Phase bubbles;
    float lastCrackle = 0.f;   // the crackle level last frame, to see a new one arrive
    int crackleAt = 0;         // which barnacle the newest crackle flashes on
};
State& state() {
    static State s;
    return s;
}

// The deck edge: a gentle sheer rising to the bow.
float deckY(float x) { return kDeck - 26.f * smoothstep01((x - 400.f) / 520.f) + 6.f * smoothstep01(1.f - x / 400.f); }

// The hull's outline: deck edge, the bow's curve, and off the bottom of the picture.
void addHull(Canvas& c) {
    c.moveTo(-10.f, kH + 10.f);
    c.lineTo(-10.f, deckY(0.f));
    for (int i = 1; i <= 12; ++i) {
        const float x = 920.f * float(i) / 12.f;
        c.lineTo(x, deckY(x));
    }
    c.cubicTo(960.f, deckY(920.f) + 60.f, 950.f, 300.f, 900.f, kH + 10.f);
    c.closePath();
}

// What stands on the deck for each kind, around its foot at (x, y).
void addDeckThing(Canvas& c, int kind, float x, float y) {
    switch (kind) {
    case 0:   // crush: a funnel, crumpled at the top
        c.moveTo(x - 22.f, y);
        c.lineTo(x - 18.f, y - 50.f);
        c.lineTo(x - 10.f, y - 44.f);
        c.lineTo(x - 2.f, y - 58.f);
        c.lineTo(x + 6.f, y - 47.f);
        c.lineTo(x + 14.f, y - 55.f);
        c.lineTo(x + 18.f, y);
        c.moveTo(x - 20.f, y - 24.f);
        c.lineTo(x + 18.f, y - 30.f);
        break;
    case 1:   // vinyl: a gramophone on its box
        c.moveTo(x - 16.f, y);
        c.lineTo(x - 16.f, y - 16.f);
        c.lineTo(x + 16.f, y - 16.f);
        c.lineTo(x + 16.f, y);
        c.moveTo(x - 2.f, y - 16.f);
        c.lineTo(x + 2.f, y - 30.f);
        c.quadTo(x + 8.f, y - 38.f, x + 6.f, y - 46.f);
        c.moveTo(x + 6.f, y - 46.f);
        c.quadTo(x - 14.f, y - 52.f, x - 26.f, y - 72.f);
        c.moveTo(x + 6.f, y - 46.f);
        c.quadTo(x + 30.f, y - 48.f, x + 40.f, y - 66.f);
        c.moveTo(x - 26.f, y - 72.f);
        c.quadTo(x + 4.f, y - 80.f, x + 40.f, y - 66.f);
        break;
    default:  // radio: a mast with a long aerial run aft
        c.moveTo(x, y);
        c.lineTo(x, y - 84.f);
        c.moveTo(x - 10.f, y - 70.f);
        c.lineTo(x + 10.f, y - 70.f);
        c.moveTo(x, y - 84.f);
        c.lineTo(x - 300.f, y - 30.f);
        for (int k = 1; k < 6; ++k) {
            const float ax = x - 50.f * float(k), ay = y - 84.f + 9.f * float(k);
            c.moveTo(ax, ay);
            c.lineTo(ax, ay + 14.f);
        }
        break;
    }
}

}  // namespace

void drawBarnacleScene(Canvas& c, const SceneInput& in) {
    const Theme& t = theme();
    const LiveState& l = *in.live;
    State& st = state();
    const int base = in.page * 8;
    const float rate = pv(in, base + kRate), bits = pv(in, base + kBits), wear = pv(in, base + kWear);
    const float mixv = pv(in, base + kMix);
    const int kindStep = stepOf(pv(in, base + kKind), 3);
    const float jitter = pv(in, base + kJitter), filter = pv(in, base + kFilter), gate = pv(in, base + kGate);
    const bool mainRow = !in.altRow;
    const bool sounding = l.level > 0.f;
    const float noise = sounding ? sat(l.v[kLiveNoise]) : 0.f;

    // Hold length in samples and bit depth: live while it runs (jitter makes the hold
    // twitch), from the knobs at rest.
    const float holdN = sounding ? sat(l.v[kLiveHold]) : 1.f - rate;
    const float bitsN = sounding ? sat(l.v[kLiveBits]) : bits;
    const float kind = sounding ? clamp(l.v[kLiveKind] * 2.f, 0.f, 2.f) : float(kindStep);

    st.bubbles.advance(in.dt, sounding ? 0.25f + 0.6f * noise : 0.f);

    // Plate sizes. A held sample spans hold / 2 scope points of 8 units; a bit step is drawn
    // larger than life (fine depths would vanish), coarsening as the bits run out.
    const float hold = std::pow(96.f, holdN);
    const float plateW = std::fmax(26.f, 4.f * hold);
    const float plateH = 14.f + 58.f * std::pow(1.f - bitsN, 1.6f);
    const float waterMid = lerp(430.f, 250.f, mixv);

    c.save();
    fitBox(c, in.area, kW, kH);

    // Night, and the steamer's side.
    c.beginPath();
    c.rect(0.f, 0.f, kW, kH);
    c.fillLinear(0.f, 0.f, 0.f, kH, t.background, mix(t.background, t.body, 0.3f));
    c.beginPath();
    for (int i = 0; i < 8; ++i) addDot(c, 900.f + 110.f * hash01(i + 1100), 14.f + 140.f * hash01(i + 1110));
    c.stroke(shade(t.neutral, 0.3f), 2.4f);
    c.beginPath();
    addHull(c);
    c.fillLinear(0.f, kDeck, 0.f, kH, mix(t.panel, t.body, 0.55f), mix(t.background, t.body, 0.6f));

    // ---- the plating: butts (blue: rate) and seams (green: bits) ----
    // The paint has worn off where she meets the water, so the plates show in a band round the
    // waterline. Strakes are counted from the waterline, so the band holds still as the
    // plates resize.
    {
        const float bandTop = std::fmax(waterMid - 130.f, kDeck + 30.f), bandBot = std::fmin(waterMid + 120.f, kH);
        c.save();
        c.clip(0.f, bandTop, kBow, bandBot - bandTop);
        const int below = int((bandBot - waterMid) / plateH) + 1, above = int((waterMid - bandTop) / plateH) + 1;
        // At full rate there are no butts, and at full bits no seams: the grid fades out as
        // each comes near off, so a clean setting draws a clean hull.
        const float buttShow = sat((4.f * hold - 6.f) / 20.f);
        const float seamShow = sat((1.f - bitsN) * 6.f);
        // Seams, one line per strake; jitter (R2 green) buckles each plate's stretch.
        const bool seamTouched = isTouched(in, 1, 0) || isTouched(in, 1, 1);
        if (seamShow > 0.05f || in.altRow || seamTouched) {
            const Color seamCol = mainRow ? (seamTouched ? hueColor(1) : shade(hueColor(1), 0.25f + 0.5f * seamShow))
                                          : hueDim(1);
            c.beginPath();
            for (int r = -above; r <= below; ++r) {
                const float y = waterMid + plateH * float(r);
                int col = 0;
                for (float x = 0.f; x < kBow; x += plateW, ++col) {
                    const float buckle = jitter * plateH * 0.4f * (hash01((r + 64) * 131 + col) - 0.5f);
                    if (col == 0) c.moveTo(x, y + buckle);
                    else c.lineTo(x, y + buckle);
                    c.lineTo(std::fmin(x + plateW, kBow), y + buckle);
                }
            }
            c.stroke(seamCol, seamTouched ? stroke::kLine : stroke::kHair * 1.3f, Cap::Butt, Join::Miter);
        }
        // Butts, staggered strake by strake.
        const bool buttTouched = isTouched(in, 0, 0);
        if (buttShow > 0.05f || buttTouched) {
            const Color buttCol = mainRow ? (buttTouched ? hueColor(0) : shade(hueColor(0), 0.25f + 0.53f * buttShow))
                                          : shade(t.neutral, 0.4f);
            c.beginPath();
            for (int r = -above; r < below; ++r) {
                const float y = waterMid + plateH * float(r);
                const float off = (r & 1) ? plateW * 0.5f : 0.f;
                for (float x = off; x < kBow; x += plateW) {
                    c.moveTo(x, y + 3.f);
                    c.lineTo(x, y + plateH - 3.f);
                }
            }
            c.stroke(buttCol, buttTouched ? stroke::kLine : stroke::kHair * 1.3f, Cap::Butt);
        }
        c.restore();
        // Where the paint ends, ragged.
        c.beginPath();
        for (int i = 0; i <= 24; ++i) {
            const float x = kBow * float(i) / 24.f;
            const float y = bandTop + 5.f * (hash01(i + 1400) - 0.5f);
            if (i == 0) c.moveTo(x, y);
            else c.lineTo(x, y);
        }
        c.stroke(shade(t.neutral, 0.35f), stroke::kHair * 1.4f);
    }
    // The deck edge and the bow.
    c.beginPath();
    addHull(c);
    c.stroke(shade(t.neutral, 0.7f), stroke::kLine);
    // A rubbing strake and portholes along the top.
    c.beginPath();
    for (int i = 0; i < 6; ++i) {
        const float x = 90.f + 130.f * float(i);
        c.circle(x, deckY(x) + 28.f, 7.f);
    }
    c.stroke(shade(t.neutral, 0.55f), stroke::kHair * 1.4f);

    // ---- on deck (R2 blue: kind) ----
    {
        const Color col = tint(in, 0, 1, shade(t.neutral, 0.45f));
        const float w = in.altRow ? lineFor(in, 0, 1) : stroke::kHair * 1.6f;
        const int k = clamp(int(kind + 0.5f), 0, 2);
        c.beginPath();
        addDeckThing(c, k, 560.f, deckY(560.f));
        c.stroke(col, w);
    }

    // ---- barnacles (white: wear) ----
    float bx[kBarnacles], by[kBarnacles], br[kBarnacles];
    int bs[kBarnacles];
    const int crust = 6 + int(wear * float(kBarnacles - 6));
    const float sizes[3] = {6.f * (0.7f + 0.5f * wear), 9.f * (0.7f + 0.5f * wear), 13.f * (0.7f + 0.5f * wear)};
    for (int i = 0; i < kBarnacles; ++i) {
        // Thickest round the waterline, thinning upwards; never on the bow's curve.
        const float u = hash01(i * 3 + 1200), v = hash01(i * 3 + 1201);
        bx[i] = 24.f + (kBow - 60.f) * u;
        by[i] = waterMid - 70.f + 190.f * v * v;
        bs[i] = int(hash01(i * 3 + 1202) * 2.99f);
        br[i] = sizes[bs[i]];
    }
    {
        const Color col = mainRow ? hueColor(2) : shade(t.neutral, 0.55f);
        const float w = mainRow ? lineFor(in, 2, 0) * 0.8f : stroke::kHair * 1.4f;
        // Solid mounds under the shells: three sizes, one stroke each.
        for (int s = 0; s < 3; ++s) {
            bool any = false;
            c.beginPath();
            for (int i = 0; i < crust; ++i) {
                if (bs[i] != s) continue;
                c.moveTo(bx[i] - br[i] * 0.42f, by[i] - br[i] * 0.4f);
                c.lineTo(bx[i] + br[i] * 0.42f, by[i] - br[i] * 0.4f);
                any = true;
            }
            if (any) c.stroke(shade(col, 0.32f), sizes[s] * 0.82f);
        }
        c.beginPath();
        for (int i = 0; i < crust; ++i) {
            const float x = bx[i], y = by[i], r = br[i];
            // A cone with its opening on top.
            c.moveTo(x - r, y);
            c.quadTo(x - r * 0.7f, y - r * 0.9f, x - r * 0.32f, y - r);
            c.lineTo(x + r * 0.32f, y - r);
            c.quadTo(x + r * 0.7f, y - r * 0.9f, x + r, y);
            c.moveTo(x - r * 0.18f, y - r * 0.72f);
            c.lineTo(x + r * 0.18f, y - r * 0.72f);
        }
        c.stroke(col, w);
    }
    // A crackle flashes on one of them.
    {
        // A new crackle (the level jumps) moves the flash to another barnacle; it stays there
        // while that crackle dies away.
        const float crack = sounding ? sat(l.v[kLiveCrackle]) : 0.f;
        if (crack > st.lastCrackle + 0.02f) st.crackleAt = (st.crackleAt * 37 + 11) % 997;
        st.lastCrackle = crack;
        if (crack > 0.05f && crust > 0) {
            const int i = st.crackleAt % crust;
            const float x = bx[i], y = by[i] - br[i];
            glow(c, x, y, 1.f, 10.f + 26.f * crack, t.neutral.alpha(0.6f * crack));
            c.beginPath();
            for (int k = 0; k < 6; ++k) {
                const float a = kTau * float(k) / 6.f;
                c.moveTo(x + 5.f * std::cos(a), y + 5.f * std::sin(a));
                c.lineTo(x + (8.f + 16.f * crack) * std::cos(a), y + (8.f + 16.f * crack) * std::sin(a));
            }
            c.stroke(t.neutral, stroke::kHair * 1.4f);
        }
    }

    // ---- the water: the recent output, its body clouded by the filter (R2 white) ----
    const int n = 128;
    float wy[n];
    for (int i = 0; i < n; ++i) wy[i] = waterMid - kAmp * clamp(l.scope[i], -1.f, 1.f);
    {
        const float murk = 1.f - filter;
        const Color clear = mix(t.background, t.body, 0.45f);
        const Color cloud = in.altRow ? hueDim(2) : mix(t.body, t.neutral, 0.35f);
        const Color top = mix(clear, cloud, (in.altRow ? 0.75f : 0.5f) * murk);
        c.beginPath();
        c.moveTo(0.f, kH);
        for (int i = 0; i < n; ++i) c.lineTo(kW * float(i) / float(n - 1), wy[i]);
        c.lineTo(kW, kH);
        c.closePath();
        c.fillLinear(0.f, waterMid - kAmp, 0.f, kH, top.alpha(0.72f + 0.2f * murk), t.background.alpha(0.9f));
    }
    // Bubbles of noise rising through it.
    if (noise > 0.01f) {
        const int m = 4 + int(noise * 40.f);
        c.beginPath();
        for (int k = 0; k < m; ++k) {
            const float x = 30.f + 960.f * hash01(k + 1300);
            const float rise = fract(hash01(k + 1310) + st.bubbles.frac() * (0.6f + 0.8f * hash01(k + 1320)));
            const float y = kH - 10.f - (kH - waterMid - 6.f) * rise;
            addDot(c, x + 3.f * std::sin(rise * 9.f + float(k)), y);
        }
        c.stroke(shade(t.neutral, 0.35f + 0.4f * noise), 3.f);
    }
    // The waterline itself.
    c.beginPath();
    for (int i = 0; i < n; ++i) {
        const float x = kW * float(i) / float(n - 1);
        if (i == 0) c.moveTo(x, wy[i]);
        else c.lineTo(x, wy[i]);
    }
    c.stroke(t.neutral, stroke::kLine);

    // ---- the load line (orange: mix) ----
    {
        const Color col = mainRow ? hueColor(3) : shade(t.neutral, 0.55f);
        const float w = mainRow ? lineFor(in, 3, 0) : stroke::kLine;
        const float x = 700.f, y = waterMid;
        c.beginPath();
        c.circle(x, y, 18.f);
        c.moveTo(x - 30.f, y);
        c.lineTo(x + 30.f, y);
        // The draught marks beside it.
        for (int k = -3; k <= 3; ++k) {
            c.moveTo(x + 46.f, y + 22.f * float(k));
            c.lineTo(x + 46.f + (k == 0 ? 22.f : 12.f), y + 22.f * float(k));
        }
        c.stroke(col, w);
    }

    // ---- the grille over the bow (R2 orange: gate) ----
    if (in.altRow || gate > 0.01f) {
        const Color col = tint(in, 3, 1, shade(t.neutral, 0.4f));
        const float w = in.altRow ? lineFor(in, 3, 1) : stroke::kHair * 1.4f;
        const float shut = sounding ? sat(l.v[kLiveGate]) : 0.f;
        const float len = 20.f + 140.f * gate;                 // a harder gate reaches deeper
        const float top = 90.f;
        const float drop = (waterMid - top + 40.f) * shut;    // lowered into the water as it shuts
        const float x0 = 962.f, x1 = 1010.f;
        c.beginPath();
        c.moveTo(x0 - 6.f, 70.f);
        c.lineTo(x1 + 6.f, 70.f);
        c.moveTo((x0 + x1) * 0.5f, 70.f);
        c.lineTo((x0 + x1) * 0.5f, top + drop);
        for (int k = 0; k <= 4; ++k) {
            const float x = x0 + (x1 - x0) * float(k) / 4.f;
            c.moveTo(x, top + drop);
            c.lineTo(x, top + drop + len);
        }
        c.moveTo(x0, top + drop);
        c.lineTo(x1, top + drop);
        c.moveTo(x0, top + drop + len * 0.5f);
        c.lineTo(x1, top + drop + len * 0.5f);
        c.stroke(col, w);
    }

    c.restore();
}

}  // namespace nr
