// SPDX-License-Identifier: GPL-3.0-or-later
// nami.sluice, page 0 (FILTER): a canal with a sluice gate, seen side on. The canal runs from
// low frequencies on the left to high on the right, and the water in it stands at the
// filter's response: high where sound passes, low where it is held back, piled up against
// the gate where the filter resonates.
//
//   blue    cutoff    the sluice gate: where it stands along the canal
//   green   resonance an eddy against the gate: bigger and tighter as the water piles up
//   white   follow    a float on a lever: the louder the sound, the higher it rides; the lever
//                     opens the gate (follow above the middle) or shuts it (below)
//   orange  drive     the feed pipe: from a trickle to a roaring torrent
// R2 row:
//   blue    kind      the weir walls: on the high side for low-pass, the low side for
//                     high-pass, both sides for band-pass, a pier under the gate for notch
//   green   speed     rings round the float: the slower it lets go, the further they spread
//   white   wobble    a pendulum on the gate, swinging with the wobble
//   orange  mix       a bypass pipe round the gate: shut at full mix, pouring as the dry
//                     signal comes back
// Live: the water is the response (LiveState::scope); the gate stands at the effective
// cutoff (v[0]), so the follower and the wobble move it; the float rides the follower's
// level (v[2]); the pendulum swings with the wobble phase (v[5], v[7]).
#include <cmath>

#include "ui/scene.h"
#include "ui/scenes/scene_util.h"

