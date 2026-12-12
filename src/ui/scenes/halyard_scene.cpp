// SPDX-License-Identifier: GPL-3.0-or-later
// nami.halyard, page 0 (ENGINE): a yacht on its mooring at night, its halyard twanging.
//
//   blue    pluck     the plectrum on the halyard: a round thumb halfway up the rope for a
//                     soft pluck, a sharp pick down by the cleat for a hard one
//   green   decay     the pennant at the masthead: the longer the string rings, the longer it
//                     streams; it droops as the string loses energy
//   white   tone      the anchor light: how far it shines
//   orange  body      the hull: from a light boat to a long, deep-keeled yacht; it sends
//                     rings across the water while it sounds
// R2 row:
//   blue    strings   a second halyard: coiled on deck for one string, run up beside the first
//                     for a detuned pair, and moved down to the spreader for the octave
//   green   stretch   a ship's bell on the mast: the stiffer and more bell-like, the bigger
//   white   mute      a damper pad by the rope: its length, and it closes on the rope when a
//                     muted note is let go
//   orange  drive     chop round the hull
// Live: the halyard's shape is one period of the string (LiveState::scope) with its mirror
// image, so it blurs like a vibrating rope; the pennant flutters with the string's energy
// (v[0]) and droops with its damping (v[2]); a porthole is lit for each sounding voice.
#include <cmath>

#include "ui/scene.h"
#include "ui/scenes/scene_util.h"

