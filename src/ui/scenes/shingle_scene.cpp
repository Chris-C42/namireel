// SPDX-License-Identifier: GPL-3.0-or-later
// nami.shingle, page 0 (KIT): a shingle beach at dusk. Sixteen pebbles lie on it, one for
// each pad, and each jumps when its pad is hit.
//
//   blue    tune      a gull: it flies higher as the kit is tuned up
//   green   decay     a stone skimmed out to sea: the longer the drums ring, the more times
//                     it skips
//   white   tone      the lighthouse on the point: how far its beam reaches
//   orange  punch     a bonfire on the beach: taller flames, and more sparks on each hit
// R2 row:
//   blue    kit       what stands on the far end of the beach: a marker post (clean), a beach
//                     hut (boxy), a radio mast (electro), a dune with marram grass (dusty)
//   green   snap      grit among the pebbles, and how much of it the hits throw up
//   white   spread    two groyne posts: how wide the pebbles are spread between them
//   orange  volume    how far the firelight reaches across the shingle
// Live: each pebble's height is its pad's envelope (LiveState::v[0..15]); the surf on the
// shingle is the recent output (scope); the skimmed stone flies out after each hit and lands
// as the last pad's envelope dies; the gull's wings beat while the kit plays.
#include <cmath>

#include "ui/scene.h"
#include "ui/scenes/scene_util.h"

