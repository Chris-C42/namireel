// SPDX-License-Identifier: GPL-3.0-or-later
// nami.flotsam: a strand after the tide. Sixteen finds lie along it in two rows, one for each
// pad (pads 1 to 8 near, 9 to 16 further up the sand); a find glows while its pad sounds, and a
// pad with no sample leaves only a dent in the sand. The wash coming in over the sand is the
// shape of the sample on the pad the pages show (its outline across its whole length), and the
// stretch the pad plays is the lighter water between two stakes.
//
// Page "pad", main row:
//   blue    pad       the ring round the find the pages show
//   green   sample    the wash's line: the sample's outline
//   white   start     the stake where the pad's stretch starts
//   orange  end       the stake where it ends
// R2 row:
//   blue    tune      a pole beside the find, up for higher, down for lower
//   green   level     a second ring round the find, wider for louder
//   white   pan       a pennant on the find's pole leaning the way it pans
//   orange  reverse   an arrow along the wash, the way the stretch plays
// Page "lo-fi":
//   blue    rate      the wash drawn in steps, coarser as the rate falls
//   green   bits      its heights held to fewer levels
//   white   decay     the wash fades along the stretch as the pad dies away
// Page "kit":
//   blue    kit       the crate the finds came out of, at the end of the strand
//   green   chop      cuts through the wash, one per slice
//   white   tone      the sun: high for open, low for dark
//   orange  volume    the height of the wash
//   R2: blue pitch (the tide's arrow), green drive (foam on the crest), white choke (a line
//   joining the finds: one sounds at a time)
// Live: the outline (scope[0..111]), each pad's play position (scope[112..127]; -0.5 silent, -1
// no sample), and the pad lights (v[0..15]).
#include <cmath>

#include "ui/scene.h"
#include "ui/scenes/scene_util.h"