namespace nr {

namespace {

using namespace scenes;

const float kW = 1024.f, kH = 512.f;
const float kWater = 426.f;            // the waterline
const float kDeck = 396.f;             // the deck at the mast
const float kMastX = 400.f, kMastTop = 74.f;
const float kTopX = 407.f, kTopY = 84.f;      // where the halyard leaves the masthead sheave
const float kCleatX = 648.f, kCleatY = 393.f;  // where it is made fast on deck
const float kRopeAmp = 40.f;           // the largest swing drawn
const float kHullX = 500.f;            // the hull's middle

// Halyard's parameters and live values (engines/inst/halyard.h).
const int kPluck = 0, kDecay = 1, kTone = 2, kBody = 3, kStrings = 4, kStretch = 5, kMute = 6, kDrive = 7;
const int kLiveEnergy = 0, kLivePick = 1, kLiveDamping = 2, kLiveBody = 3;
const float kPickSoft = 0.45f, kPickHard = 0.07f;   // fraction of the rope from the cleat

struct State {
    Phase flutter, ring, sway;
};
State& state() {
    static State s;
    return s;
}

// The rope's frame: its rest line from the sheave (s = 0) to the cleat (s = 1), and the
// normal it swings along (pointing away from the mast).
struct Rope {
    float ax, ay, bx, by;   // ends
    float ux, uy, nx, ny;   // along, across
    float len;
    void set(float x0, float y0, float x1, float y1) {
        ax = x0; ay = y0; bx = x1; by = y1;
        const float dx = x1 - x0, dy = y1 - y0;
        len = std::sqrt(dx * dx + dy * dy);
        ux = dx / len; uy = dy / len;
        nx = uy; ny = -ux;
    }
};

// Ends are tied, so the swing tapers to nothing over the last few percent at each end.
float ropeTaper(float s) { return smoothstep01(s / 0.07f) * smoothstep01((1.f - s) / 0.07f); }

// The plectrum as a convex outline: a round back and, for a hard pick, a point. tipX, tipY is
// where the point touches; ox, oy points away from the rope; sharp 0..1.
void addPlectrum(Canvas& c, float tipX, float tipY, float ox, float oy, float sharp) {
    const float r = 12.f;
    const float d = r + 2.f + 16.f * sharp;          // tip to the centre of the round back
    const float cx = tipX + ox * d, cy = tipY + oy * d;
    // Where lines from the tip touch the back.
    const float phi = std::acos(sat(r / d));
    const float base = std::atan2(-oy, -ox);         // the direction from the centre to the tip
    c.moveTo(tipX, tipY);
    const int n = 12;
    for (int i = 0; i <= n; ++i) {
        const float a = base + phi + (kTau - 2.f * phi) * float(i) / float(n);
        c.lineTo(cx + r * std::cos(a), cy + r * std::sin(a));
    }
    c.closePath();
}

// A ship's bell hanging from (x, y), size 0..1, swinging by `swing` radians.
void drawBell(Canvas& c, float x, float y, float size, float swing, Color col, float width) {
    const Theme& t = theme();
    const float h = 12.f + 24.f * size, w = 7.f + 13.f * size;
    c.save();
    c.translate(x, y);
    c.rotate(swing);
    c.beginPath();
    c.moveTo(-w * 0.45f, 4.f);
    c.quadTo(-w * 0.5f, 2.f, 0.f, 1.f);
    c.quadTo(w * 0.5f, 2.f, w * 0.45f, 4.f);
    c.quadTo(w * 0.55f, h * 0.7f, w, h);
    c.lineTo(-w, h);
    c.quadTo(-w * 0.55f, h * 0.7f, -w * 0.45f, 4.f);
    c.closePath();
    c.fill(mix(t.background, col, 0.3f));
    c.stroke(col, width);
    c.fillCircle(0.f, h + 3.f + 2.f * size, 2.5f + 1.5f * size, col);   // clapper
    c.restore();
}

}  // namespace

void drawHalyardScene(Canvas& c, const SceneInput& in) {
    const Theme& t = theme();
    const LiveState& l = *in.live;
    State& st = state();
    const int base = in.page * 8;
    const float pluck = pv(in, base + kPluck), decay = pv(in, base + kDecay), tone = pv(in, base + kTone);
    const float body = pv(in, base + kBody), strings = pv(in, base + kStrings), stretch = pv(in, base + kStretch);
    const float mute = pv(in, base + kMute), drive = pv(in, base + kDrive);
    const bool mainRow = !in.altRow;
    const float energy = sat(l.v[kLiveEnergy]);
    const bool sounding = l.voices > 0 || l.level > 0.f || energy > 0.f;
    const float act = std::fmax(activity(l), energy);
    // How fast the string is dying: the live value while it sounds, the decay control at rest.
    const float restDamping = 1.f - decay;
    const float damping = sounding ? sat(l.v[kLiveDamping]) : restDamping;

    st.flutter.advance(in.dt, sounding ? 0.6f + 3.4f * energy : 0.f);
    st.ring.advance(in.dt, sounding ? 0.5f + 0.8f * act : 0.f);
    st.sway.advance(in.dt, sounding ? 0.9f : 0.f);

    c.save();
    fitBox(c, in.area, kW, kH);

    // Sky down to the far shore, and a few fixed stars.
    c.beginPath();
    c.rect(0.f, 0.f, kW, kWater);
    c.fillLinear(0.f, 0.f, 0.f, kWater, t.background, mix(t.background, t.body, 0.32f));
    c.beginPath();
    for (int i = 0; i < 16; ++i) addDot(c, 20.f + 984.f * hash01(i * 2 + 1), 20.f + 230.f * hash01(i * 2 + 2));
    c.stroke(shade(t.neutral, 0.3f), 2.4f);
    // The far shore: low hills with two harbour lights.
    c.beginPath();
    c.moveTo(0.f, kWater);
    c.lineTo(0.f, 356.f);
    c.quadTo(90.f, 336.f, 190.f, 350.f);
    c.quadTo(300.f, 362.f, 420.f, 352.f);
    c.quadTo(620.f, 334.f, 760.f, 350.f);
    c.quadTo(900.f, 362.f, kW, 344.f);
    c.lineTo(kW, kWater);
    c.closePath();
    c.fill(mix(t.background, t.body, 0.55f));
    c.beginPath();
    addDot(c, 150.f, 346.f);
    addDot(c, 862.f, 352.f);
    c.stroke(shade(t.neutral, 0.55f), 3.5f);

    // A thin moon, low in the east.
    c.fillCircle(884.f, 96.f, 17.f, shade(t.neutral, 0.55f));
    c.fillCircle(892.f, 90.f, 15.f, mix(t.background, t.body, 0.07f));

    // ---- the hull (orange: body) ----
    const float half = 196.f + 190.f * body;
    const float x0 = kHullX - half, x1 = kHullX + half;
    const float canoe = 10.f + 14.f * body;          // the hull's own depth below the water
    const float fin = 8.f + 70.f * body;             // and the keel under it
    const Color hullCol = mainRow ? hueColor(3) : shade(t.neutral, 0.6f);
    const float hullW = mainRow ? lineFor(in, 3, 0) : stroke::kLine;
    // The hull rings into the water: rings at bow and stern while it sounds, bigger with body.
    const float bodyLive = sounding ? sat(l.v[kLiveBody]) : body;
    if (sounding && bodyLive > 0.01f && act > 0.02f) {
        const float ph = st.ring.frac();
        c.beginPath();
        for (int k = 0; k < 3; ++k) {
            const float g = (float(k) + ph) / 3.f;
            const float r = 14.f + 70.f * g * (0.4f + 0.6f * bodyLive);
            c.moveTo(x0 - 4.f - r, kWater + 3.f + 0.18f * r);
            c.quadTo(x0 - 4.f - r * 0.6f, kWater + 4.f + 0.3f * r, x0 - 4.f, kWater + 4.f + 0.32f * r);
            c.moveTo(x1 - 30.f + r, kWater + 3.f + 0.18f * r);
            c.quadTo(x1 - 30.f + r * 0.6f, kWater + 4.f + 0.3f * r, x1 - 30.f, kWater + 4.f + 0.32f * r);
        }
        c.stroke(mainRow ? shade(hueColor(3), 0.25f + 0.4f * act) : shade(t.neutral, 0.3f), stroke::kHair * 1.4f);
    }
    // Hull, bow to the right: sheer, raked stem, canoe body, fin keel, raked transom.
    const float bowY = kDeck - 16.f - 12.f * body, sternY = kDeck - 3.f - 5.f * body;
    const float keelX = kHullX - 10.f;
    c.beginPath();
    c.moveTo(x0, sternY);
    c.quadTo(kHullX - 40.f, kDeck + 7.f, x1, bowY);                                   // sheer
    c.quadTo(x1 - 8.f, kWater - 8.f, x1 - 46.f, kWater + 3.f);                        // stem
    c.quadTo(x1 - 130.f, kWater + canoe, keelX + 50.f, kWater + canoe);              // forefoot
    c.lineTo(keelX + 28.f, kWater + canoe + fin);                                     // keel
    c.lineTo(keelX - 34.f, kWater + canoe + fin);
    c.lineTo(keelX - 30.f, kWater + canoe);
    c.quadTo(x0 + 80.f, kWater + canoe * 0.8f, x0 + 22.f, kWater - 1.f);              // run aft
    c.closePath();
    c.fill(mix(t.background, t.panel, 0.9f));
    c.stroke(hullCol, hullW);
    // The cabin top, through which the mast is stepped.
    const float cab0 = kMastX - 62.f, cab1 = kMastX + 96.f + 56.f * body;
    c.beginPath();
    c.roundedRect(cab0, kDeck - 20.f, cab1 - cab0, 24.f, 7.f);
    c.fill(mix(t.background, t.panel, 0.9f));
    c.stroke(hullCol, mainRow ? lineFor(in, 3, 0) * 0.8f : stroke::kHair * 1.6f);
    // Ports along the cabin side: one lit for each sounding voice.
    {
        const int lit = l.voices > 8 ? 8 : int(l.voices);
        const float px0 = cab0 + 20.f, px1 = cab1 - 20.f;
        if (lit > 0) {
            c.beginPath();
            for (int i = 0; i < lit; ++i) addDot(c, px0 + (px1 - px0) * float(i) / 7.f, kDeck - 8.f);
            c.stroke(t.neutral, 8.f);
        }
        if (lit < 8) {
            c.beginPath();
            for (int i = lit; i < 8; ++i) addDot(c, px0 + (px1 - px0) * float(i) / 7.f, kDeck - 8.f);
            c.stroke(mix(t.background, t.body, 0.9f), 8.f);
        }
    }

    // ---- the mast, the second halyard's coil, and the bell ----
    const Color structure = shade(t.neutral, 0.62f);
    c.beginPath();
    c.moveTo(kMastX, kDeck - 20.f);
    c.lineTo(kMastX, kMastTop);
    c.moveTo(kMastX, kMastTop - 2.f);
    c.lineTo(kMastX, kMastTop - 26.f);                       // the flagstaff
    c.moveTo(kMastX - 34.f, 238.f);                          // spreaders
    c.lineTo(kMastX + 34.f, 238.f);
    c.moveTo(kMastX - 26.f, 262.f);                          // the bell's bracket
    c.lineTo(kMastX, 262.f);
    c.stroke(structure, stroke::kLine);
    c.strokeRoundedRect(kMastX - 7.f, kMastTop, 14.f, 14.f, 3.f, structure, stroke::kHair * 1.4f);
    // Cleat.
    c.line(kCleatX - 12.f, kCleatY + 1.f, kCleatX + 12.f, kCleatY + 1.f, structure, stroke::kLine);

    // ---- the second halyard (R2 blue: strings) ----
    Rope rope;
    rope.set(kTopX, kTopY, kCleatX, kCleatY);
    {
        const Color col = tint(in, 0, 1, shade(t.neutral, 0.42f));
        const float w = in.altRow ? lineFor(in, 0, 1) : stroke::kHair * 1.4f;
        // Coiled on deck while there is only one string.
        const float coil = 1.f - sat(strings * 8.f);
        if (coil > 0.f) {
            c.beginPath();
            c.ellipse(kCleatX + 34.f, kDeck - 8.f, 6.f + 10.f * coil, 2.5f + 3.f * coil);
            c.ellipse(kCleatX + 34.f, kDeck - 11.f, 4.f + 8.f * coil, 2.f + 2.5f * coil);
            c.stroke(col, w);
        }
        if (strings > 0.f) {
            // A detuned pair runs beside the first; past 0.6 it moves down to the spreader
            // and rings an octave up.
            const float oct = smoothstep01((strings - 0.6f) * 5.f);
            const float topX = lerp(kTopX - 9.f, kMastX + 4.f, oct), topY = lerp(kTopY + 4.f, 242.f, oct);
            Rope r2;
            r2.set(topX, topY, kCleatX - 11.f, kCleatY);
            const float ratio = 1.f + oct;
            const float amp = kRopeAmp * 0.75f * sat(strings * 10.f);
            const int n = 40;
            c.beginPath();
            for (int i = 0; i <= n; ++i) {
                const float s = float(i) / float(n);
                const float d = amp * scopeLerp(l, fract(s * ratio + 0.11f)) * ropeTaper(s);
                const float x = r2.ax + r2.ux * r2.len * s + r2.nx * d, y = r2.ay + r2.uy * r2.len * s + r2.ny * d;
                if (i == 0) c.moveTo(x, y);
                else c.lineTo(x, y);
            }
            c.stroke(col, w);
        }
    }

    // ---- the bell (R2 green: stretch) ----
    {
        const Color col = tint(in, 1, 1, shade(t.neutral, 0.45f));
        const float w = in.altRow ? lineFor(in, 1, 1) : stroke::kHair * 1.6f;
        const float swing = sounding ? 0.22f * act * stretch * std::sin(st.sway.frac() * kTau) : 0.f;
        drawBell(c, kMastX - 26.f, 262.f, stretch, swing, col, w);
    }

    // ---- the halyard: the string itself ----
    const int kN = 56;
    float disp[kN + 1];
    for (int i = 0; i <= kN; ++i) {
        const float s = float(i) / float(kN);
        disp[i] = kRopeAmp * scopeLerp(l, s) * ropeTaper(s);
    }
    if (sounding) {
        // Its mirror image: the far side of the swing, so the rope blurs as it vibrates.
        c.beginPath();
        for (int i = 0; i <= kN; ++i) {
            const float s = float(i) / float(kN);
            const float x = rope.ax + rope.ux * rope.len * s - rope.nx * disp[i];
            const float y = rope.ay + rope.uy * rope.len * s - rope.ny * disp[i];
            if (i == 0) c.moveTo(x, y);
            else c.lineTo(x, y);
        }
        c.stroke(shade(t.neutral, 0.38f), stroke::kHair * 1.4f);
    }
    c.beginPath();
    for (int i = 0; i <= kN; ++i) {
        const float s = float(i) / float(kN);
        const float x = rope.ax + rope.ux * rope.len * s + rope.nx * disp[i];
        const float y = rope.ay + rope.uy * rope.len * s + rope.ny * disp[i];
        if (i == 0) c.moveTo(x, y);
        else c.lineTo(x, y);
    }
    c.stroke(t.neutral, stroke::kLine);

    // ---- the damper (R2 white: mute) ----
    {
        // It closes on the rope when a muted note is let go: the live damping jumps above
        // what the decay control alone gives.
        const float press = sounding ? sat((damping - restDamping) * 4.f) * sat(mute * 3.f) : 0.f;
        const float len = 14.f + 64.f * mute;
        const float s = 1.f - 0.2f;                      // a fifth of the way up from the cleat
        const float gap = lerp(18.f, 7.f, press);
        const float cx = rope.ax + rope.ux * rope.len * s - rope.nx * gap;
        const float cy = rope.ay + rope.uy * rope.len * s - rope.ny * gap;
        const Color col = tint(in, 2, 1, shade(t.neutral, 0.4f));
        const float w = in.altRow ? lineFor(in, 2, 1) : stroke::kHair * 1.4f;
        // Its stanchion, down to the deck.
        c.line(cx, cy + 4.f, cx, kDeck - 4.f, col, stroke::kHair * 1.4f);
        c.save();
        c.translate(cx, cy);
        c.rotate(std::atan2(rope.uy, rope.ux));
        c.beginPath();
        c.roundedRect(-len * 0.5f, -5.f, len, 10.f, 5.f);
        c.fill(mix(t.background, col, 0.3f));
        c.stroke(col, w);
        c.restore();
    }

    // ---- the plectrum (blue: pluck) ----
    {
        const float pick = sounding ? clamp(l.v[kLivePick], kPickHard, kPickSoft) : lerp(kPickSoft, kPickHard, pluck);
        const float s = 1.f - pick;
        const int i = clamp(int(s * float(kN) + 0.5f), 0, kN);
        const float off = std::fmax(disp[i], 0.f) + 2.5f;  // it rides on the outside of the rope
        const float tx = rope.ax + rope.ux * rope.len * s + rope.nx * off;
        const float ty = rope.ay + rope.uy * rope.len * s + rope.ny * off;
        const Color col = mainRow ? hueColor(0) : shade(t.neutral, 0.6f);
        c.beginPath();
        addPlectrum(c, tx, ty, rope.nx, rope.ny, pluck);
        c.fill(mix(t.background, col, 0.35f));
        c.stroke(col, mainRow ? lineFor(in, 0, 0) : stroke::kLine);
    }

    // ---- the pennant (green: decay) ----
    {
        const float len = 40.f + 320.f * decay;
        const float droop = 0.12f + 0.7f * damping;
        const float flut = sounding ? 2.f + 12.f * energy : 1.5f;
        const float ph = st.flutter.frac() * kTau;
        const float hx = kMastX - 2.f, hy = kMastTop - 24.f;     // the hoist, at the flagstaff
        const Color col = mainRow ? hueColor(1) : shade(t.neutral, 0.6f);
        const int n = 14;
        float top[n + 1][2], bot[n + 1][2];
        for (int i = 0; i <= n; ++i) {
            const float s = float(i) / float(n);
            const float sag = droop * s * s * (26.f + 0.28f * len);
            const float wave = flut * s * std::sin(kTau * 2.f * s * (0.5f + len / 400.f) - ph);
            const float x = hx - len * s * (1.f - 0.12f * droop * s);
            top[i][0] = x;
            top[i][1] = hy + sag + wave;
            bot[i][0] = x;
            bot[i][1] = hy + 22.f * (1.f - s) + sag + wave + 1.f;
        }
        c.beginPath();
        c.moveTo(top[0][0], top[0][1]);
        for (int i = 1; i <= n; ++i) c.lineTo(top[i][0], top[i][1]);
        for (int i = n - 1; i >= 0; --i) c.lineTo(bot[i][0], bot[i][1]);
        c.closePath();
        c.fill(mix(t.background, col, mainRow ? 0.35f : 0.25f));
        c.stroke(col, mainRow ? lineFor(in, 1, 0) : stroke::kHair * 1.6f);
    }

    // ---- the anchor light (white: tone) ----
    {
        const float lx = kMastX + 15.f, ly = kMastTop + 2.f;
        const Color col = mainRow ? hueColor(2) : t.neutral;
        const float reach = 10.f + 52.f * tone;
        const float bright = (mainRow ? 0.22f : 0.1f) + 0.2f * act + (isTouched(in, 2, 0) ? 0.15f : 0.f);
        glow(c, lx, ly, 2.f, reach, col.alpha(bright * (0.5f + 0.5f * tone)));
        c.line(kMastX + 6.f, ly, lx - 4.f, ly, structure, stroke::kHair * 1.4f);
        // Rays: longer and more of them as the tone brightens.
        const float rl = 3.f + 15.f * tone, r0 = 9.f;
        const int rays = 4 + int(tone * 4.f + 0.5f);
        c.beginPath();
        for (int k = 0; k < rays; ++k) {
            const float a = kTau * float(k) / float(rays) + 0.4f;
            c.moveTo(lx + r0 * std::cos(a), ly + r0 * std::sin(a));
            c.lineTo(lx + (r0 + rl) * std::cos(a), ly + (r0 + rl) * std::sin(a));
        }
        c.stroke(mainRow ? shade(col, 0.85f) : shade(t.neutral, 0.5f), mainRow ? lineFor(in, 2, 0) * 0.7f : stroke::kHair);
        c.fillCircle(lx, ly, 5.f, col);
    }

    // ---- the water over the hull's underside ----
    c.beginPath();
    c.rect(0.f, kWater, kW, kH - kWater);
    c.fillLinear(0.f, kWater, 0.f, kH, mix(t.background, t.body, 0.4f).alpha(0.78f), t.background.alpha(0.92f));
    // Chop (R2 orange: drive): little crests round the hull, more and taller with drive. On the
    // main row it is plain water, and only there when there is drive.
    if (in.altRow || drive > 0.02f) {
        const Color col = tint(in, 3, 1, shade(t.neutral, 0.4f));
        const float w = in.altRow ? lineFor(in, 3, 1) : stroke::kHair * 1.4f;
        // Crests scattered over the water, nearer ones bigger; they toss while it sounds.
        const int n = 3 + int(drive * 15.f);
        const float h = 3.f + 9.f * drive;
        const float toss = sounding ? act * (1.f + 3.f * drive) : 0.f;
        c.beginPath();
        for (int k = 0; k < n; ++k) {
            const float depth = hash01(k + 60);
            const float x = 30.f + 964.f * hash01(k + 40);
            const float y = kWater + 12.f + 64.f * depth + toss * std::sin(st.flutter.frac() * kTau * 2.f + float(k));
            const float s = h * (0.6f + 0.7f * depth);
            c.moveTo(x - s * 1.6f, y + s * 0.3f);
            c.quadTo(x - s * 0.5f, y - s * 0.1f, x, y - s);
            c.quadTo(x + s * 0.2f, y - s * 0.2f, x + s * 0.9f, y - s * 0.2f);
        }
        c.stroke(col, w);
    }
    // The waterline and two swell lines.
    c.beginPath();
    c.moveTo(0.f, kWater);
    c.lineTo(kW, kWater);
    c.stroke(shade(t.neutral, 0.7f), stroke::kLine);
    c.beginPath();
    for (int k = 0; k < 2; ++k) {
        const float y = kWater + 22.f + 26.f * float(k);
        for (int j = 0; j < 6; ++j) {
            const float xa = 40.f + 170.f * float(j) + 40.f * hash01(k * 10 + j), xb = xa + 60.f + 50.f * hash01(k * 10 + j + 5);
            c.moveTo(xa, y);
            c.lineTo(xb, y);
        }
    }
    c.stroke(shade(t.neutral, 0.22f), stroke::kHair);

    c.restore();
}

}  // namespace nr
