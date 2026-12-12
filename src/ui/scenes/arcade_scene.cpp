// SPDX-License-Identifier: GPL-3.0-or-later
// nami.arcade, pages 0 (ENGINE) and 2 (VIBRATO): the amusement arcade at the end of the pier, at
// night, with the big wheel behind it.
//
// ENGINE, main row:
//   blue    wave       the game screen in the window: one cycle of the sound drawn in pixels
//   green   arp        the bulbs round the sign: one group a key held, the one sounding lit, the
//                      light chasing round as the arpeggio steps; with it off, every group lit
//   white   slide      a rocket over the pier at each note: falling for a slide down onto the
//                      key, rising for one up to it, the trail as long as the slide
//   orange  raw        the screen's pixels: a fine line at clean, coarse blocks at raw
// ENGINE, R2 row:
//   blue    sweep      the pulse's width, a bar under the screen, swinging when it sweeps
//   green   speed      the chase: every so many bulbs lit, a bulb a frame each step
//   white   slide time how long the rocket's trail hangs in the air
//   orange  detune     a ghost of the picture on the screen, beside it
// VIBRATO:
//   blue    vibrato    the neon wave on the sign to the right of the door: how deep it swings
//   green   delay      the straight run of neon before the wave starts
//   white   rate       the big wheel: as many cars as the vibrato is fast, turning while it sounds
//   orange  frame      the bulbs round the door: five a side at 50 Hz, six at 60
// Live: the screen is the sound itself (LiveState::scope) and brightens with the chip's volume,
// in its steps; the near water's surface is the waveform too; a car on the wheel lights for each
// sounding voice.
#include <cmath>
#include <initializer_list>

#include "engines/inst/arcade.h"
#include "ui/scene.h"
#include "ui/scenes/scene_util.h"