namespace nr {

namespace {

using namespace scenes;

const float kW = 1024.f, kH = 512.f;
const float kHorizon = 150.f;
const float kWashY = 300.f;              // the wash's foot, where it meets the sand
const float kWashH = 120.f;              // its height at full outline
const float kX0 = 96.f, kX1 = 928.f;     // the sample's length across
const float kSandY = 301.f;
const int kOutline = 112;                // Flotsam::kOutline

// Flotsam's parameters (engines/inst/flotsam.h).
const int kPad = 0, kStart = 2, kEnd = 3, kTune = 4, kLevel = 5, kPan = 6, kReverse = 7;
const int kRate = 8, kBits = 9, kDecay = 10;
const int kChop = 17, kTone = 18, kVolume = 19, kPitch = 20, kDrive = 21, kChoke = 22;

struct State {
    Phase swell;
};
State& state() {
    static State s;
    return s;
}

float washX(float u) { return kX0 + (kX1 - kX0) * u; }

float outlineAt(const LiveState& l, float u) {
    const float f = sat(u) * float(kOutline - 1);
    int i = int(f);
    if (i > kOutline - 2) i = kOutline - 2;
    const float t = f - float(i);
    return sat(l.scope[i] + (l.scope[i + 1] - l.scope[i]) * t);
}

// Where the find for a pad lies.
void findAt(int pad, float& x, float& y) {
    const int col = pad % 8, row = pad / 8;
    x = 150.f + 104.f * float(col) + 10.f * (hash01(pad + 40) - 0.5f);
    y = (row == 0 ? 452.f : 378.f) + 8.f * (hash01(pad + 60) - 0.5f);
}

// One of six kinds of find, added to the path: a bottle, a float, a crate, a shell, a coil of
// rope, a plank.
void addFind(Canvas& c, int pad, float x, float y) {
    switch (pad % 6) {
    case 0:   // a bottle lying down
        c.roundedRect(x - 16.f, y - 6.f, 24.f, 12.f, 5.f);
        c.rect(x + 8.f, y - 3.f, 8.f, 6.f);
        break;
    case 1:   // a float
        c.circle(x, y, 10.f);
        c.moveTo(x - 10.f, y);
        c.lineTo(x + 10.f, y);
        break;
    case 2:   // a crate
        c.rect(x - 12.f, y - 10.f, 24.f, 20.f);
        c.moveTo(x - 12.f, y - 10.f);
        c.lineTo(x + 12.f, y + 10.f);
        break;
    case 3:   // a shell
        c.moveTo(x - 13.f, y + 7.f);
        c.quadTo(x, y - 18.f, x + 13.f, y + 7.f);
        c.closePath();
        c.moveTo(x, y + 7.f);
        c.lineTo(x, y - 5.f);
        break;
    case 4:   // a coil of rope
        c.circle(x, y, 11.f);
        c.circle(x, y, 5.f);
        break;
    default:  // a plank
        c.rect(x - 18.f, y - 4.f, 36.f, 8.f);
        break;
    }
}

}  // namespace

void drawFlotsamScene(Canvas& c, const SceneInput& in) {
    const Theme& t = theme();
    const LiveState& l = *in.live;
    State& st = state();
    const int page = in.page;
    const int shown = stepOf(pv(in, kPad), 16);
    const bool main = !in.altRow;
    const float act = activity(l);
    st.swell.advance(in.dt, act > 0.01f ? 0.4f : 0.f);
    const float bob = 3.f * act * std::sin(st.swell.frac() * kTau);

    float s0 = pv(in, kStart), s1 = pv(in, kEnd);
    if (s1 < s0) std::swap(s0, s1);
    const float volume = 0.35f + 0.65f * pv(in, kVolume);
    const bool loaded = l.scope[kOutline + shown] > -0.75f;

    c.save();
    fitBox(c, in.area, kW, kH);

    // Sky and sun (kit page white: tone).
    c.beginPath();
    c.rect(0.f, 0.f, kW, kHorizon);
    c.fillLinear(0.f, 0.f, 0.f, kHorizon, t.background, mix(t.background, t.body, 0.45f));
    {
        const bool toneShown = page == 2 && main;
        const float tone = pv(in, kTone);
        const Color col = toneShown ? hueColor(2) : shade(t.neutral, 0.5f);
        const float sy = lerp(kHorizon + 10.f, 46.f, tone);
        c.save();
        c.clip(0.f, 0.f, kW, kHorizon);
        glow(c, 860.f, sy, 18.f, 70.f + 60.f * tone, col.alpha(0.12f + 0.12f * tone));
        c.fillCircle(860.f, sy, 24.f, col);
        if (toneShown && isTouched(in, 2, 0)) c.strokeCircle(860.f, sy, 32.f, col, stroke::kLine);
        c.restore();
    }

    // ---- the wash: the shown pad's sample outline ----
    const int n = 96;
    // Lo-fi page: steps for the rate, levels for the bits.
    const float rate = pv(in, kRate);
    const int bitsStep = stepOf(pv(in, kBits), 9);
    const int steps = rate > 0.0005f ? int(8.f + 88.f * (1.f - rate) * (1.f - rate)) : 0;
    const int levels = bitsStep > 0 ? (10 - bitsStep) * 2 : 0;
    auto heightAt = [&](float u) {
        if (steps > 0) u = (std::floor(u * float(steps)) + 0.5f) / float(steps);
        float h = loaded ? outlineAt(l, u) : 0.04f;
        if (levels > 0) h = std::floor(h * float(levels) + 0.5f) / float(levels);
        return kWashY + bob - kWashH * volume * (0.06f + 0.94f * h);
    };
    // The sea, then the wash over its whole length, then (below) the stretch that plays.
    c.beginPath();
    c.rect(0.f, kHorizon, kW, kWashY - kHorizon);
    c.fillLinear(0.f, kHorizon, 0.f, kWashY, mix(t.background, t.body, 0.5f), mix(t.background, t.body, 0.85f));
    c.beginPath();
    c.moveTo(kX0, kWashY);
    for (int i = 0; i <= n; ++i) {
        const float u = float(i) / float(n);
        c.lineTo(washX(u), heightAt(u));
    }
    c.lineTo(kX1, kWashY);
    c.closePath();
    c.fill(mix(t.panel, t.neutral, 0.1f));

    // The stretch the pad plays, lighter; on the lo-fi page it fades as the pad dies away.
    const float xs = washX(s0), xe = washX(s1);
    {
        c.save();
        c.clip(xs, kHorizon, xe - xs, kWashY - kHorizon + 4.f);
        c.beginPath();
        c.moveTo(xs, kWashY);
        for (int i = 0; i <= n; ++i) {
            const float u = float(i) / float(n);
            if (u >= s0 - 0.02f && u <= s1 + 0.02f) c.lineTo(washX(u), heightAt(u));
        }
        c.lineTo(xe, kWashY);
        c.closePath();
        const float decay = pv(in, kDecay);
        const Color lit = mix(t.panel, t.neutral, 0.3f);
        if (page == 1 && decay < 0.999f) {
            const Color col = main ? hueDim(2) : lit;
            c.fillLinear(xs, 0.f, xs + (xe - xs) * (0.1f + 0.9f * decay), 0.f, col, col.alpha(0.f));
        } else {
            c.fill(lit);
        }
        c.restore();
    }
    // The wash's line (page "pad", green: the sample).
    {
        c.beginPath();
        for (int i = 0; i <= n; ++i) {
            const float u = float(i) / float(n);
            if (i == 0) c.moveTo(washX(u), heightAt(u));
            else c.lineTo(washX(u), heightAt(u));
        }
        Color col = shade(t.neutral, 0.7f);
        float w = stroke::kLine;
        if (page == 0 && main) {
            col = hueColor(1);
            w = lineFor(in, 1, 0);
        } else if (page == 1 && main && (steps > 0 || levels > 0)) {
            col = hueColor(steps > 0 ? 0 : 1);
        }
        c.stroke(col, w);
    }
    // Foam on the crest (kit page R2 green: drive).
    if (page == 2 && pv(in, kDrive) > 0.01f) {
        const float drive = pv(in, kDrive);
        c.beginPath();
        const int dots = 6 + int(30.f * drive);
        for (int k = 0; k < dots; ++k) {
            const float u = hash01(k + 200);
            addDot(c, washX(u), heightAt(u) - 4.f - 6.f * hash01(k + 300));
        }
        c.stroke(in.altRow ? hueDim(1) : shade(t.neutral, 0.6f), 4.f);
    }
    // Chops (kit page green): cuts through the wash, one per slice.
    {
        const int chop = stepOf(pv(in, kChop), 3);
        if (chop > 0) {
            const int slices = chop == 2 ? 16 : 8;
            c.beginPath();
            for (int k = 1; k < slices; ++k) {
                const float x = washX(float(k) / float(slices));
                c.moveTo(x, kWashY + 6.f);
                c.lineTo(x, heightAt(float(k) / float(slices)) - 10.f);
            }
            c.stroke(page == 2 && main ? hueColor(1) : shade(t.neutral, 0.4f), stroke::kHair * 1.5f);
        }
    }
    // The stakes: start (white) and end (orange).
    {
        const bool on = page == 0 && main;
        c.line(xs, kWashY + 8.f, xs, heightAt(s0) - 22.f, on ? hueColor(2) : shade(t.neutral, 0.55f),
               on ? lineFor(in, 2, 0) : stroke::kLine);
        c.line(xe, kWashY + 8.f, xe, heightAt(s1) - 22.f, on ? hueColor(3) : shade(t.neutral, 0.55f),
               on ? lineFor(in, 3, 0) : stroke::kLine);
    }
    // Which way it plays (page "pad" R2 orange: reverse).
    if (page == 0 && in.altRow) {
        const bool rev = stepOf(pv(in, kReverse), 2) == 1;
        const float y = kHorizon + 22.f, a = rev ? xe : xs, b = rev ? xs : xe, d = rev ? -1.f : 1.f;
        c.beginPath();
        c.moveTo(a, y);
        c.lineTo(b, y);
        c.moveTo(b - d * 12.f, y - 8.f);
        c.lineTo(b, y);
        c.lineTo(b - d * 12.f, y + 8.f);
        c.stroke(hueDim(3), lineFor(in, 3, 1));
    }
    // The tide's arrow (kit page R2 blue: pitch).
    if (page == 2 && in.altRow) {
        const float k = pv(in, kPitch) * 2.f - 1.f;
        const float x = 60.f, y = kWashY - 40.f, len = 10.f + 50.f * std::fabs(k), d = k < 0.f ? 1.f : -1.f;
        c.beginPath();
        c.moveTo(x, y);
        c.lineTo(x, y + d * len);
        c.moveTo(x - 8.f, y + d * (len - 10.f));
        c.lineTo(x, y + d * len);
        c.lineTo(x + 8.f, y + d * (len - 10.f));
        c.stroke(hueDim(0), lineFor(in, 0, 1));
    }
    // The shown pad's play position: a glint on the wash.
    {
        const float pos = l.scope[kOutline + shown];
        if (pos >= 0.f) {
            const float x = washX(pos);
            glow(c, x, heightAt(pos), 3.f, 30.f + 30.f * act, t.neutral.alpha(0.5f));
            c.line(x, kWashY + 4.f, x, heightAt(pos) - 6.f, t.neutral, stroke::kLine);
        }
    }

    // ---- the sand and the finds ----
    c.beginPath();
    c.rect(0.f, kSandY, kW, kH - kSandY);
    c.fillLinear(0.f, kSandY, 0.f, kH, mix(t.background, t.body, 0.6f), mix(t.background, t.body, 0.3f));
    c.line(0.f, kSandY, kW, kSandY, shade(t.neutral, 0.35f), stroke::kHair);
    // The crate the kit came out of (kit page blue).
    {
        const bool on = page == 2 && main;
        const Color col = on ? hueColor(0) : shade(t.neutral, 0.4f);
        c.strokeRect(36.f, 400.f, 46.f, 40.f, col, on ? lineFor(in, 0, 0) : stroke::kLine);
        c.line(36.f, 412.f, 82.f, 412.f, col, stroke::kHair, Cap::Butt);
    }
    // Choke (kit page R2 white): a line joining every find with a sample.
    if (page == 2 && stepOf(pv(in, kChoke), 2) == 1) {
        c.beginPath();
        bool first = true;
        for (int p = 0; p < 16; ++p) {
            if (l.scope[kOutline + p] < -0.75f) continue;
            float x, y;
            findAt(p, x, y);
            if (first) c.moveTo(x, y + 14.f);
            else c.lineTo(x, y + 14.f);
            first = false;
        }
        c.stroke(in.altRow ? hueDim(2) : shade(t.neutral, 0.35f), stroke::kHair * 1.5f);
    }
    // Lights first, under the finds.
    for (int p = 0; p < 16; ++p) {
        const float v = sat(l.v[p]);
        if (v < 0.02f) continue;
        float x, y;
        findAt(p, x, y);
        glow(c, x, y, 4.f, 20.f + 34.f * v, t.neutral.alpha(0.2f + 0.5f * v));
    }
    // Dents where a pad has nothing, and the finds, each set in one stroke.
    c.beginPath();
    bool anyDent = false;
    for (int p = 0; p < 16; ++p) {
        if (l.scope[kOutline + p] > -0.75f) continue;
        float x, y;
        findAt(p, x, y);
        c.ellipse(x, y + 4.f, 14.f, 4.f);
        anyDent = true;
    }
    if (anyDent) c.stroke(shade(t.neutral, 0.22f), stroke::kHair);
    c.beginPath();
    for (int p = 0; p < 16; ++p) {
        if (l.scope[kOutline + p] < -0.75f) continue;
        float x, y;
        findAt(p, x, y);
        addFind(c, p, x, y);
    }
    c.stroke(shade(t.neutral, 0.7f), stroke::kLine);

    // The shown pad: its ring (page "pad" blue), and on R2 its pole, level ring, and pennant.
    {
        float x, y;
        findAt(shown, x, y);
        const bool on = page == 0 && main;
        c.strokeCircle(x, y, 26.f, on ? hueColor(0) : shade(t.neutral, 0.6f), on ? lineFor(in, 0, 0) : stroke::kHair * 1.5f);
        if (page == 0 && in.altRow) {
            const float tune = (float(stepOf(pv(in, kTune), 49)) - 24.f) / 24.f;
            const float px = x + 34.f, top = y - 40.f * tune;
            c.line(px, y, px, top - (tune == 0.f ? 6.f : 0.f), hueDim(0), lineFor(in, 0, 1));
            c.strokeCircle(x, y, 30.f + 18.f * pv(in, kLevel), hueDim(1), lineFor(in, 1, 1));
            const float pan = pv(in, kPan) * 2.f - 1.f;
            c.beginPath();
            c.moveTo(px, top - 6.f);
            c.lineTo(px + 22.f * pan, top - 1.f);
            c.lineTo(px, top + 4.f);
            c.stroke(hueDim(2), lineFor(in, 2, 1));
        }
    }

    c.restore();
}

}  // namespace nr