namespace nr {

namespace {

using namespace scenes;

const float kW = 1024.f, kH = 512.f;
const float kBed = 448.f;             // the canal bed
const float kUnity = 176.f;           // depth of the water at 0 dB
const float kX0 = 48.f, kX1 = 980.f;  // 20 Hz .. 20 kHz
const float kRail = 92.f;             // the gate frame's top rail

// Sluice's parameters and live values (engines/fx/sluice.h).
const int kCutoff = 0, kResonance = 1, kFollow = 2, kDrive = 3, kKind = 4, kSpeed = 5, kWobble = 6, kMix = 7;
const int kLiveCutoff = 0, kLiveEnvelope = 2, kLiveKind = 4, kLiveWobblePhase = 5, kLiveWobble = 7;
// The cutoff knob's range, for placing the gate: 40 Hz .. 18 kHz on a 20 Hz .. 20 kHz axis.
const float kCutLo = 0.10034f, kCutSpan = 0.88429f;   // log(2)/log(1000), log(450)/log(1000)

struct State {
    Phase flow, eddy;
};
State& state() {
    static State s;
    return s;
}

float axisX(float u) { return kX0 + (kX1 - kX0) * u; }
float waterY(float r) { return kBed - kUnity * (r / 0.75f); }

// The filter's response at axis position u (0..1 over 20 Hz .. 20 kHz) on the scope's scale,
// worked out from the knobs: used when no live response has arrived (the effect not yet
// running), so the canal is never drawn dry by mistake. The same analogue prototype the
// engine publishes, without the bilinear warp.
float knobResponse(float u, float cutoff, float res, float kind) {
    const float q = 0.55f * std::pow(2.f, res * 6.8625f);
    const float pass = 1.f / std::sqrt(1.f + std::fmax(q - 0.7071f, 0.f));
    const float band = std::pow(q * 1.41421356f, 0.4f) / q;
    float w4[4] = {0.f, 0.f, 0.f, 0.f};
    const float k = clamp(kind, 0.f, 3.f);
    int k0 = int(k);
    if (k0 > 2) k0 = 2;
    w4[k0] = 1.f - (k - float(k0));
    w4[k0 + 1] = k - float(k0);
    const float A = w4[0] * pass + w4[3], B = w4[1] * band, C = w4[2] * pass + w4[3];
    const float fc = 40.f * std::pow(450.f, cutoff);
    const float f = 20.f * std::pow(1000.f, u);
    const float w = f / fc, w2 = w * w;
    const float nr = A - C * w2, ni = B * w, dr = 1.f - w2, di = w / q;
    const float mag2 = (nr * nr + ni * ni) / (dr * dr + di * di + 1e-30f);
    const float db = 10.f * std::log10(mag2 + 1e-12f);
    return sat((db + 36.f) / 48.f);
}

// A spoked hand wheel.
void addWheel(Canvas& c, float x, float y, float r, float angle) {
    c.circle(x, y, r);
    for (int k = 0; k < 3; ++k) {
        const float a = angle + kTau * float(k) / 6.f;
        c.moveTo(x - r * std::cos(a), y - r * std::sin(a));
        c.lineTo(x + r * std::cos(a), y + r * std::sin(a));
    }
}

}  // namespace

void drawSluiceScene(Canvas& c, const SceneInput& in) {
    const Theme& t = theme();
    const LiveState& l = *in.live;
    State& st = state();
    const int base = in.page * 8;
    const float cutoff = pv(in, base + kCutoff), res = pv(in, base + kResonance), follow = pv(in, base + kFollow);
    const float drive = pv(in, base + kDrive);
    const int kindStep = stepOf(pv(in, base + kKind), 4);
    const float speed = pv(in, base + kSpeed), wobble = pv(in, base + kWobble), mixv = pv(in, base + kMix);
    const bool mainRow = !in.altRow;
    const float act = activity(l);
    const bool sounding = l.level > 0.f;

    // The response: live when the effect has published one, else from the knobs.
    float peak = 0.f;
    for (int i = 0; i < 128; ++i) peak = std::fmax(peak, l.scope[i]);
    const bool liveCurve = peak > 0.001f;
    const float kind = liveCurve ? clamp(l.v[kLiveKind] * 3.f, 0.f, 3.f) : float(kindStep);
    const float cutNow = liveCurve ? sat(l.v[kLiveCutoff]) : cutoff;
    const float gateX = axisX(kCutLo + kCutSpan * cutNow);
    const float knobX = axisX(kCutLo + kCutSpan * cutoff);
    const bool highSide = kind > 1.5f && kind < 2.5f;   // high-pass: the water stands on the right

    st.flow.advance(in.dt, sounding ? 0.6f + 1.8f * drive : 0.f);
    st.eddy.advance(in.dt, sounding ? 0.3f + 1.2f * act : 0.f);

    const int n = 96;
    float wy[n + 1];
    for (int i = 0; i <= n; ++i) {
        const float u = float(i) / float(n);
        const float r = liveCurve ? scopeLerp(l, u) : knobResponse(u, cutoff, res, kind);
        wy[i] = waterY(sat(r));
    }
    auto surfaceAt = [&](float x) {
        const float f = clamp((x - kX0) / (kX1 - kX0), 0.f, 1.f) * float(n);
        int i = int(f);
        if (i >= n) i = n - 1;
        return wy[i] + (wy[i + 1] - wy[i]) * (f - float(i));
    };

    c.save();
    fitBox(c, in.area, kW, kH);

    // Night sky, the far bank, and the canal walls.
    c.beginPath();
    c.rect(0.f, 0.f, kW, kBed);
    c.fillLinear(0.f, 0.f, 0.f, kBed, t.background, mix(t.background, t.body, 0.35f));
    c.beginPath();
    for (int i = 0; i < 10; ++i) addDot(c, 20.f + 980.f * hash01(i + 800), 14.f + 60.f * hash01(i + 820));
    c.stroke(shade(t.neutral, 0.3f), 2.4f);
    // Gauge marks on the far wall: the decades (100 Hz, 1 kHz, 10 kHz), and the 0 dB line.
    c.beginPath();
    for (int d = 1; d <= 3; ++d) {
        const float x = axisX(float(d) / 3.f);
        c.moveTo(x, kBed - 4.f);
        c.lineTo(x, kBed - 26.f);
    }
    for (float x = kX0; x < kX1; x += 28.f) {
        c.moveTo(x, waterY(0.75f));
        c.lineTo(x + 12.f, waterY(0.75f));
    }
    c.stroke(mix(t.background, t.body, 0.9f), stroke::kHair);

    // ---- the bypass pipe (R2 orange: mix): round the gate, pouring the dry sound back ----
    {
        const Color col = tint(in, 3, 1, shade(t.neutral, 0.3f));
        const float w = in.altRow ? lineFor(in, 3, 1) : stroke::kHair * 1.6f;
        const float py = 58.f;
        const float outX = 960.f;
        // A hollow pipe: its walls, then its bore.
        const float bore = 12.f;
        c.beginPath();
        c.moveTo(14.f, 136.f);
        c.lineTo(14.f, py);
        c.lineTo(outX, py);
        c.lineTo(outX, py + 40.f);
        c.stroke(col, bore + 2.f * w);
        c.beginPath();
        c.moveTo(14.f, 136.f);
        c.lineTo(14.f, py);
        c.lineTo(outX, py);
        c.lineTo(outX, py + 40.f);
        c.stroke(t.background, bore);
        // The valve: turned shut at full mix.
        c.beginPath();
        addWheel(c, 120.f, py - 16.f, 11.f, mixv * kPi);
        c.moveTo(120.f, py - 5.f);
        c.lineTo(120.f, py);
        c.stroke(col, w);
        // What it pours, the more the drier.
        const float dry = 1.f - mixv;
        if (dry > 0.01f) {
            const float sy = surfaceAt(outX);
            const float ph = st.flow.frac();
            c.beginPath();
            for (int k = 0; k < 4; ++k) {
                const float f = fract(float(k) / 4.f + ph);
                const float y = py + 42.f + (sy - py - 42.f) * f;
                c.moveTo(outX, y);
                c.lineTo(outX, std::fmin(y + 14.f, sy));
            }
            c.stroke(col, 2.f + 7.f * dry);
        }
    }

    // ---- the water: the response, from 20 Hz to 20 kHz ----
    c.beginPath();
    c.moveTo(kX0, kBed);
    for (int i = 0; i <= n; ++i) c.lineTo(axisX(float(i) / float(n)), wy[i]);
    c.lineTo(kX1, kBed);
    c.closePath();
    c.fillLinear(0.f, kBed - kUnity, 0.f, kBed, mix(t.background, t.body, 0.75f), mix(t.background, t.body, 0.3f));
    // Ripples on it while it sounds.
    {
        const float ph = st.flow.frac() * kTau;
        c.beginPath();
        for (int i = 0; i <= n; ++i) {
            const float x = axisX(float(i) / float(n));
            const float y = wy[i] + (sounding ? 1.6f * act * std::sin(x * 0.07f - ph * 2.f) : 0.f);
            if (i == 0) c.moveTo(x, y);
            else c.lineTo(x, y);
        }
        c.stroke(t.neutral, stroke::kLine);
    }

    // ---- the weir walls (R2 blue: kind) ----
    {
        const Color col = tint(in, 0, 1, mix(t.background, t.body, 0.95f));
        const float h = 58.f;
        float w4[4] = {0.f, 0.f, 0.f, 0.f};
        int k0 = int(kind);
        if (k0 > 2) k0 = 2;
        w4[k0] = 1.f - (kind - float(k0));
        w4[k0 + 1] = kind - float(k0);
        // How tall each side's wall stands: the side that is held back.
        const float right = w4[0] + w4[1], left = w4[1] + w4[2], pier = w4[3];
        float bx[3], bw[3], bh[3];
        int walls = 0;
        if (right > 0.02f) { bx[walls] = gateX + 14.f; bw[walls] = 70.f; bh[walls++] = h * right; }
        if (left > 0.02f) { bx[walls] = gateX - 84.f; bw[walls] = 70.f; bh[walls++] = h * left; }
        if (pier > 0.02f) { bx[walls] = gateX - 12.f; bw[walls] = 24.f; bh[walls++] = h * 1.4f * pier; }
        for (int i = 0; i < walls; ++i) c.fillRect(bx[i], kBed - bh[i], bw[i], bh[i], mix(t.background, t.body, 0.7f));
        // Courses of stone, then the outline.
        c.beginPath();
        for (int i = 0; i < walls; ++i)
            for (float y = kBed - 16.f; y > kBed - bh[i] + 4.f; y -= 16.f) {
                c.moveTo(bx[i] + 3.f, y);
                c.lineTo(bx[i] + bw[i] - 3.f, y);
            }
        c.stroke(mix(t.background, t.body, 1.f), stroke::kHair);
        c.beginPath();
        for (int i = 0; i < walls; ++i) c.rect(bx[i], kBed - bh[i], bw[i], bh[i]);
        c.stroke(col, in.altRow ? lineFor(in, 0, 1) : stroke::kHair * 1.4f);
    }

    // ---- the eddy (green: resonance), against the gate on the side the water stands ----
    {
        const Color col = mainRow ? hueColor(1) : shade(t.neutral, 0.55f);
        const float side = highSide ? 1.f : -1.f;
        const float ex = gateX + side * (34.f + 22.f * res);
        const float ey = std::fmin(surfaceAt(ex) + 24.f + 20.f * res, kBed - 12.f);
        const float r = 6.f + 26.f * res;
        const float turns = 1.2f + 2.3f * res;
        const float spin = st.eddy.frac() * kTau * side;
        c.beginPath();
        const int m = 40;
        for (int i = 0; i <= m; ++i) {
            const float f = float(i) / float(m);
            const float a = spin + f * turns * kTau * side;
            const float rr = r * (0.15f + 0.85f * f);
            const float x = ex + rr * std::cos(a), y = ey + rr * std::sin(a) * 0.55f;
            if (i == 0) c.moveTo(x, y);
            else c.lineTo(x, y);
        }
        c.stroke(col, mainRow ? lineFor(in, 1, 0) : stroke::kHair * 1.6f);
    }

    // ---- the gate (blue: cutoff) ----
    {
        const Color col = mainRow ? hueColor(0) : shade(t.neutral, 0.6f);
        const float w = mainRow ? lineFor(in, 0, 0) : stroke::kLine;
        const float sy = surfaceAt(gateX);
        // The knob's own place on the rail, when the follower or wobble has moved the gate.
        if (std::fabs(knobX - gateX) > 3.f) {
            c.beginPath();
            c.moveTo(knobX, kRail - 14.f);
            c.lineTo(knobX - 6.f, kRail - 24.f);
            c.lineTo(knobX + 6.f, kRail - 24.f);
            c.closePath();
            c.fill(mainRow ? shade(col, 0.6f) : shade(t.neutral, 0.4f));
        }
        // The rail the gate runs on.
        c.line(kX0, kRail, kX1, kRail, mix(t.background, t.body, 1.f), stroke::kLine);
        // Frame, plank, and wheel.
        const float plankBot = std::fmin(sy + 18.f, kBed - 30.f);
        c.beginPath();
        c.rect(gateX - 13.f, kRail + 18.f, 26.f, plankBot - kRail - 18.f);
        c.fill(mix(t.background, col, 0.28f));
        c.beginPath();
        c.moveTo(gateX - 20.f, kBed);
        c.lineTo(gateX - 20.f, kRail);
        c.lineTo(gateX + 20.f, kRail);
        c.lineTo(gateX + 20.f, kBed);
        c.rect(gateX - 13.f, kRail + 18.f, 26.f, plankBot - kRail - 18.f);
        c.moveTo(gateX, kRail);
        c.lineTo(gateX, kRail + 18.f);
        addWheel(c, gateX, kRail - 16.f, 13.f, cutNow * 9.f);
        c.stroke(col, w);
        // The water spills under the plank.
        c.beginPath();
        c.moveTo(gateX - 13.f, plankBot + 4.f);
        c.lineTo(gateX + 13.f, plankBot + 4.f);
        c.stroke(shade(t.neutral, 0.6f), stroke::kHair * 1.4f);
    }

    // ---- the pendulum (R2 white: wobble) ----
    {
        const Color col = tint(in, 2, 1, shade(t.neutral, 0.38f));
        const float w = in.altRow ? lineFor(in, 2, 1) : stroke::kHair * 1.4f;
        // Synced (fast) wobbles hang on a shorter rod.
        const float len = wobble >= 0.6f ? 30.f : 58.f - 20.f * wobble;
        // It swings with the wobble's offset on the cutoff now, as far as the depth goes.
        const float depth = sat(wobble * 5.f);
        const float a = sounding ? 0.7f * depth * clamp(l.v[kLiveWobble], -1.f, 1.f) : 0.f;
        const float px = gateX + 30.f, py = kRail + 4.f;
        const float bx = px + len * std::sin(a), by = py + len * std::cos(a);
        c.beginPath();
        c.moveTo(gateX + 20.f, py);
        c.lineTo(px, py);
        c.lineTo(bx, by);
        c.stroke(col, w);
        c.fillCircle(bx, by, 4.f + 5.f * wobble, col);
    }

    // ---- the float and its lever (white: follow; R2 green: speed) ----
    {
        const Color col = mainRow ? hueColor(2) : shade(t.neutral, 0.55f);
        const float w = mainRow ? lineFor(in, 2, 0) : stroke::kLine;
        const float amount = (follow - 0.5f) * 2.f;              // -1 shut .. +1 open
        const float side = highSide ? 1.f : -1.f;                // upstream of the gate
        const float reach = 60.f + 120.f * std::fabs(amount);
        const float fx = clamp(gateX + side * reach, kX0 + 16.f, kX1 - 16.f);
        const float env = sounding ? sat(l.v[kLiveEnvelope]) : 0.f;
        const float fy = surfaceAt(fx) - 6.f - 34.f * env;      // rides up with loudness
        // Rings: the slower it lets go, the further they spread (R2 green).
        if (in.altRow || sounding) {
            const Color rc = in.altRow ? hueDim(1) : shade(t.neutral, 0.3f);
            const int rings = 1 + int(speed * 3.f);
            c.beginPath();
            for (int k = 0; k < rings; ++k) {
                const float r = 16.f + (12.f + 26.f * speed) * float(k + 1);
                c.ellipse(fx, surfaceAt(fx), r, r * 0.18f);
            }
            c.stroke(rc, in.altRow ? lineFor(in, 1, 1) : stroke::kHair);
        }
        // The lever: from the gate's post to the float. An arrowhead at the gate shows what it
        // does as the float rises: pushes the gate open (pointing at the gate) or pulls it
        // shut (pointing back at the float). At the middle it hangs slack.
        c.beginPath();
        const float hx = gateX + side * 20.f, hy = kRail + 40.f;
        if (std::fabs(amount) > 0.03f) {
            c.moveTo(hx, hy);
            c.lineTo(fx, fy - 9.f);
            float ux = hx - fx, uy = hy - (fy - 9.f);
            const float len = std::sqrt(ux * ux + uy * uy) + 1e-6f;
            ux /= len;
            uy /= len;
            const float d = amount > 0.f ? 1.f : -1.f;          // along the lever, towards the gate
            const float tipX = amount > 0.f ? hx : hx - ux * 16.f, tipY = amount > 0.f ? hy : hy - uy * 16.f;
            const float bx = tipX - d * ux * 12.f, by = tipY - d * uy * 12.f;
            c.moveTo(bx - uy * 7.f, by + ux * 7.f);
            c.lineTo(tipX, tipY);
            c.lineTo(bx + uy * 7.f, by - ux * 7.f);
        } else {
            c.moveTo(hx, hy);
            c.quadTo((hx + fx) * 0.5f, std::fmax(hy, fy) + 20.f, fx, fy - 9.f);
        }
        c.stroke(col, w * 0.8f);
        c.fillCircle(fx, fy, 9.f, col);
    }

    // ---- the feed pipe (orange: drive) ----
    {
        const Color col = mainRow ? hueColor(3) : shade(t.neutral, 0.55f);
        const float w = mainRow ? lineFor(in, 3, 0) : stroke::kLine;
        const float px = 30.f, py = 150.f;
        const float sy = surfaceAt(kX0 + 40.f);
        c.beginPath();
        c.rect(0.f, py - 14.f, px, 28.f);
        c.fill(mix(t.background, col, 0.3f));
        c.stroke(col, w);
        // The jet: streams of water falling in a curve, more of them and rougher with drive;
        // they run while there is sound.
        const float ph = st.flow.frac();
        const int streams = 1 + int(drive * 4.f + 0.5f);
        c.beginPath();
        const int m = 12;
        for (int s = 0; s < streams; ++s) {
            const float off = (float(s) - 0.5f * float(streams - 1)) * 5.f;
            for (int i = 0; i <= m; ++i) {
                const float f = float(i) / float(m);
                const float x = px + (50.f + off * 2.f) * f + 10.f * f * f;
                const float y = py + off * 0.6f + (sy - py - off * 0.6f) * f * f;
                const float rough = drive * 5.f * std::sin(f * 9.f + ph * kTau + float(s) * 1.7f) * f;
                if (i == 0) c.moveTo(x, y);
                else c.lineTo(x + rough, y);
            }
        }
        c.stroke(mix(t.background, col, 0.8f), 2.5f + 1.5f * drive);
        // Spray where it lands.
        if (drive > 0.05f) {
            c.beginPath();
            const int drops = 2 + int(drive * 10.f);
            for (int k = 0; k < drops; ++k) {
                const float a = kPi + kPi * hash01(k + 900);
                const float r = (8.f + 30.f * drive) * (0.4f + 0.6f * fract(hash01(k + 910) + ph));
                addDot(c, px + 60.f + r * std::cos(a), sy + r * std::sin(a) * 0.7f);
            }
            c.stroke(col, 3.5f);
        }
    }

    // The bed.
    c.line(0.f, kBed, kW, kBed, shade(t.neutral, 0.45f), stroke::kLine);
    c.beginPath();
    c.rect(0.f, kBed + 2.f, kW, kH - kBed - 2.f);
    c.fill(mix(t.background, t.panel, 0.8f));
    c.beginPath();
    for (int i = 0; i < 14; ++i) {
        const float x = 20.f + 984.f * hash01(i + 950), y = kBed + 14.f + 40.f * hash01(i + 960);
        c.moveTo(x - 8.f, y);
        c.lineTo(x + 8.f, y);
    }
    c.stroke(mix(t.background, t.body, 0.9f), stroke::kHair * 1.4f);

    c.restore();
}

}  // namespace nr