namespace nr {

namespace {

using namespace scenes;

const float kW = 1024.f, kH = 512.f;
const float kHorizon = 168.f;
const float kSurf = 300.f;           // where the waves break on the shingle
const float kBack = 368.f, kFront = 450.f;   // the two rows of pebbles (resting tops)
const float kFireX = 908.f, kFireY = 444.f;

// Shingle's parameters (engines/inst/shingle.h).
const int kTune = 0, kDecay = 1, kTone = 2, kPunch = 3, kKit = 4, kSnap = 5, kSpread = 6, kVolume = 7;
const int kPads = 16, kFirstNote = 36;

// Each pad's pebble: half width, half height, tilt, and how it sits (pads in note order).
struct Pebble {
    float rx, ry, tilt;
};
const Pebble kPebbles[kPads] = {
    {31.f, 22.f, 0.05f},  {29.f, 13.f, -0.08f}, {13.f, 9.f, 0.2f},   {18.f, 9.f, -0.15f},   // kick snare ch oh
    {20.f, 15.f, 0.3f},   {27.f, 19.f, -0.1f},  {21.f, 15.f, 0.12f}, {16.f, 7.f, 0.25f},    // clap low-tom high-tom rim
    {27.f, 19.f, -0.06f}, {25.f, 12.f, 0.1f},   {17.f, 14.f, -0.35f}, {11.f, 8.f, 0.f},     // kick2 snare2 cowbell shaker
    {21.f, 16.f, 0.15f},  {22.f, 6.f, -0.12f},  {17.f, 11.f, 0.2f},   {27.f, 8.f, -0.04f}}; // conga clave tamb cymbal
// Where each pad sits in the stereo field (shingle.cpp's kPadPan), so spread moves them.
const float kPan[kPads] = {0.f, -0.08f, 0.35f, 0.45f, -0.22f, -0.5f, 0.3f, -0.35f,
                           0.f, 0.1f,   0.5f,  0.6f,  -0.4f,  0.4f, -0.55f, -0.3f};

struct State {
    Phase wings, flame;
};
State& state() {
    static State s;
    return s;
}

// A pebble's resting place: bank one in front, bank two behind, both nudged by spread.
void pebbleAt(int pad, float spread, float& x, float& y, float& scale) {
    const bool front = pad < 8;
    const int i = pad & 7;
    scale = front ? 1.f : 0.8f;
    x = front ? 92.f + 98.f * float(i) : 134.f + 86.f * float(i);
    x += kPan[pad] * spread * 70.f;
    y = front ? kFront : kBack;
}

// Seabird: two arched wings; `beat` -1..1 is the wingbeat.
void addGull(Canvas& c, float x, float y, float span, float beat) {
    const float tipY = -0.18f * span * beat, arch = -0.32f * span + 0.12f * span * beat;
    c.moveTo(x - span, y + tipY);
    c.quadTo(x - span * 0.5f, y + arch, x, y + 2.f);
    c.quadTo(x + span * 0.5f, y + arch, x + span, y + tipY);
}

// What stands on the beach's far end, by kit. Drawn round its foot at (x, y).
void drawKitMark(Canvas& c, int kit, float x, float y, Color col, float width, float blink) {
    const Theme& t = theme();
    c.beginPath();
    switch (kit) {
    case 0:   // clean: a marker post with a topmark
        c.moveTo(x, y);
        c.lineTo(x, y - 58.f);
        c.moveTo(x - 9.f, y - 58.f);
        c.lineTo(x + 9.f, y - 58.f);
        c.lineTo(x, y - 72.f);
        c.closePath();
        c.stroke(col, width);
        break;
    case 1:   // boxy: a beach hut
        c.moveTo(x - 24.f, y);
        c.lineTo(x - 24.f, y - 36.f);
        c.lineTo(x, y - 52.f);
        c.lineTo(x + 24.f, y - 36.f);
        c.lineTo(x + 24.f, y);
        c.moveTo(x - 8.f, y);
        c.lineTo(x - 8.f, y - 22.f);
        c.lineTo(x + 8.f, y - 22.f);
        c.lineTo(x + 8.f, y);
        c.stroke(col, width);
        break;
    case 2:   // electro: a radio mast with stays and a light that blinks with the hits
        c.moveTo(x - 14.f, y);
        c.lineTo(x, y - 74.f);
        c.lineTo(x + 14.f, y);
        c.moveTo(x - 9.f, y - 25.f);
        c.lineTo(x + 9.f, y - 25.f);
        c.moveTo(x - 5.f, y - 50.f);
        c.lineTo(x + 5.f, y - 50.f);
        c.moveTo(x, y - 74.f);
        c.lineTo(x - 34.f, y);
        c.moveTo(x, y - 74.f);
        c.lineTo(x + 34.f, y);
        c.stroke(col, width);
        if (blink > 0.f) glow(c, x, y - 78.f, 2.f, 18.f, t.neutral.alpha(0.5f * blink));
        c.fillCircle(x, y - 78.f, 4.f, blink > 0.f ? t.neutral : col);
        break;
    default:  // dusty: a dune with marram grass
        c.moveTo(x - 48.f, y);
        c.quadTo(x - 10.f, y - 40.f, x + 42.f, y);
        for (int k = 0; k < 5; ++k) {
            const float gx = x - 22.f + 10.f * float(k), gy = y - 24.f + std::fabs(float(k) - 2.f) * 3.f;
            c.moveTo(gx, gy);
            c.quadTo(gx + 1.f, gy - 14.f, gx + 7.f - 3.f * float(k), gy - 24.f);
        }
        c.stroke(col, width);
        break;
    }
}

}  // namespace

void drawShingleScene(Canvas& c, const SceneInput& in) {
    const Theme& t = theme();
    const LiveState& l = *in.live;
    State& st = state();
    const int base = in.page * 8;
    const float tune = pv(in, base + kTune), decay = pv(in, base + kDecay), tone = pv(in, base + kTone);
    const float punch = pv(in, base + kPunch);
    const int kit = stepOf(pv(in, base + kKit), 4);
    const float snap = pv(in, base + kSnap), spread = pv(in, base + kSpread), volume = pv(in, base + kVolume);
    const bool mainRow = !in.altRow;
    const float act = activity(l);
    float env[kPads];
    float hits = 0.f;
    for (int p = 0; p < kPads; ++p) {
        env[p] = sat(l.v[p]);
        hits = std::fmax(hits, env[p]);
    }
    const bool sounding = hits > 0.f || l.level > 0.f;

    st.wings.advance(in.dt, sounding ? 2.2f : 0.f);
    st.flame.advance(in.dt, sounding ? 1.5f + 3.f * act : 0.f);

    c.save();
    fitBox(c, in.area, kW, kH);

    // Dusk sky, the sea, and the far point with its lighthouse.
    c.beginPath();
    c.rect(0.f, 0.f, kW, kHorizon);
    c.fillLinear(0.f, 0.f, 0.f, kHorizon, t.background, mix(t.background, t.body, 0.45f));
    c.beginPath();
    c.rect(0.f, kHorizon, kW, kSurf - kHorizon);
    c.fillLinear(0.f, kHorizon, 0.f, kSurf, mix(t.background, t.body, 0.32f), mix(t.background, t.body, 0.12f));
    c.beginPath();
    for (int i = 0; i < 12; ++i) addDot(c, 30.f + 960.f * hash01(i + 300), 16.f + 110.f * hash01(i + 320));
    c.stroke(shade(t.neutral, 0.3f), 2.4f);
    c.beginPath();
    c.moveTo(808.f, kHorizon + 1.f);
    c.quadTo(850.f, kHorizon - 16.f, 900.f, kHorizon - 18.f);
    c.lineTo(kW, kHorizon - 24.f);
    c.lineTo(kW, kHorizon + 1.f);
    c.closePath();
    c.fill(mix(t.background, t.body, 0.8f));
    // The horizon, and lines of swell coming in.
    c.beginPath();
    c.moveTo(0.f, kHorizon);
    c.lineTo(808.f, kHorizon);
    for (int k = 0; k < 4; ++k) {
        const float y = kHorizon + 20.f + 24.f * float(k) * (1.f + 0.25f * float(k));
        for (int j = 0; j < 5; ++j) {
            const float xa = 20.f + 200.f * float(j) + 90.f * hash01(k * 9 + j + 400);
            c.moveTo(xa, y);
            c.lineTo(xa + 50.f + 30.f * float(k), y);
        }
    }
    c.stroke(shade(t.neutral, 0.26f), stroke::kHair);

    // ---- the lighthouse (white: tone): its beam reaches further as the tone brightens ----
    {
        const float lx = 930.f, ly = kHorizon - 78.f;
        const Color col = mainRow ? hueColor(2) : shade(t.neutral, 0.6f);
        const float w = mainRow ? lineFor(in, 2, 0) : stroke::kLine;
        const float len = 70.f + 560.f * tone;
        const float a = (mainRow ? 0.18f + 0.28f * tone : 0.1f) + 0.12f * act;
        c.beginPath();
        c.moveTo(lx, ly - 3.f);
        c.lineTo(lx - len, ly - 6.f - 0.05f * len);
        c.lineTo(lx - len, ly + 6.f + 0.07f * len);
        c.lineTo(lx, ly + 3.f);
        c.closePath();
        c.fillLinear(lx, ly, lx - len, ly, col.alpha(a), col.alpha(0.f));
        c.beginPath();
        c.moveTo(lx - 10.f, kHorizon - 20.f);
        c.lineTo(lx - 6.f, ly + 8.f);
        c.lineTo(lx + 6.f, ly + 8.f);
        c.lineTo(lx + 10.f, kHorizon - 20.f);
        c.closePath();
        c.fill(t.panel);
        c.stroke(col, w);
        glow(c, lx, ly, 2.f, 16.f + 20.f * tone, col.alpha(0.4f * (0.4f + 0.6f * tone)));
        c.fillRoundedRect(lx - 5.f, ly - 5.f, 10.f, 11.f, 2.f, col);
        c.beginPath();
        c.moveTo(lx - 8.f, ly - 6.f);
        c.lineTo(lx, ly - 13.f);
        c.lineTo(lx + 8.f, ly - 6.f);
        c.stroke(col, w * 0.8f);
    }

    // ---- the gull (blue: tune): higher for a higher kit ----
    {
        const Color col = mainRow ? hueColor(0) : shade(t.neutral, 0.6f);
        const float gy = lerp(kHorizon + 30.f, 46.f, tune);
        const float beat = sounding ? std::sin(st.wings.frac() * kTau) : 0.3f;
        c.beginPath();
        addGull(c, 330.f, gy, 30.f, beat);
        c.stroke(col, mainRow ? lineFor(in, 0, 0) + 0.5f : stroke::kLine);
    }

    // ---- what stands at the far end of the beach (R2 blue: kit) ----
    drawKitMark(c, kit, 64.f, kSurf + 8.f, tint(in, 0, 1, shade(t.neutral, 0.42f)),
                in.altRow ? lineFor(in, 0, 1) : stroke::kHair * 1.6f, sounding ? hits : 0.f);

    // ---- the skimmed stone's path (green: decay): more skips the longer the kit rings ----
    {
        const Color col = mainRow ? hueColor(1) : shade(t.neutral, 0.55f);
        const float w = mainRow ? lineFor(in, 1, 0) : stroke::kHair * 1.6f;
        const int skips = 2 + int(decay * 9.f + 0.5f);
        const float x0 = 196.f, y0 = kSurf + 22.f, x1 = 720.f, y1 = kHorizon + 12.f;
        float px[13], py[13];
        for (int k = 0; k <= skips; ++k) {
            const float f = (1.f - std::pow(0.8f, float(k))) / (1.f - std::pow(0.8f, 11.f));
            px[k] = x0 + (x1 - x0) * f;
            py[k] = y0 + (y1 - y0) * f;
        }
        c.beginPath();
        for (int k = 0; k < skips; ++k) {
            const float h = 0.3f * (px[k + 1] - px[k]);
            if (k == 0) c.moveTo(px[0], py[0]);
            else c.moveTo(px[k], py[k]);
            c.quadTo((px[k] + px[k + 1]) * 0.5f, std::fmin(py[k], py[k + 1]) - h, px[k + 1], py[k + 1]);
        }
        c.stroke(mix(t.background, col, mainRow ? 0.55f : 0.5f), stroke::kHair * 1.4f);
        // A ring where it touched the water each time.
        c.beginPath();
        for (int k = 1; k <= skips; ++k) {
            const float f = float(k) / 11.f;
            const float rx = 13.f * (1.f - 0.6f * f);
            c.ellipse(px[k], py[k], rx, rx * 0.28f);
        }
        c.stroke(col, w);
        // The stone itself flies out after each hit, landing as the last pad's sound dies.
        const int last = int(l.lastNote) - kFirstNote;
        const float e = last >= 0 && last < kPads ? env[last] : 0.f;
        if (e > 0.01f) {
            const float pos = (1.f - std::sqrt(e)) * float(skips);
            int k = int(pos);
            if (k >= skips) k = skips - 1;
            const float f = pos - float(k);
            const float h = 0.3f * (px[k + 1] - px[k]);
            const float mx = (px[k] + px[k + 1]) * 0.5f, my = std::fmin(py[k], py[k + 1]) - h;
            const float u = 1.f - f;
            const float sx = u * u * px[k] + 2.f * u * f * mx + f * f * px[k + 1];
            const float sy = u * u * py[k] + 2.f * u * f * my + f * f * py[k + 1];
            c.fillCircle(sx, sy, 5.f * (1.f - 0.4f * pos / 11.f), col);
        }
    }

    // ---- the surf on the shingle: the recent output ----
    {
        const int n = 64;
        const float amp = 26.f;
        c.beginPath();
        for (int i = 0; i <= n; ++i) {
            const float u = float(i) / float(n);
            const float y = kSurf - 4.f - amp * 0.45f * scopeLerp(l, u);
            if (i == 0) c.moveTo(kW * u, y);
            else c.lineTo(kW * u, y);
        }
        c.stroke(shade(t.neutral, 0.4f), stroke::kHair * 1.4f);
        // The beach in front of it.
        c.beginPath();
        c.moveTo(0.f, kH);
        for (int i = 0; i <= n; ++i) {
            const float u = float(i) / float(n);
            c.lineTo(kW * u, kSurf + 6.f - amp * scopeLerp(l, u));
        }
        c.lineTo(kW, kH);
        c.closePath();
        c.fillLinear(0.f, kSurf, 0.f, kH, mix(t.background, t.body, 0.5f), mix(t.background, t.panel, 0.7f));
        c.beginPath();
        for (int i = 0; i <= n; ++i) {
            const float u = float(i) / float(n);
            const float y = kSurf + 6.f - amp * scopeLerp(l, u);
            if (i == 0) c.moveTo(kW * u, y);
            else c.lineTo(kW * u, y);
        }
        c.stroke(t.neutral, stroke::kLine);
    }

    // ---- firelight (R2 orange: volume) ----
    {
        const float reach = 60.f + 300.f * volume;
        const Color col = in.altRow ? hueDim(3) : hueColor(3);
        const float a = in.altRow ? (isTouched(in, 3, 1) ? 0.38f : 0.26f) : 0.1f + 0.1f * punch;
        glowEllipse(c, kFireX, kFireY + 4.f, reach, reach * 0.3f, col.alpha(a * (0.8f + 0.2f * act)));
    }

    // ---- grit among the pebbles (R2 green: snap) ----
    {
        const Color col = tint(in, 1, 1, shade(t.neutral, 0.28f));
        const int n = 12 + int(snap * 150.f);
        c.beginPath();
        for (int i = 0; i < n; ++i) {
            const float x = 20.f + 984.f * hash01(i * 3 + 500);
            const float row = hash01(i * 3 + 501);
            const float y = kSurf + 26.f + (kH - kSurf - 34.f) * row;
            if (x > kFireX - 50.f && y > kFireY - 40.f) continue;   // not in the fire
            // Hits throw it up a little.
            const float jump = sounding ? 6.f * snap * hits * hash01(i * 3 + 502) : 0.f;
            addDot(c, x, y - jump);
        }
        c.stroke(col, in.altRow ? (isTouched(in, 1, 1) ? 4.5f : 3.2f) : 2.6f);
    }

    // ---- groyne posts (R2 white: spread) ----
    {
        const Color col = tint(in, 2, 1, shade(t.neutral, 0.4f));
        const float w = in.altRow ? lineFor(in, 2, 1) : stroke::kHair * 1.6f;
        const float half = 120.f + 330.f * spread;
        for (int s = -1; s <= 1; s += 2) {
            const float x = 470.f + float(s) * half;
            c.beginPath();
            c.roundedRect(x - 7.f, kSurf + 2.f, 14.f, 56.f, 3.f);
            c.fill(mix(t.background, col, 0.35f));
            c.stroke(col, w);
        }
    }

    // ---- the pebbles: shadows, bodies, outlines ----
    {
        float px[kPads], py[kPads], ps[kPads], lift[kPads];
        for (int p = 0; p < kPads; ++p) {
            pebbleAt(p, spread, px[p], py[p], ps[p]);
            // Drums die fast; a gentle curve lets a pebble settle for as long as it can be heard.
            lift[p] = env[p] > 0.f ? (p < 8 ? 60.f : 46.f) * std::pow(env[p], 0.4f) : 0.f;
        }
        // Shadows stay on the shingle as the pebbles jump, shrinking.
        c.beginPath();
        for (int p = 0; p < kPads; ++p) {
            const float half = kPebbles[p].rx * ps[p] * (1.f - 0.4f * sat(lift[p] / 60.f)) - 4.f;
            c.moveTo(px[p] - half, py[p] + 3.f);
            c.lineTo(px[p] + half, py[p] + 3.f);
        }
        c.stroke(mix(t.background, t.body, 0.35f), 8.f);
        // Bodies, back row first; each a soft, lit stone.
        for (int pass = 0; pass < 2; ++pass) {
            for (int p = pass == 0 ? 8 : 0; p < (pass == 0 ? 16 : 8); ++p) {
                const Pebble& pb = kPebbles[p];
                const float rx = pb.rx * ps[p], ry = pb.ry * ps[p];
                const float cy = py[p] - ry - lift[p];
                const float e = std::sqrt(env[p]);
                if (env[p] > 0.01f) glow(c, px[p], cy, ry, ry + 28.f, t.neutral.alpha(0.32f * e));
                c.save();
                c.translate(px[p], cy);
                c.rotate(pb.tilt);
                c.beginPath();
                c.ellipse(0.f, 0.f, rx, ry);
                const Color hi = mix(mix(t.panel, t.neutral, 0.32f), t.neutral, 0.55f * e);
                const Color lo = mix(mix(t.background, t.body, 0.6f), mix(t.body, t.neutral, 0.4f), e);
                c.fillRadial(-rx * 0.3f, -ry * 0.4f, 1.f, rx * 1.3f, hi, lo);
                c.restore();
            }
        }
        // Outlines: lit pebbles bright, the rest quiet. One stroke each.
        for (int lit = 0; lit < 2; ++lit) {
            bool any = false;
            c.beginPath();
            for (int p = 0; p < kPads; ++p) {
                if ((env[p] > 0.01f) != (lit == 1)) continue;
                const Pebble& pb = kPebbles[p];
                c.save();
                c.translate(px[p], py[p] - pb.ry * ps[p] - lift[p]);
                c.rotate(pb.tilt);
                c.ellipse(0.f, 0.f, pb.rx * ps[p], pb.ry * ps[p]);
                c.restore();
                any = true;
            }
            if (any) c.stroke(lit ? t.neutral : shade(t.neutral, 0.5f), lit ? stroke::kLine : stroke::kHair * 1.4f);
        }
    }

    // ---- the bonfire (orange: punch) ----
    {
        const Color col = mainRow ? hueColor(3) : shade(t.neutral, 0.55f);
        const float w = mainRow ? lineFor(in, 3, 0) : stroke::kLine;
        // Driftwood logs.
        c.beginPath();
        c.moveTo(kFireX - 34.f, kFireY + 6.f);
        c.lineTo(kFireX + 26.f, kFireY - 8.f);
        c.moveTo(kFireX + 34.f, kFireY + 6.f);
        c.lineTo(kFireX - 26.f, kFireY - 8.f);
        c.stroke(shade(t.neutral, 0.5f), 6.f);
        // Flames: three tongues, taller with punch; they leap on each hit.
        const float fl = st.flame.frac() * kTau;
        const float h = 18.f + 70.f * punch * (0.8f + 0.35f * hits);
        // Each tongue is a teardrop: a round belly low down, drawn up to a curling tip.
        c.beginPath();
        c.moveTo(kFireX - 26.f, kFireY - 4.f);
        static const float kTongue[3][3] = {{-12.f, 0.66f, 0.f}, {2.f, 1.f, 2.1f}, {15.f, 0.58f, 4.2f}};
        for (int k = 0; k < 3; ++k) {
            const float th = h * kTongue[k][1];
            const float bx = kFireX + kTongue[k][0];
            const float tx = bx + 5.f * std::sin(fl + kTongue[k][2]) + 3.f;
            const float wide = 8.f + 5.f * punch;
            c.cubicTo(bx - wide * 1.4f, kFireY - th * 0.2f, bx - wide * 0.6f, kFireY - th * 0.75f, tx, kFireY - 4.f - th);
            c.cubicTo(bx + wide * 0.2f, kFireY - th * 0.65f, bx + wide * 1.3f, kFireY - th * 0.35f, bx + wide * 0.8f,
                      kFireY - 6.f);
        }
        c.lineTo(kFireX + 26.f, kFireY - 4.f);
        c.closePath();
        c.fill(mix(t.background, col, 0.45f));
        c.stroke(col, w);
        // Sparks thrown up by the hits.
        if (sounding && punch > 0.02f) {
            const int n = int(3.f + 14.f * punch * hits);
            c.beginPath();
            for (int k = 0; k < n; ++k) {
                const float r = hash01(k + 700);
                const float rise = fract(r + st.flame.frac() * (0.6f + 0.6f * hash01(k + 710)));
                addDot(c, kFireX - 20.f + 40.f * hash01(k + 720) + 10.f * std::sin(rise * 6.f + float(k)),
                       kFireY - 10.f - h - 70.f * rise * punch);
            }
            c.stroke(col, 3.f);
        }
    }

    c.restore();
}

}  // namespace nr
