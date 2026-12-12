// SPDX-License-Identifier: GPL-3.0-or-later
// nami.spindrift, page 0 (SHIMMER): a headland at dusk, someone flying a kite from the cliff, and
// the sea below throwing up spindrift. Above the waves ride their echoes, the shifted voices:
// copies of the water's own line, as high above it as the interval (or sunk below it for an
// interval down), their waves as much shorter (or longer). The spray climbing off the sea is
// the shimmer's tail.
//
//   blue    interval  the voice: the echo of the waves, high for up, deep for down, its waves
//                     shorter or longer by the pitch ratio
//   green   detune    its twin: a second echo, drawn apart as the detune grows
//   white   shimmer   the spray: how much of it rises off the sea
//   orange  mix       the kite: lying on the cliff top with the dry sound, flying high with the
//                     effect
// R2 row:
//   blue    decay     the mist bank on the horizon: taller for a longer tail
//   green   tone      glints in the spray: none when dark, many when bright
//   white   rise      how high the spray climbs, and how fast
//   orange  spread    two marker posts in the water at either side of the spray, and the two
//                     echoes drawn apart left and right
// Live: the sea's line is the recent output (LiveState::scope); the echoes are that line drawn
// at the shifted pitch, as tall as the voices are loud (v[4]); the spray is as thick as the tail
// is loud (v[3]) and climbs as the loop feeds it (v[10]).
#include <cmath>

#include "engines/fx/spindrift.h"
#include "ui/scene.h"
#include "ui/scenes/scene_util.h"

