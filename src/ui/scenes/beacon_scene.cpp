// SPDX-License-Identifier: GPL-3.0-or-later
// nami.beacon, pages 0 (ENGINE) and 2 (TONE): a lighthouse on a headland at night.
//
// ENGINE, main row:
//   blue    ratio      the lens in the lantern: one bull's-eye panel for each beam it throws,
//                      evenly round it for a whole ratio, unevenly for one between
//   green   depth      the beams: how far they reach (the index now, so they shorten as a note
//                      mellows); they turn while it sounds
//   white   strike     the flare at the lamp as each note starts
//   orange  fade       the light's path on the water: how far it reaches, and how long it
//                      stays lit after each flare
// ENGINE, R2 row:
//   blue    algorithm  the signal flags on the mast beside it: one flag for each operator, a
//                      modulator hoisted above what it moves; each flutters with its operator
//   green   feedback   the beams break into glitter
//   white   detune     the flare's double, beating beside it
//   orange  blend      a lightship on the horizon: the second voice
// TONE:
//   blue    touch      the surf at the foot of the rock: each note throws spray as high as
//                      its velocity, times touch
//   green   taper      the tower narrows towards the top; a window lit at the note's height
//                      glows less the higher it is
//   white   swell      the swell rolling in: a long face for a slow swell, a steep one for a
//                      quick one
//   orange  fine       the weathervane on the cap, turned either way
// Live: the near water's surface is the waveform (LiveState::scope), and one star is lit for
// each sounding voice.
#include <cmath>

#include "engines/inst/beacon.h"
#include "ui/scene.h"
#include "ui/scenes/scene_util.h"