namespace nr {

namespace {

using namespace scenes;

const float kW = 1024.f, kH = 512.f;
const float kHorizon = 300.f;
const float kDeck = 372.f;              // the pier's deck
const float kSurface = 456.f;           // the near water at rest
const float kSurfaceAmp = 18.f;
const float kHallX0 = 300.f, kHallX1 = 760.f, kHallTop = 150.f;
const float kSignY0 = 104.f, kSignY1 = 160.f;
const float kScreenX = 330.f, kScreenY = 214.f, kScreenW = 136.f, kScreenH = 104.f;
const float kDoorX = 530.f, kDoorW = 92.f, kDoorTop = 236.f;
const float kNeonX0 = 600.f, kNeonX1 = 744.f, kNeonY = 250.f;
const float kWheelX = 896.f, kWheelY = 196.f, kWheelR = 104.f;
const float kRocketX = 168.f;

struct State {
    Phase wheel, ambient, chase;
    float lastNotes = -1.f;
    float rocketAge = 10.f;       // seconds since the newest rocket went up
    float rocketSlide = 0.f;      // its slide, -1..1
};
State& state() {
    static State s;
    return s;
}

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

// One cycle of a wave at rest, for the screen when nothing sounds: the shape the wave makes.
float restWave(int wave, float u) {
    switch (wave) {
    case Arcade::kPulse12: return u < 0.125f ? 0.8f : -0.8f;
    case Arcade::kPulse25: return u < 0.25f ? 0.8f : -0.8f;
    case Arcade::kSquare: return u < 0.5f ? 0.8f : -0.8f;
    case Arcade::kTriangle: return 0.8f * (u < 0.5f ? 4.f * u - 1.f : 3.f - 4.f * u);
    case Arcade::kSaw: return 0.8f * (2.f * u - 1.f);
    default: return 0.8f * (2.f * hash01(int(u * 24.f) + (wave == Arcade::kMetal ? 300 : 100)) - 1.f);
    }
}

}  // namespace

void drawArcadeScene(Canvas& c, const SceneInput& in) {
    const Theme& t = theme();
    const LiveState& l = *in.live;
    State& st = state();
    const float act = activity(l);
    const bool sounding = l.voices > 0 || l.level > 0.f;

    const int wave = stepOf(pv(in, Arcade::kWave), Arcade::kWaves);
    const int arp = stepOf(pv(in, Arcade::kArp), Arcade::kArpModes);
    const float slide = pv(in, Arcade::kSlide) * 2.f - 1.f, raw = pv(in, Arcade::kRaw);
    const float sweep = pv(in, Arcade::kSweep);
    const int speed = Arcade::kSpeedFrames[stepOf(pv(in, Arcade::kSpeed), Arcade::kSpeeds)];
    const float slideTime = pv(in, Arcade::kSlideTime), detune = pv(in, Arcade::kDetune);
    const float vibrato = pv(in, Arcade::kVibrato), delay = pv(in, Arcade::kDelay), rate = pv(in, Arcade::kRate);
    const bool fifty = stepOf(pv(in, Arcade::kFrame), 2) == 1;

    // A rocket at each new note.
    if (l.v[Arcade::kLiveNotes] != st.lastNotes) {
        if (st.lastNotes >= 0.f && sounding) {
            st.rocketAge = 0.f;
            st.rocketSlide = slide;
        }
        st.lastNotes = l.v[Arcade::kLiveNotes];
    }
    st.rocketAge += in.dt;
    st.ambient.advance(in.dt, 0.35f);
    st.wheel.advance(in.dt, sounding ? 0.02f + 0.03f * rate : 0.f);
    st.chase.advance(in.dt, sounding ? 1.f : 0.f);
    const float ambient = float(st.ambient.v);

    c.save();
    fitBox(c, in.area, kW, kH);

    // ---- sky, stars, the sea ----
    c.beginPath();
    c.rect(0.f, 0.f, kW, kHorizon);
    c.fillLinear(0.f, 0.f, 0.f, kHorizon, t.background, mix(t.background, t.body, 0.36f));
    c.beginPath();
    for (int i = 0; i < 22; ++i) addDot(c, 10.f + 1000.f * hash01(i * 3 + 5), 12.f + 180.f * hash01(i * 3 + 6));
    c.stroke(shade(t.neutral, 0.25f), 2.2f);
    c.beginPath();
    c.rect(0.f, kHorizon, kW, kH - kHorizon);
    c.fillLinear(0.f, kHorizon, 0.f, kSurface, mix(t.background, t.body, 0.28f), t.background);
    c.line(0.f, kHorizon, kW, kHorizon, shade(t.neutral, 0.3f), stroke::kHair, Cap::Butt);

    // ---- the big wheel (VIBRATO white: rate) ----
    {
        const Color col = colourOf(in, 2, 0, 2, shade(t.neutral, 0.42f));
        const float w = widthOf(in, 2, 0, 2, stroke::kHair * 1.4f);
        const int cars = 4 + int(rate * 8.f + 0.5f);   // 4 .. 12: as many as the vibrato is fast
        const float turn = float(st.wheel.v) * kTau;
        c.beginPath();
        c.circle(kWheelX, kWheelY, kWheelR);
        c.circle(kWheelX, kWheelY, kWheelR * 0.18f);
        for (int k = 0; k < cars; ++k) {
            const float a = turn + kTau * float(k) / float(cars);
            c.moveTo(kWheelX, kWheelY);
            c.lineTo(kWheelX + kWheelR * std::cos(a), kWheelY + kWheelR * std::sin(a));
        }
        // The legs.
        c.moveTo(kWheelX, kWheelY);
        c.lineTo(kWheelX - 70.f, kDeck);
        c.moveTo(kWheelX, kWheelY);
        c.lineTo(kWheelX + 70.f, kDeck);
        c.stroke(col, w);
        // The cars: one lit for each sounding voice.
        const int lit = l.voices;
        c.beginPath();
        for (int k = 0; k < cars; ++k) {
            const float a = turn + kTau * float(k) / float(cars);
            const float x = kWheelX + kWheelR * std::cos(a), y = kWheelY + kWheelR * std::sin(a);
            c.roundedRect(x - 8.f, y + 2.f, 16.f, 13.f, 4.f);
        }
        c.fill(mix(t.background, col, 0.35f));
        if (lit > 0) {
            c.beginPath();
            for (int k = 0; k < cars && k < lit; ++k) {
                const float a = turn + kTau * float(k) / float(cars);
                addDot(c, kWheelX + kWheelR * std::cos(a), kWheelY + kWheelR * std::sin(a) + 8.f);
            }
            c.stroke(t.neutral, 7.f);
        }
    }

    // ---- the rocket (white: slide; R2 white: how long its trail hangs) ----
    {
        const Color col = colourOf(in, 0, 0, 2, shade(t.neutral, 0.6f));
        const Color trailCol = colourOf(in, 0, 1, 2, shade(t.neutral, 0.45f));
        const float hang = 0.25f + 1.6f * slideTime;   // seconds
        const float s = sounding || st.rocketAge < hang ? st.rocketSlide : slide;
        const float size = std::fabs(s);
        const float age = st.rocketAge;
        // From the top of its flight to the bottom (a fall for a slide down onto the key), or
        // the other way; the head moves along it over a quarter second.
        const float top = 60.f, bottom = 60.f + 230.f * size;
        const float y0 = s >= 0.f ? top : bottom, y1 = s >= 0.f ? bottom : top;
        const float x0 = kRocketX - 50.f * size, x1 = kRocketX + 50.f * size;
        if (size > 0.02f) {
            const float u = sounding || age < hang ? sat(age / 0.25f) : 1.f;
            const float fadeOut = sounding || age < hang ? sat(1.f - (age - 0.25f) / hang) : 0.35f;
            const float hx = lerp(x0, x1, u), hy = lerp(y0, y1, u);
            // The trail.
            c.beginPath();
            const int n = 12;
            for (int k = 0; k <= n; ++k) {
                const float v = u * float(k) / float(n);
                const float x = lerp(x0, x1, v), y = lerp(y0, y1, v) + 10.f * std::sin(v * kPi) * (s >= 0.f ? -1.f : 1.f);
                if (k == 0) c.moveTo(x, y);
                else c.lineTo(x, y);
            }
            c.stroke(trailCol.alpha(0.35f + 0.65f * fadeOut), widthOf(in, 0, 1, 2, stroke::kHair * 1.6f));
            // The head, and sparks where it is.
            c.fillCircle(hx, hy, 4.f + 3.f * size, col);
            if (sounding) glow(c, hx, hy, 2.f, 26.f, col.alpha(0.3f * fadeOut));
            c.beginPath();
            for (int k = 0; k < 6; ++k) {
                const float a = kTau * float(k) / 6.f + 0.3f;
                c.moveTo(hx + 7.f * std::cos(a), hy + 7.f * std::sin(a));
                c.lineTo(hx + (10.f + 8.f * size) * std::cos(a), hy + (10.f + 8.f * size) * std::sin(a));
            }
            c.stroke(col, widthOf(in, 0, 0, 2, stroke::kHair * 1.4f));
        } else {
            // No slide: the rocket waits on its stick.
            c.line(kRocketX, kDeck - 4.f, kRocketX, kDeck - 44.f, col, widthOf(in, 0, 0, 2, stroke::kHair * 1.4f));
            c.fillCircle(kRocketX, kDeck - 50.f, 5.f, col);
        }
    }

    // ---- the hall ----
    const Color hallLine = shade(t.neutral, 0.62f);
    {
        // Walls, and the roof's pediment.
        c.beginPath();
        c.moveTo(kHallX0, kDeck);
        c.lineTo(kHallX0, kHallTop);
        c.lineTo(kHallX1, kHallTop);
        c.lineTo(kHallX1, kDeck);
        c.closePath();
        c.fill(mix(t.background, t.panel, 0.95f));
        c.stroke(hallLine, stroke::kLine);
        // The sign board.
        c.beginPath();
        c.roundedRect(kHallX0 + 40.f, kSignY0, kHallX1 - kHallX0 - 80.f, kSignY1 - kSignY0, 10.f);
        c.fill(mix(t.background, t.body, 0.7f));
        c.stroke(hallLine, stroke::kHair * 1.4f);
        // Two domes on the corners.
        c.beginPath();
        for (float x : {kHallX0 + 12.f, kHallX1 - 12.f}) {
            c.moveTo(x - 18.f, kHallTop);
            c.quadTo(x, kHallTop - 46.f, x + 18.f, kHallTop);
            c.moveTo(x, kHallTop - 34.f);
            c.lineTo(x, kHallTop - 52.f);
        }
        c.stroke(hallLine, stroke::kHair * 1.4f);
    }

    // ---- the bulbs round the sign (green: arp; R2 green: speed) ----
    {
        const float sx0 = kHallX0 + 48.f, sx1 = kHallX1 - 48.f, sy0 = kSignY0 + 8.f, sy1 = kSignY1 - 8.f;
        const int along = 18, down = 3;
        const int total = 2 * (along + down);
        float bx[2 * (18 + 3)], by[2 * (18 + 3)];
        int k = 0;
        for (int i = 0; i < along; ++i, ++k) {
            bx[k] = lerp(sx0, sx1, float(i) / float(along - 1));
            by[k] = sy0;
        }
        for (int i = 1; i <= down; ++i, ++k) {
            bx[k] = sx1;
            by[k] = lerp(sy0, sy1, float(i) / float(down + 1));
        }
        for (int i = along - 1; i >= 0; --i, ++k) {
            bx[k] = lerp(sx0, sx1, float(i) / float(along - 1));
            by[k] = sy1;
        }
        for (int i = down; i >= 1; --i, ++k) {
            bx[k] = sx0;
            by[k] = lerp(sy0, sy1, float(i) / float(down + 1));
        }
        // Row 2 shows the chase's spacing (speed) in the same bulbs.
        const bool speedShown = showing(in, 0, 1);
        const Color col = speedShown ? hueDim(1) : colourOf(in, 0, 0, 1, shade(t.neutral, 0.7f));
        const Color dim = mix(t.background, speedShown ? hueDim(1) : colourOf(in, 0, 0, 1, t.body), 0.4f);
        // Which bulbs are lit: the arpeggio's place chases round, every `speed` bulbs lit; with
        // the arpeggio off, one group of bulbs a sounding voice.
        bool lit[2 * (18 + 3)];
        const int held = (int)l.v[Arcade::kLiveHeld];
        const int step = (int)l.v[Arcade::kLiveArpStep];
        const int frames = (int)l.v[Arcade::kLiveFrames];
        for (int i = 0; i < total; ++i) lit[i] = false;
        if (arp != Arcade::kArpOff || speedShown) {
            const int every = speed + 1;
            const int at = sounding ? frames : 0;
            for (int i = 0; i < total; ++i) lit[i] = ((i + at) % every) == 0;
            if (!sounding)
                for (int i = 0; i < total; ++i) lit[i] = (i % every) == 0;
        } else {
            const int groups = sounding ? (l.voices > 8 ? 8 : int(l.voices)) : 0;
            for (int i = 0; i < total; ++i) lit[i] = (i * 8 / total) < groups;
        }
        c.beginPath();
        for (int i = 0; i < total; ++i)
            if (!lit[i]) addDot(c, bx[i], by[i]);
        c.stroke(dim, 7.f);
        c.beginPath();
        for (int i = 0; i < total; ++i)
            if (lit[i]) addDot(c, bx[i], by[i]);
        c.stroke(col, (showing(in, 0, 0) && isTouched(in, 1, 0)) || (speedShown && isTouched(in, 1, 1)) ? 11.f : 9.f);
        // The notes it steps through: a pip in the sign for each, the one sounding big.
        if (arp != Arcade::kArpOff && held > 0) {
            const float px0 = kHallX0 + 120.f, px1 = kHallX1 - 120.f;
            c.beginPath();
            for (int i = 0; i < held; ++i) {
                const float x = held > 1 ? lerp(px0, px1, float(i) / float(held - 1)) : 0.5f * (px0 + px1);
                const float y = (sy0 + sy1) * 0.5f + 8.f - 0.35f * (l.v[Arcade::kLiveHeld0 + i] - l.v[Arcade::kLiveHeld0]);
                addDot(c, x, clamp(y, sy0 + 6.f, sy1 - 6.f));
            }
            c.stroke(mix(t.background, col, 0.5f), 6.f);
            if (step >= 0 && step < held) {
                const float x = held > 1 ? lerp(px0, px1, float(step) / float(held - 1)) : 0.5f * (px0 + px1);
                const float y = (sy0 + sy1) * 0.5f + 8.f - 0.35f * (l.v[Arcade::kLiveHeld0 + step] - l.v[Arcade::kLiveHeld0]);
                c.fillCircle(x, clamp(y, sy0 + 6.f, sy1 - 6.f), 7.f, col);
            }
        }
    }

    // ---- the screen (blue: wave; orange: raw; R2: the duty bar, the ghost) ----
    {
        const Color waveCol = colourOf(in, 0, 0, 0, shade(t.neutral, 0.8f));
        const Color rawCol = colourOf(in, 0, 0, 3, shade(t.neutral, 0.4f));
        const float volume = sounding ? sat(l.v[Arcade::kLiveVolume]) : 0.f;
        // The cabinet round it, and the glass.
        c.fillRoundedRect(kScreenX - 14.f, kScreenY - 14.f, kScreenW + 28.f, kScreenH + 52.f, 8.f, mix(t.background, t.body, 0.55f));
        c.beginPath();
        c.rect(kScreenX, kScreenY, kScreenW, kScreenH);
        c.fill(mix(t.background, waveCol, 0.04f + 0.12f * volume));
        // The pixel grid: as coarse as raw.
        const float block = 3.f + 13.f * raw;
        c.save();
        c.clip(kScreenX, kScreenY, kScreenW, kScreenH);
        if (raw > 0.05f) {
            c.beginPath();
            for (float x = kScreenX + block; x < kScreenX + kScreenW; x += block) {
                c.moveTo(x, kScreenY);
                c.lineTo(x, kScreenY + kScreenH);
            }
            for (float y = kScreenY + block; y < kScreenY + kScreenH; y += block) {
                c.moveTo(kScreenX, y);
                c.lineTo(kScreenX + kScreenW, y);
            }
            c.stroke(mix(t.background, rawCol, 0.25f + 0.2f * raw), 1.f);
        }
        // One cycle of the sound, in blocks (a line at clean); its ghost for detune.
        const float cy = kScreenY + kScreenH * 0.5f, amp = kScreenH * 0.4f;
        auto valueAt = [&](float u) { return sounding ? scopeAt(l, u) : restWave(wave, u); };
        auto drawTrace = [&](float shift, Color col, float width) {
            if (raw <= 0.05f) {
                c.beginPath();
                for (int i = 0; i <= 64; ++i) {
                    const float u = float(i) / 64.f;
                    const float x = kScreenX + 6.f + (kScreenW - 12.f) * u + shift;
                    const float y = cy - amp * valueAt(u);
                    if (i == 0) c.moveTo(x, y);
                    else c.lineTo(x, y);
                }
                c.stroke(col, width);
                return;
            }
            // A column of blocks from the last level to this one, so the edges join up.
            c.beginPath();
            float last = -1.f;
            for (float x = kScreenX; x < kScreenX + kScreenW; x += block) {
                const float u = (x - kScreenX + 0.5f * block) / kScreenW;
                const float y = cy - amp * valueAt(u);
                const float row = std::floor((y - kScreenY) / block);
                const float from = last < 0.f ? row : std::fmin(last, row), to = last < 0.f ? row : std::fmax(last, row);
                for (float r = from; r <= to; r += 1.f)
                    c.rect(x + shift + 0.5f, kScreenY + r * block + 0.5f, block - 1.f, block - 1.f);
                last = row;
            }
            c.fill(col);
        };
        if (detune > 0.01f) {
            const Color ghost = colourOf(in, 0, 1, 3, shade(t.neutral, 0.3f));
            drawTrace(4.f + 18.f * detune, showing(in, 0, 1) ? ghost : mix(t.background, ghost, 0.6f), stroke::kHair * 1.4f);
        }
        drawTrace(0.f, waveCol.alpha(0.55f + 0.45f * (sounding ? volume : 1.f)), widthOf(in, 0, 0, 0, stroke::kLine));
        c.restore();
        c.strokeRect(kScreenX, kScreenY, kScreenW, kScreenH, rawCol, widthOf(in, 0, 0, 3, stroke::kHair * 1.4f));

        // The duty bar under the screen (R2 blue: sweep): the pulse's width now.
        const float duty = sat(l.v[Arcade::kLiveDuty]);
        const bool pulse = wave <= Arcade::kSquare;
        const Color dc = colourOf(in, 0, 1, 0, shade(t.neutral, 0.45f));
        const float bx = kScreenX + 8.f, by = kScreenY + kScreenH + 14.f, bw = kScreenW - 16.f;
        c.strokeRoundedRect(bx, by, bw, 14.f, 4.f, shade(t.neutral, 0.35f), stroke::kHair);
        if (pulse) c.fillRoundedRect(bx + 2.f, by + 2.f, (bw - 4.f) * duty * 2.f * 0.98f, 10.f, 3.f, dc);
        // Its swing: tick marks at the three widths it passes when it sweeps.
        if (pulse && sweep > 0.01f) {
            c.beginPath();
            for (float d : {0.125f, 0.25f, 0.5f}) {
                c.moveTo(bx + 2.f + (bw - 4.f) * d * 2.f * 0.98f, by - 4.f);
                c.lineTo(bx + 2.f + (bw - 4.f) * d * 2.f * 0.98f, by + 18.f);
            }
            c.stroke(dc, widthOf(in, 0, 1, 0, stroke::kHair));
        }
    }

    // ---- the door, and its bulbs (VIBRATO orange: frame) ----
    {
        c.beginPath();
        c.moveTo(kDoorX, kDeck);
        c.lineTo(kDoorX, kDoorTop + 30.f);
        c.quadTo(kDoorX, kDoorTop, kDoorX + kDoorW * 0.5f, kDoorTop);
        c.quadTo(kDoorX + kDoorW, kDoorTop, kDoorX + kDoorW, kDoorTop + 30.f);
        c.lineTo(kDoorX + kDoorW, kDeck);
        c.closePath();
        c.fill(mix(t.background, t.body, 0.25f + 0.3f * act));
        c.stroke(hallLine, stroke::kHair * 1.4f);
        const Color col = colourOf(in, 2, 0, 3, shade(t.neutral, 0.5f));
        const int perSide = fifty ? 5 : 6;
        const float cx = kDoorX + kDoorW * 0.5f, archY = kDoorTop + 30.f;
        c.beginPath();
        for (int k = 0; k < perSide; ++k) {
            // Up the left side, then round the arch towards the top; the right side mirrors it.
            const float u = (float(k) + 0.5f) / float(perSide);
            float x, y;
            if (u < 0.55f) {
                x = kDoorX - 9.f;
                y = lerp(kDeck - 12.f, archY, u / 0.55f);
            } else {
                const float a = kPi - (u - 0.55f) / 0.45f * kPi * 0.5f;
                x = cx + (kDoorW * 0.5f + 9.f) * std::cos(a);
                y = archY - 39.f * std::sin(a);
            }
            addDot(c, x, y);
            addDot(c, 2.f * cx - x, y);
        }
        c.stroke(col, showing(in, 2, 0) && isTouched(in, 3, 0) ? 9.f : 7.f);
    }

    // ---- the neon wave (VIBRATO blue: vibrato; green: delay) ----
    {
        const Color waveCol = colourOf(in, 2, 0, 0, shade(t.neutral, 0.5f));
        const Color leadCol = colourOf(in, 2, 0, 1, shade(t.neutral, 0.5f));
        const float lead = (kNeonX1 - kNeonX0) * (0.08f + 0.6f * delay);
        const float swing = 3.f + 24.f * vibrato;
        const float cycles = 2.f + 4.f * rate;
        const float wob = sounding ? float(st.chase.v) * 3.f : 0.f;
        c.line(kNeonX0, kNeonY, kNeonX0 + lead, kNeonY, leadCol, widthOf(in, 2, 0, 1, stroke::kLine));
        c.beginPath();
        const int n = 40;
        for (int i = 0; i <= n; ++i) {
            const float u = float(i) / float(n);
            const float x = kNeonX0 + lead + (kNeonX1 - kNeonX0 - lead) * u;
            const float y = kNeonY - swing * sat(u * 4.f) * std::sin(kTau * cycles * u * (1.f - lead / (kNeonX1 - kNeonX0)) - wob);
            if (i == 0) c.moveTo(x, y);
            else c.lineTo(x, y);
        }
        c.stroke(waveCol, widthOf(in, 2, 0, 0, stroke::kLine));
        if (showing(in, 2, 0)) glow(c, (kNeonX0 + kNeonX1) * 0.5f, kNeonY, 10.f, 70.f, waveCol.alpha(0.08f));
    }

    // ---- the deck, its rail, and the piles ----
    {
        c.beginPath();
        c.rect(0.f, kDeck, kW, 10.f);
        c.fill(mix(t.background, t.body, 0.8f));
        c.beginPath();
        c.moveTo(0.f, kDeck);
        c.lineTo(kW, kDeck);
        c.moveTo(0.f, kDeck + 10.f);
        c.lineTo(kW, kDeck + 10.f);
        for (int k = 0; k < 13; ++k) {
            const float x = 30.f + 80.f * float(k);
            c.moveTo(x, kDeck + 10.f);
            c.lineTo(x, kSurface + 30.f);
            c.moveTo(x, kDeck + 22.f);
            c.lineTo(x + 40.f, kDeck + 56.f);
            c.moveTo(x + 80.f, kDeck + 22.f);
            c.lineTo(x + 40.f, kDeck + 56.f);
        }
        c.stroke(shade(t.neutral, 0.45f), stroke::kHair * 1.4f);
        // The rail, left of the hall.
        c.beginPath();
        c.moveTo(0.f, kDeck - 22.f);
        c.lineTo(kHallX0, kDeck - 22.f);
        for (int k = 0; k < 8; ++k) {
            const float x = 12.f + 38.f * float(k);
            c.moveTo(x, kDeck);
            c.lineTo(x, kDeck - 22.f);
        }
        c.moveTo(kHallX1, kDeck - 22.f);
        c.lineTo(kWheelX - 90.f, kDeck - 22.f);
        c.stroke(shade(t.neutral, 0.4f), stroke::kHair * 1.4f);
    }

    // ---- the near water: the waveform ----
    {
        const int n = 97;
        float xy[n * 2];
        for (int i = 0; i < n; ++i) {
            const float x = kW * float(i) / float(n - 1);
            xy[i * 2] = x;
            xy[i * 2 + 1] = kSurface - scopeAt(l, x / (kW * 0.5f)) * kSurfaceAmp + 1.2f * std::sin(x * 0.013f + ambient);
        }
        c.beginPath();
        c.moveTo(0.f, kH);
        for (int i = 0; i < n; ++i) c.lineTo(xy[i * 2], xy[i * 2 + 1]);
        c.lineTo(kW, kH);
        c.closePath();
        c.fillLinear(0.f, kSurface - kSurfaceAmp, 0.f, kH, mix(t.background, t.body, 0.45f), t.panel);
        c.polyline(xy, n, t.neutral, stroke::kLine);
    }

    c.restore();
}

}  // namespace nr