namespace nr {

namespace {

using namespace scenes;

const float kW = 1024.f, kH = 512.f;
const float kHorizon = 196.f;
const float kSea = 372.f;           // the still water line
const float kCliff = 176.f;         // the cliff's seaward edge
const float kCliffTop = 226.f;
const float kSpan0 = 200.f, kSpan1 = 1024.f;   // the sea's line runs from the cliff's foot

struct State {
    Phase spray, flutter;
};
State& state() {
    static State s;
    return s;
}

// The sea's line at u (0..1 along it), from the scope, or a gentle swell at rest.
float seaAt(const LiveState& l, bool sounding, float u) {
    if (sounding) return scopeLerp(l, u - std::floor(u));
    return 0.35f * std::sin(kTau * 5.f * u);
}

// One echo: the sea's line at `ratio` times its pitch, centred at height y, as tall as amp.
void addEcho(Canvas& c, const LiveState& l, bool sounding, float ratio, float y, float amp, float shiftX) {
    const int n = 120;
    for (int i = 0; i <= n; ++i) {
        const float u = float(i) / float(n);
        const float x = kSpan0 + (kSpan1 - kSpan0) * u + shiftX;
        const float v = seaAt(l, sounding, u * ratio);
        const float yy = y - amp * v * smoothstep01(u * 6.f);
        if (i == 0) c.moveTo(x, yy);
        else c.lineTo(x, yy);
    }
}

}  // namespace

void drawSpindriftScene(Canvas& c, const SceneInput& in) {
    const Theme& t = theme();
    const LiveState& l = *in.live;
    State& st = state();
    const int base = in.page * 8;
    const int step = stepOf(pv(in, base + Spindrift::kInterval), Spindrift::kIntervals);
    const float semis = (float)Spindrift::semitonesOf(step);
    const float detune = pv(in, base + Spindrift::kDetune), shimmer = pv(in, base + Spindrift::kShimmer);
    const float mixv = pv(in, base + Spindrift::kMix);
    const float decay = pv(in, base + Spindrift::kDecay), tone = pv(in, base + Spindrift::kTone);
    const float rise = pv(in, base + Spindrift::kRise), spread = pv(in, base + Spindrift::kSpread);
    const bool mainRow = !in.altRow;
    const bool sounding = l.level > 0.f;
    const float act = activity(l);
    const float tail = sounding ? sat(l.v[Spindrift::kLiveTail]) : 0.f;
    const float voices = sounding ? sat(l.v[Spindrift::kLiveVoices]) : 0.f;
    const float climb = sounding ? sat(l.v[Spindrift::kLiveClimb]) : 0.f;

    st.spray.advance(in.dt, sounding ? 0.12f + 0.35f * rise + 0.2f * climb : 0.f);
    st.flutter.advance(in.dt, sounding ? 2.2f : 0.3f);

    c.save();
    fitBox(c, in.area, kW, kH);

    // ---- sky, moon, stars ----
    c.beginPath();
    c.rect(0.f, 0.f, kW, kHorizon);
    c.fillLinear(0.f, 0.f, 0.f, kHorizon, t.background, mix(t.background, t.body, 0.55f));
    c.beginPath();
    for (int i = 0; i < 16; ++i) addDot(c, 220.f + 790.f * hash01(i + 3100), 12.f + 120.f * hash01(i + 3120));
    c.stroke(shade(t.neutral, 0.3f), 2.4f);
    glow(c, 880.f, 64.f, 8.f, 60.f, t.neutral.alpha(0.08f));
    c.beginPath();
    c.circle(880.f, 64.f, 18.f);
    c.fill(shade(t.neutral, 0.5f));

    // ---- the mist bank (R2 blue: decay): soft rolls along the horizon ----
    {
        const Color col = tint(in, 0, 1, shade(t.neutral, 0.22f));
        const float w = in.altRow ? lineFor(in, 0, 1) : stroke::kHair * 1.3f;
        const float h = 8.f + 70.f * decay;
        // Rolls of uneven width and height, each overlapping the last.
        auto addBank = [&](bool closed) {
            const int rolls = 6;
            float widths[rolls], sum = 0.f;
            for (int i = 0; i < rolls; ++i) sum += (widths[i] = 0.5f + hash01(i + 3210));
            float xa = kCliff;
            if (closed) c.moveTo(xa, kHorizon);
            for (int i = 0; i < rolls; ++i) {
                const float xb = xa + (kW - kCliff) * widths[i] / sum;
                const float top = kHorizon - h * (0.45f + 0.55f * hash01(i + 3200));
                if (i == 0) {
                    if (closed) c.lineTo(xa, kHorizon - 2.f);
                    else c.moveTo(xa, kHorizon - 2.f);
                }
                c.cubicTo(xa + (xb - xa) * 0.05f, top, xb - (xb - xa) * 0.35f, top - 4.f, xb, kHorizon - 0.3f * h);
                xa = xb;
            }
            if (closed) {
                c.lineTo(kW, kHorizon);
                c.closePath();
            }
        };
        c.beginPath();
        addBank(true);
        c.fillLinear(0.f, kHorizon - h, 0.f, kHorizon, mix(t.background, in.altRow ? col : t.body, in.altRow ? 0.3f : 0.5f),
                     mix(t.background, t.body, 0.55f));
        c.beginPath();
        addBank(false);
        c.stroke(col, w);
    }
    c.beginPath();
    c.moveTo(kCliff, kHorizon);
    c.lineTo(kW, kHorizon);
    c.stroke(shade(t.neutral, 0.35f), stroke::kHair);

    // ---- the sea ----
    c.beginPath();
    c.rect(0.f, kHorizon, kW, kH - kHorizon);
    c.fillLinear(0.f, kHorizon, 0.f, kH, mix(t.background, t.body, 0.4f), t.background);

    // ---- the spray (white: shimmer; R2 white: rise; R2 green: tone glints) ----
    const float spanC = 640.f, spanHalf = 110.f + 250.f * spread;
    {
        const float amount = shimmer * (sounding ? tail : 0.45f);
        const int count = int(130.f * amount);
        const float height = 70.f + 230.f * rise;
        const float life = 0.35f + 0.65f * decay;   // how long a drop stays visible, of its climb
        const Color col = mainRow ? hueColor(2) : hueDim(2);
        // Drops blown up off the sea in a few plumes, each widening as it climbs; a drop is a
        // short streak along its way up.
        c.beginPath();
        for (int k = 0; k < count; ++k) {
            const int plume = k % 6;
            const float cx = spanC + spanHalf * (2.f * hash01(plume + 3290) - 1.f);
            const float ph = fract(hash01(k + 3310) + st.spray.frac() * (0.6f + 0.8f * hash01(k + 3320)));
            if (ph > life) continue;
            const float y = kSea - 10.f - height * ph * (1.f - 0.25f * ph);
            const float x = cx + (2.f * hash01(k + 3300) - 1.f) * (10.f + 60.f * ph) + 14.f * std::sin(kTau * (ph + hash01(k + 3330)));
            const float len = 3.f + 9.f * (1.f - ph);
            c.moveTo(x, y);
            c.lineTo(x - 0.25f * len, y + len);
        }
        c.stroke(col, mainRow && isTouched(in, 2, 0) ? 4.f : 3.f);
        // Glints (R2 green: tone).
        const int glints = int((sounding ? 0.4f + 0.6f * amount : 0.5f) * 12.f * tone);
        if (glints > 0 && (count > 0 || in.altRow)) {
            const Color gc = tint(in, 1, 1, shade(t.neutral, 0.6f));
            const float gw = in.altRow ? lineFor(in, 1, 1) * 0.6f : stroke::kHair;
            c.beginPath();
            for (int k = 0; k < glints; ++k) {
                const float ph = fract(hash01(k + 3400) + st.spray.frac() * 0.5f);
                const float x = spanC + spanHalf * (2.f * hash01(k + 3410) - 1.f);
                const float y = kSea - 30.f - height * ph;
                const float r = 4.f + 5.f * hash01(k + 3420) * (0.5f + 0.5f * std::sin(kTau * st.flutter.frac() + float(k)));
                c.moveTo(x - r, y);
                c.lineTo(x + r, y);
                c.moveTo(x, y - r);
                c.lineTo(x, y + r);
            }
            c.stroke(gc, gw);
        }
    }

    // ---- the marker posts (R2 orange: spread) ----
    {
        const Color col = tint(in, 3, 1, shade(t.neutral, 0.4f));
        const float w = in.altRow ? lineFor(in, 3, 1) : stroke::kHair * 1.5f;
        c.beginPath();
        for (int side = -1; side <= 1; side += 2) {
            const float x = clamp(spanC + float(side) * (spanHalf + 20.f), kSpan0 + 20.f, kW - 16.f);
            c.moveTo(x, kSea + 30.f);
            c.lineTo(x, kSea - 46.f);
            c.moveTo(x - 7.f, kSea - 46.f);
            c.lineTo(x + 7.f, kSea - 46.f);
            c.moveTo(x - 7.f, kSea - 38.f);
            c.lineTo(x + 7.f, kSea - 38.f);
        }
        c.stroke(col, w);
    }

    // ---- the echoes (blue: interval; green: detune; R2 orange moves them apart) ----
    {
        const float rA = std::pow(2.f, (semis + 0.25f * detune) / 12.f), rB = std::pow(2.f, (semis - 0.25f * detune) / 12.f);
        // Up above the water for an interval up, down in it for one down; at unison just over it.
        const float y = semis > 0.f ? kSea - 40.f - 130.f * (semis / 24.f)
                                    : (semis < 0.f ? kSea + 34.f + 80.f * (-semis / 24.f) : kSea - 30.f);
        const float amp = (sounding ? 6.f + 40.f * voices : 18.f) * (shimmer < 1.f ? 1.f : 0.25f);
        const float apart = 4.f + 22.f * detune, pan = 46.f * spread;
        c.save();
        c.clip(kSpan0 - 4.f, 0.f, kW, kH);
        c.beginPath();
        addEcho(c, l, sounding, rB, y + apart, amp, pan);
        c.stroke(mainRow ? hueColor(1) : shade(t.neutral, 0.4f), mainRow ? lineFor(in, 1, 0) : stroke::kHair * 1.5f);
        c.beginPath();
        addEcho(c, l, sounding, rA, y, amp, -pan);
        c.stroke(mainRow ? hueColor(0) : shade(t.neutral, 0.5f), mainRow ? lineFor(in, 0, 0) : stroke::kHair * 1.5f);
        c.restore();
    }

    // ---- the sea's own line: the output ----
    {
        const int n = 120;
        c.beginPath();
        for (int i = 0; i <= n; ++i) {
            const float u = float(i) / float(n);
            const float x = kSpan0 + (kSpan1 - kSpan0) * u;
            const float y = kSea - 26.f * seaAt(l, sounding, u) * smoothstep01(u * 6.f);
            if (i == 0) c.moveTo(x, y);
            else c.lineTo(x, y);
        }
        c.stroke(shade(t.neutral, sounding ? 0.55f + 0.35f * act : 0.45f), stroke::kLine);
    }

    // ---- the cliff, the flyer, and the kite (orange: mix) ----
    {
        c.beginPath();
        c.moveTo(-10.f, kH + 10.f);
        c.lineTo(-10.f, kCliffTop - 6.f);
        c.lineTo(60.f, kCliffTop - 10.f);
        c.lineTo(kCliff - 20.f, kCliffTop);
        c.lineTo(kCliff, kCliffTop + 40.f);
        c.lineTo(kCliff - 8.f, kCliffTop + 120.f);
        c.lineTo(kCliff + 22.f, kH + 10.f);
        c.closePath();
        c.fill(mix(t.panel, t.body, 0.6f));
        c.beginPath();
        c.moveTo(-10.f, kCliffTop - 6.f);
        c.lineTo(60.f, kCliffTop - 10.f);
        c.lineTo(kCliff - 20.f, kCliffTop);
        c.lineTo(kCliff, kCliffTop + 40.f);
        c.lineTo(kCliff - 8.f, kCliffTop + 120.f);
        c.lineTo(kCliff + 22.f, kH + 10.f);
        c.stroke(shade(t.neutral, 0.5f), stroke::kHair * 1.4f);
        // The flyer.
        const float fx = 92.f, fy = kCliffTop - 9.f;
        c.beginPath();
        c.moveTo(fx - 7.f, fy);
        c.lineTo(fx, fy - 18.f);
        c.lineTo(fx + 6.f, fy);
        c.moveTo(fx, fy - 18.f);
        c.lineTo(fx, fy - 36.f);
        c.lineTo(fx + 14.f, fy - 30.f);
        c.stroke(shade(t.neutral, 0.6f), stroke::kHair * 1.6f);
        c.fillCircle(fx, fy - 42.f, 5.f, shade(t.neutral, 0.6f));

        const Color col = mainRow ? hueColor(3) : shade(t.neutral, 0.5f);
        const float w = mainRow ? lineFor(in, 3, 0) : stroke::kLine;
        const float bob = (sounding ? 6.f * act : 1.5f) * std::sin(kTau * st.flutter.frac());
        const float kx = lerp(150.f, 470.f, mixv), ky = lerp(kCliffTop - 14.f, 70.f, mixv) + bob * mixv;
        const float tilt = lerp(1.2f, 0.25f, mixv);
        // The line, sagging less as the kite climbs.
        c.beginPath();
        c.moveTo(fx + 14.f, fy - 30.f);
        c.quadTo(lerp(fx + 40.f, kx - 60.f, 0.5f), lerp(fy, ky, 0.5f) + 40.f * (1.f - mixv) + 30.f, kx, ky + 26.f);
        c.stroke(shade(col, 0.55f), stroke::kHair * 1.2f);
        c.save();
        c.translate(kx, ky);
        c.rotate(tilt);
        c.beginPath();
        c.moveTo(0.f, -24.f);
        c.lineTo(15.f, -2.f);
        c.lineTo(0.f, 26.f);
        c.lineTo(-15.f, -2.f);
        c.closePath();
        c.fill(mix(t.background, col, 0.35f));
        c.stroke(col, w);
        c.beginPath();
        c.moveTo(0.f, -24.f);
        c.lineTo(0.f, 26.f);
        c.moveTo(-15.f, -2.f);
        c.lineTo(15.f, -2.f);
        // The tail with its bows, waving.
        c.moveTo(0.f, 26.f);
        for (int k = 1; k <= 4; ++k) {
            const float yy = 26.f + 16.f * float(k);
            const float xx = 7.f * std::sin(kTau * (st.flutter.frac() + 0.2f * float(k)));
            c.lineTo(xx, yy);
        }
        c.stroke(col, w * 0.7f);
        c.restore();
    }

    c.restore();
}

}  // namespace nr