namespace nr {

namespace {

using namespace scenes;

const float kW = 1024.f, kH = 512.f;
const float kHorizon = 292.f;
const float kSurface = 452.f;     // the near water at rest
const float kSurfaceAmp = 24.f;
const float kTowerX = 334.f;
const float kTowerBase = 392.f;   // where the tower stands on the rock
const float kGallery = 158.f;     // the gallery round the lantern
const float kLampY = 128.f;
const float kMastX = 136.f;
const float kYardY = 176.f;
const float kPathX = 640.f;       // the middle of the light's path on the water
const float kShipX = 900.f;

struct State {
    Phase turn, shimmer, ambient, flutter;
    float lastNotes = -1.f;
    float spray = 0.f;            // the newest spray's height, 0..1, falling
    float sprayAge = 1.f;
};
State& state() {
    static State s;
    return s;
}

// A page's colour, active only on its page and row.
bool showing(const SceneInput& in, int page, int row) { return in.page == page && rowShowing(in, row); }
Color colourOf(const SceneInput& in, int page, int row, int h, Color otherwise) {
    if (!showing(in, page, row)) return otherwise;
    return row == 1 ? hueDim(h) : hueColor(h);
}
float widthOf(const SceneInput& in, int page, int row, int h, float otherwise) {
    if (!showing(in, page, row)) return otherwise;
    return isTouched(in, h, row) ? stroke::kBold : stroke::kLine;
}

float scopeAt(const LiveState& l, float u) {
    const float f = fract(u) * 128.f;
    const int i0 = int(f) & 127;
    const int i1 = (i0 + 1) & 127;
    const float t = f - std::floor(f);
    const float a = clamp(l.scope[i0], -1.f, 1.f), b = clamp(l.scope[i1], -1.f, 1.f);
    return a + (b - a) * t;
}
float surfaceY(const LiveState& l, float x, float ambient) {
    return kSurface - scopeAt(l, x / (kW * 0.5f)) * kSurfaceAmp + 1.2f * std::sin(x * 0.013f + ambient);
}

// The beams' bearings for a ratio: as many as the ratio rounded up, spaced 1/ratio of a turn
// apart, so a whole ratio spaces them evenly and a ratio between leaves one gap short.
int beamBearings(float ratio, float* out) {
    if (ratio < 1.f) {
        out[0] = 0.f;
        return 1;
    }
    int n = int(std::ceil(ratio - 0.02f));
    n = n < 1 ? 1 : (n > 14 ? 14 : n);
    for (int k = 0; k < n; ++k) out[k] = kTau * float(k) / ratio;
    return n;
}

// Where each operator's flag hangs: a carrier (one that moves nothing) at the foot of its
// own hoist, a modulator above what it moves. Columns are counted from 0; rows from the foot.
void flagLayout(const Beacon::Algorithm& a, float col[4], int row[4], int& cols, int& rows) {
    for (int i = 0; i < 4; ++i) row[i] = 0;
    // Operators only move those below them, so one pass from op 1 up settles every row.
    for (int j = 1; j < 4; ++j)
        for (int i = 0; i < j; ++i)
            if (a.route[i][j] > 0.f && row[i] + 1 > row[j]) row[j] = row[i] + 1;
    cols = 0;
    for (int i = 0; i < 4; ++i) {
        bool moves = false;
        for (int k = 0; k < i; ++k) moves = moves || a.route[k][i] > 0.f;
        if (!moves) col[i] = float(cols++);
    }
    for (int i = 0; i < 4; ++i) {
        float sum = 0.f;
        int n = 0;
        for (int k = 0; k < i; ++k)
            if (a.route[k][i] > 0.f) {
                sum += col[k];
                ++n;
            }
        if (n > 0) col[i] = sum / float(n);
    }
    rows = 1;
    for (int i = 0; i < 4; ++i) rows = row[i] + 1 > rows ? row[i] + 1 : rows;
}

}  // namespace

void drawBeaconScene(Canvas& c, const SceneInput& in) {
    const Theme& t = theme();
    const LiveState& l = *in.live;
    State& st = state();
    const float act = activity(l);
    const bool sounding = l.voices > 0 || l.level > 0.f;

    const int ratioStep = stepOf(pv(in, Beacon::kRatio), Beacon::kRatios);
    const float depth = pv(in, Beacon::kDepth), strike = pv(in, Beacon::kStrike), fade = pv(in, Beacon::kFade);
    const int algo = stepOf(pv(in, Beacon::kAlgorithm), Beacon::kAlgorithms);
    const float feedback = pv(in, Beacon::kFeedback), detune = pv(in, Beacon::kDetune), blend = pv(in, Beacon::kBlend);
    const float touch = pv(in, Beacon::kTouch), taper = pv(in, Beacon::kTaper), swell = pv(in, Beacon::kSwell);
    const float fine = pv(in, Beacon::kFine);
    const float ratio = sounding && l.v[Beacon::kLiveRatio] > 0.f ? l.v[Beacon::kLiveRatio]
                                                                   : Beacon::kRatioValues[ratioStep] * std::pow(2.f, (fine - 0.5f) * (100.f / 1200.f));
    const float env = sounding ? sat(l.v[Beacon::kLiveEnv]) : 0.f;
    // How bright the beams are: the live index while it sounds, what depth gives at rest.
    const float restBright = sat(7.f * depth * depth / 12.f);
    const float bright = sounding ? sat(l.v[Beacon::kLiveBright]) : restBright;

    // New notes throw spray (TONE blue: touch).
    if (l.v[Beacon::kLiveNotes] != st.lastNotes) {
        if (st.lastNotes >= 0.f && sounding) {
            st.spray = sat(touch * (0.25f + 0.75f * sat(l.v[Beacon::kLiveVelocity])));
            st.sprayAge = 0.f;
        }
        st.lastNotes = l.v[Beacon::kLiveNotes];
    }
    st.sprayAge = std::fmin(1.f, st.sprayAge + in.dt * 1.6f);

    st.ambient.advance(in.dt, 0.35f);
    st.turn.advance(in.dt, sounding ? 0.08f + 0.22f * act : 0.f);
    st.shimmer.advance(in.dt, 0.2f + 2.f * act);
    st.flutter.advance(in.dt, sounding ? 2.4f : 0.3f);
    const float ambient = float(st.ambient.v);

    c.save();
    fitBox(c, in.area, kW, kH);

    // ---- sky and stars ----
    c.beginPath();
    c.rect(0.f, 0.f, kW, kHorizon);
    c.fillLinear(0.f, 0.f, 0.f, kHorizon, t.background, mix(t.background, t.body, 0.34f));
    c.beginPath();
    for (int i = 0; i < 18; ++i) addDot(c, 480.f + 530.f * hash01(i * 2 + 7), 16.f + 200.f * hash01(i * 2 + 8));
    c.stroke(shade(t.neutral, 0.25f), 2.2f);
    {
        static const float kStars[8][2] = {{560.f, 40.f}, {690.f, 92.f}, {808.f, 30.f}, {944.f, 70.f},
                                           {612.f, 150.f}, {760.f, 176.f}, {890.f, 140.f}, {990.f, 196.f}};
        const int lit = l.voices > 8 ? 8 : int(l.voices);
        c.beginPath();
        for (int i = 0; i < 8; ++i) addDot(c, kStars[i][0], kStars[i][1]);
        c.stroke(shade(t.neutral, 0.4f), 3.f);
        if (lit > 0) {
            c.beginPath();
            for (int i = 0; i < lit; ++i) {
                const float x = kStars[i][0], y = kStars[i][1];
                c.moveTo(x - 7.f, y);
                c.lineTo(x + 7.f, y);
                c.moveTo(x, y - 7.f);
                c.lineTo(x, y + 7.f);
            }
            c.stroke(t.neutral, stroke::kHair);
            c.beginPath();
            for (int i = 0; i < lit; ++i) addDot(c, kStars[i][0], kStars[i][1]);
            c.stroke(t.neutral, 5.f);
        }
    }

    // ---- the beams (green: depth; R2 green: feedback breaks them into glitter) ----
    float bearings[14];
    const int beams = beamBearings(ratio, bearings);
    const float turn = float(st.turn.v) * kTau;
    {
        const Color beamCol = colourOf(in, 0, 0, 1, shade(t.neutral, 0.75f));
        const float reach = 120.f + 600.f * std::sqrt(bright);
        const float spread = 0.05f + 0.05f * bright;
        c.save();
        c.clip(0.f, 0.f, kW, kHorizon + 2.f);
        for (int k = 0; k < beams; ++k) {
            const float b = bearings[k] + turn;
            const float cx = std::cos(b), sx = std::sin(b);
            // Seen from the side: a beam pointing across the picture is long; one pointing at
            // or away from us is short, and the one towards us is the brighter.
            const float len = reach * (0.18f + 0.82f * std::fabs(cx));
            const float dir = cx >= 0.f ? 1.f : -1.f;
            const float x1 = kTowerX + dir * len, y1 = kLampY + 8.f * sx;
            const float half = len * spread;
            const float a = (0.3f + 0.45f * std::sqrt(bright)) * (0.6f + 0.4f * (sx > 0.f ? 1.f : 0.3f)) * (ratio < 1.f ? 0.6f : 1.f);
            c.beginPath();
            c.moveTo(kTowerX, kLampY - 4.f);
            c.lineTo(x1, y1 - half);
            c.lineTo(x1, y1 + half);
            c.lineTo(kTowerX, kLampY + 4.f);
            c.closePath();
            c.fillLinear(kTowerX, kLampY, x1, y1, beamCol.alpha(a), beamCol.alpha(0.f));
            // Its core, a line that fades out along it.
            c.beginPath();
            c.moveTo(kTowerX + dir * 30.f, kLampY + 8.f * sx * (30.f / len));
            c.lineTo(x1, y1);
            c.stroke(beamCol.alpha(0.5f * a), showing(in, 0, 0) ? widthOf(in, 0, 0, 1, stroke::kLine) * 0.6f : stroke::kHair);
            // Glitter along the beam for feedback.
            if (feedback > 0.02f) {
                const int n = 4 + int(feedback * 22.f);
                const Color gl = colourOf(in, 0, 1, 1, shade(t.neutral, 0.55f));
                c.beginPath();
                for (int g = 0; g < n; ++g) {
                    const float u = 0.15f + 0.8f * hash01(k * 31 + g);
                    const float jit = (hash01(k * 17 + g + int(st.shimmer.v * 6.0)) - 0.5f) * 2.f * half * u;
                    addDot(c, kTowerX + dir * len * u, kLampY + 8.f * sx * u + jit);
                }
                c.stroke(gl.alpha(0.35f + 0.55f * feedback), 2.f + 2.f * feedback);
            }
        }
        c.restore();
    }

    // ---- the sea ----
    c.beginPath();
    c.rect(0.f, kHorizon, kW, kH - kHorizon);
    c.fillLinear(0.f, kHorizon, 0.f, kSurface, mix(t.background, t.body, 0.26f), t.background);
    c.line(0.f, kHorizon, kW, kHorizon, shade(t.neutral, 0.32f), stroke::kHair, Cap::Butt);

    // ---- the light's path on the water (orange: fade) ----
    {
        const Color col = colourOf(in, 0, 0, 3, shade(t.neutral, 0.55f));
        const float reach = 26.f + 150.f * fade;
        const float lit = sounding ? 0.3f + 0.7f * env : 0.45f;
        const float sh = st.shimmer.frac() * kTau;
        c.beginPath();
        const int rows = 10;
        for (int k = 0; k < rows; ++k) {
            const float u = float(k) / float(rows - 1);
            const float y = kHorizon + 6.f + reach * u * (0.4f + 0.6f * u);
            const float half = 16.f + 70.f * u;
            for (int g = 0; g < 2 + (k % 2); ++g) {
                const float seed = float(k * 3 + g);
                const float centre = std::sin(seed * 2.3f + 0.7f) * 0.8f + 0.25f * act * std::sin(sh + seed);
                const float len = half * (0.25f + 0.2f * hash01(k * 5 + g));
                const float x = kPathX + centre * half;
                c.moveTo(x - len * 0.5f, y);
                c.lineTo(x + len * 0.5f, y);
            }
        }
        c.stroke(col.alpha(lit), showing(in, 0, 0) ? widthOf(in, 0, 0, 3, stroke::kLine) : stroke::kLine);
    }

    // ---- the lightship (R2 orange: blend) ----
    {
        const Color col = colourOf(in, 0, 1, 3, shade(t.neutral, 0.5f));
        const float w = widthOf(in, 0, 1, 3, stroke::kHair * 1.4f);
        const float y = kHorizon - 2.f;
        c.beginPath();
        c.moveTo(kShipX - 34.f, y - 10.f);
        c.lineTo(kShipX + 34.f, y - 10.f);
        c.lineTo(kShipX + 26.f, y);
        c.lineTo(kShipX - 28.f, y);
        c.closePath();
        c.fill(t.background);
        c.stroke(col, w);
        c.line(kShipX, y - 10.f, kShipX, y - 44.f, col, w);
        // Its light: as bright as the second voice is loud; it pulses with that voice.
        const float voice = sounding ? sat(l.v[Beacon::kLiveOp0 + 2] * 2.f) : 0.f;
        const float r = 3.f + 6.f * blend;
        if (blend > 0.01f) glow(c, kShipX, y - 48.f, 1.f, 10.f + 34.f * blend * (0.6f + 0.4f * voice), col.alpha(0.18f + 0.3f * voice));
        c.fillCircle(kShipX, y - 48.f, r, blend > 0.01f ? col : shade(t.neutral, 0.3f));
        // Its reflection.
        if (blend > 0.01f) {
            c.beginPath();
            for (int k = 0; k < 4; ++k) {
                const float yy = kHorizon + 8.f + 9.f * float(k);
                const float hl = (4.f + 6.f * float(k)) * blend;
                c.moveTo(kShipX - hl, yy);
                c.lineTo(kShipX + hl, yy);
            }
            c.stroke(col.alpha(0.5f), stroke::kHair * 1.4f);
        }
    }

    // ---- the swell rolling in (TONE white: swell) ----
    {
        const Color col = colourOf(in, 2, 0, 2, shade(t.neutral, 0.3f));
        const float w = widthOf(in, 2, 0, 2, stroke::kHair * 1.4f);
        const float face = 24.f + 300.f * swell;   // the length of its front
        const float height = in.page == 2 ? (sounding ? 10.f + 26.f * env : 18.f) : 12.f;
        const float crest = 980.f;
        const float y = kHorizon + 58.f;
        c.beginPath();
        c.moveTo(crest - face - 60.f, y);
        c.lineTo(crest - face, y);
        c.quadTo(crest - face * 0.35f, y, crest, y - height);
        c.quadTo(crest + 10.f, y - height - 2.f, crest + 22.f, y - height * 0.4f);
        c.stroke(col, w);
    }

    // ---- the headland ----
    const Color rock = mix(t.background, t.body, 0.6f);
    c.beginPath();
    c.moveTo(0.f, kH);
    c.lineTo(0.f, 330.f);
    c.quadTo(60.f, 318.f, 120.f, 340.f);
    c.lineTo(200.f, 372.f);
    c.quadTo(270.f, 384.f, 300.f, kTowerBase);
    c.lineTo(370.f, kTowerBase);
    c.quadTo(420.f, 396.f, 446.f, 420.f);
    c.lineTo(490.f, kSurface + 8.f);
    c.lineTo(490.f, kH);
    c.closePath();
    c.fill(rock);
    c.stroke(shade(t.neutral, 0.45f), stroke::kLine);

    // ---- the tower (TONE green: taper) ----
    const float baseHalf = 44.f, topHalf = 44.f - 26.f * taper;
    {
        const Color col = colourOf(in, 2, 0, 1, shade(t.neutral, 0.7f));
        const float w = widthOf(in, 2, 0, 1, stroke::kLine);
        c.beginPath();
        c.moveTo(kTowerX - baseHalf, kTowerBase);
        c.lineTo(kTowerX - topHalf, kGallery + 6.f);
        c.lineTo(kTowerX + topHalf, kGallery + 6.f);
        c.lineTo(kTowerX + baseHalf, kTowerBase);
        c.closePath();
        c.fill(mix(t.background, t.panel, 0.9f));
        c.stroke(col, w);
        // Two bands.
        c.beginPath();
        for (int k = 0; k < 2; ++k) {
            const float y0 = kGallery + 60.f + 92.f * float(k), y1 = y0 + 34.f;
            const float u0 = (kTowerBase - y0) / (kTowerBase - kGallery - 6.f), u1 = (kTowerBase - y1) / (kTowerBase - kGallery - 6.f);
            const float h0 = lerp(baseHalf, topHalf, u0), h1 = lerp(baseHalf, topHalf, u1);
            c.moveTo(kTowerX - h0, y0);
            c.lineTo(kTowerX + h0, y0);
            c.lineTo(kTowerX + h1, y1);
            c.lineTo(kTowerX - h1, y1);
            c.closePath();
        }
        c.fill(mix(t.background, t.body, 0.75f));
        // The window at the note's height: the higher, the narrower the tower and the dimmer.
        const float noteU = sounding ? sat((float(l.lastNote) - 36.f) / 60.f) : 0.35f;
        const float wy = lerp(kTowerBase - 30.f, kGallery + 30.f, noteU);
        const float keyScale = sounding ? sat(l.v[Beacon::kLiveKeyScale]) : 1.f;
        const Color wc = in.page == 2 ? col : shade(t.neutral, 0.55f);
        if (sounding) glow(c, kTowerX, wy, 2.f, 22.f, wc.alpha(0.35f * keyScale));
        c.fillRoundedRect(kTowerX - 5.f, wy - 8.f, 10.f, 16.f, 4.f, sounding ? mix(t.background, wc, 0.3f + 0.7f * keyScale) : mix(t.background, wc, 0.35f));
        // The door.
        c.fillRoundedRect(kTowerX - 9.f, kTowerBase - 28.f, 18.f, 28.f, 8.f, mix(t.background, t.body, 0.9f));
    }

    // ---- the lantern ----
    const Color iron = shade(t.neutral, 0.62f);
    {
        // The gallery and its rail.
        c.beginPath();
        c.moveTo(kTowerX - topHalf - 14.f, kGallery + 6.f);
        c.lineTo(kTowerX + topHalf + 14.f, kGallery + 6.f);
        c.moveTo(kTowerX - topHalf - 12.f, kGallery + 6.f);
        c.lineTo(kTowerX - topHalf - 12.f, kGallery - 8.f);
        c.lineTo(kTowerX + topHalf + 12.f, kGallery - 8.f);
        c.lineTo(kTowerX + topHalf + 12.f, kGallery + 6.f);
        c.stroke(iron, stroke::kLine);
        // The glazing, its astragals, and the cap.
        c.beginPath();
        c.rect(kTowerX - 30.f, kGallery - 56.f, 60.f, 50.f);
        c.moveTo(kTowerX - 10.f, kGallery - 56.f);
        c.lineTo(kTowerX - 10.f, kGallery - 6.f);
        c.moveTo(kTowerX + 10.f, kGallery - 56.f);
        c.lineTo(kTowerX + 10.f, kGallery - 6.f);
        c.stroke(shade(t.neutral, 0.35f), stroke::kHair);
        c.beginPath();
        c.rect(kTowerX - 30.f, kGallery - 56.f, 60.f, 50.f);
        c.stroke(iron, stroke::kHair * 1.4f);
        c.beginPath();
        c.moveTo(kTowerX - 36.f, kGallery - 56.f);
        c.quadTo(kTowerX, kGallery - 90.f, kTowerX + 36.f, kGallery - 56.f);
        c.closePath();
        c.fill(mix(t.background, t.body, 0.8f));
        c.stroke(iron, stroke::kLine);
        c.line(kTowerX, kGallery - 81.f, kTowerX, kGallery - 98.f, iron, stroke::kHair * 1.4f);
    }

    // ---- the lens (blue: ratio): a panel for each beam, those facing us drawn ----
    {
        const Color col = colourOf(in, 0, 0, 0, shade(t.neutral, 0.5f));
        const float w = widthOf(in, 0, 0, 0, stroke::kHair * 1.4f);
        // The lamp behind it.
        c.fillCircle(kTowerX, kLampY, 5.f, colourOf(in, 0, 0, 2, t.neutral));
        c.beginPath();
        for (int k = 0; k < beams; ++k) {
            const float b = bearings[k] + turn;
            const float sx = std::sin(b);
            if (sx < -0.05f) continue;   // round the back
            const float x = kTowerX + 21.f * std::cos(b);
            const float rw = 1.5f + 7.f * sx;
            c.ellipse(x, kLampY, rw, 15.f);
        }
        c.fill(mix(t.background, col, 0.3f).alpha(0.8f));
        c.stroke(col, w);
        c.beginPath();
        c.moveTo(kTowerX - 26.f, kLampY - 20.f);
        c.lineTo(kTowerX + 26.f, kLampY - 20.f);
        c.moveTo(kTowerX - 26.f, kLampY + 20.f);
        c.lineTo(kTowerX + 26.f, kLampY + 20.f);
        c.stroke(col, stroke::kHair * 1.4f);
    }

    // ---- the flare (white: strike; R2 white: its double, for detune) ----
    {
        const Color col = colourOf(in, 0, 0, 2, t.neutral);
        const float flare = sounding ? strike * (0.25f + 0.75f * env) : 0.3f * strike;
        const float r = 6.f + 56.f * flare;
        glow(c, kTowerX, kLampY, 20.f, 40.f + r * 1.5f, col.alpha(0.12f + 0.3f * flare));
        // The double: two halos beside the lantern, as far apart as the detune, swelling in
        // turn as two near pitches beat.
        if (detune > 0.01f) {
            const Color dc = colourOf(in, 0, 1, 2, shade(t.neutral, 0.45f));
            const float beat = 0.5f + 0.5f * std::sin(float(st.shimmer.v) * (1.f + 8.f * detune));
            const float off = 3.f + 18.f * detune;
            const float dw = widthOf(in, 0, 1, 2, stroke::kHair * 1.4f);
            const float swing = sounding ? beat : 0.5f;
            c.beginPath();
            c.arc(kTowerX - off, kLampY, 40.f + 6.f * swing, kPi * 0.62f, kPi * 1.38f, true);
            c.moveTo(kTowerX + off + (40.f + 6.f * (1.f - swing)) * std::cos(-kPi * 0.38f),
                     kLampY + (40.f + 6.f * (1.f - swing)) * std::sin(-kPi * 0.38f));
            c.arc(kTowerX + off, kLampY, 40.f + 6.f * (1.f - swing), -kPi * 0.38f, kPi * 0.38f, true);
            c.stroke(dc, dw);
        }
        // Rays, from the glazing outwards.
        const int rays = 8;
        c.beginPath();
        for (int k = 0; k < rays; ++k) {
            const float a = kTau * float(k) / float(rays) + 0.2f;
            const float r0 = 33.f, r1 = r0 + (k % 2 ? 0.55f : 1.f) * r;
            c.moveTo(kTowerX + r0 * std::cos(a), kLampY + r0 * std::sin(a));
            c.lineTo(kTowerX + r1 * std::cos(a), kLampY + r1 * std::sin(a));
        }
        c.stroke(col, widthOf(in, 0, 0, 2, stroke::kHair * 1.6f));
    }

    // ---- the weathervane (TONE orange: fine) ----
    {
        const Color col = colourOf(in, 2, 0, 3, iron);
        const float w = widthOf(in, 2, 0, 3, stroke::kHair * 1.4f);
        const float vx = kTowerX, vy = kGallery - 100.f;
        const float ang = (fine - 0.5f) * 2.f * 1.1f;   // turned either way from square on
        c.save();
        c.translate(vx, vy);
        c.beginPath();
        // Seen from the side, the vane's length shows how far it has turned.
        const float len = 26.f * std::cos(ang * 0.8f) + 8.f;
        const float lean = 14.f * std::sin(ang);
        c.moveTo(-len, 0.f);
        c.lineTo(len, lean * 0.15f);
        c.moveTo(len, lean * 0.15f);
        c.lineTo(len - 8.f, -5.f);
        c.moveTo(len, lean * 0.15f);
        c.lineTo(len - 8.f, 5.f);
        c.moveTo(-len, 0.f);
        c.lineTo(-len - 6.f, -8.f + lean * 0.3f);
        c.stroke(col, w);
        c.fillCircle(0.f, 0.f, 3.f, col);
        c.restore();
    }

    // ---- the signal mast and its flags (R2 blue: algorithm) ----
    {
        c.beginPath();
        c.moveTo(kMastX, 352.f);
        c.lineTo(kMastX, kYardY - 34.f);
        c.moveTo(kMastX - 76.f, kYardY);
        c.lineTo(kMastX + 76.f, kYardY);
        c.moveTo(kMastX - 76.f, kYardY);
        c.lineTo(kMastX, kYardY - 26.f);
        c.lineTo(kMastX + 76.f, kYardY);
        c.stroke(iron, stroke::kHair * 1.6f);

        const Beacon::Algorithm& a = Beacon::algorithm(algo);
        float col[4];
        int row[4], cols = 1, rows = 1;
        flagLayout(a, col, row, cols, rows);
        const Color fc = colourOf(in, 0, 1, 0, shade(t.neutral, 0.55f));
        const float fw = widthOf(in, 0, 1, 0, stroke::kHair * 1.6f);
        const float colGap = cols > 3 ? 36.f : 46.f;
        float fx[4], fy[4];
        for (int i = 0; i < 4; ++i) {
            fx[i] = kMastX + (col[i] - 0.5f * float(cols - 1)) * colGap;
            fy[i] = kYardY + 22.f + 36.f * float(rows - 1 - row[i]);
        }
        // The hoists: from the yard down to each column's lowest flag; and the lanyards between
        // a modulator and what it moves.
        c.beginPath();
        for (int i = 0; i < 4; ++i) {
            bool top = true;
            for (int j = 0; j < 4; ++j)
                if (j != i && std::fabs(fx[j] - fx[i]) < 1.f && fy[j] < fy[i]) top = false;
            if (top) {
                c.moveTo(fx[i], kYardY);
                c.lineTo(fx[i], fy[i] - 9.f);
            }
            for (int k = 0; k < i; ++k)
                if (a.route[k][i] > 0.f) {
                    c.moveTo(fx[i], fy[i] + 9.f);
                    c.lineTo(fx[k], fy[k] - 9.f);
                }
        }
        c.stroke(shade(t.neutral, 0.4f), stroke::kHair);
        // The flags: square, a pennant for the carriers; each flutters with its operator.
        const float ph = st.flutter.frac() * kTau;
        for (int i = 0; i < 4; ++i) {
            const float live = sounding ? sat(l.v[Beacon::kLiveOp0 + i]) : 0.f;
            const float flap = (1.5f + 7.f * live) * std::sin(ph + float(i) * 1.7f);
            const bool carrier = row[i] == 0;
            const float x = fx[i], y = fy[i];
            c.beginPath();
            c.moveTo(x, y - 9.f);
            if (carrier) {
                c.lineTo(x + 28.f, y + flap * 0.5f);
                c.lineTo(x, y + 9.f);
            } else {
                c.lineTo(x + 26.f, y - 9.f + flap * 0.4f);
                c.lineTo(x + 26.f + flap * 0.2f, y + 9.f + flap * 0.4f);
                c.lineTo(x, y + 9.f);
            }
            c.closePath();
            c.fill(mix(t.background, fc, 0.25f + 0.5f * live));
            c.stroke(fc, fw);
        }
    }

    // ---- the near water: the waveform itself, and the surf (TONE blue: touch) ----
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
        c.fillLinear(0.f, kSurface - kSurfaceAmp, 0.f, kH, mix(t.background, t.body, 0.45f), t.panel);
        c.polyline(xy, n, t.neutral, stroke::kLine);

        // Surf against the rock: at rest its height shows touch; a note throws spray as high
        // as its velocity allows.
        const Color col = colourOf(in, 2, 0, 0, shade(t.neutral, 0.45f));
        const float w = widthOf(in, 2, 0, 0, stroke::kHair * 1.4f);
        const float rest = 6.f + 22.f * touch;
        const float burst = st.spray * (1.f - st.sprayAge) * 110.f;
        const float h = rest + burst;
        c.beginPath();
        for (int k = 0; k < 5; ++k) {
            const float x = 452.f + 10.f * float(k);
            const float top = kSurface - 6.f - h * (1.f - 0.12f * float(k)) * (0.7f + 0.3f * hash01(k + 3));
            c.moveTo(x - 4.f, kSurface - 4.f);
            c.quadTo(x - 10.f, (kSurface + top) * 0.5f, x - 2.f, top);
        }
        c.stroke(col, w);
        if (burst > 1.f) {
            c.beginPath();
            for (int k = 0; k < 7; ++k)
                addDot(c, 440.f + 50.f * hash01(k + 21), kSurface - 10.f - burst * (0.5f + 0.6f * hash01(k + 31)));
            c.stroke(col, 4.f);
        }
    }

    c.restore();
}

}  // namespace nr
