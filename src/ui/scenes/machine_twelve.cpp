// SPDX-License-Identifier: GPL-3.0-or-later
// nami.twelve: an early 12-bit sampler. A boxy front panel with a dark display that shows the
// sound as the converter holds it: a staircase wave that scrolls with the tape, grows with the
// level, and turns coarser as the tape slows (its steps follow the converter's clock, which
// follows the tape). Under it the tape's place as a row of blocks, and the floppy drive, whose
// light is the record lamp. Eight pads, one lit at a time as the sequencer steps through them
// while the tape plays; four sliders, the first of which is the pitch and follows the tape's
// speed; and three keys. Machines use no control colours: neutral, body, panel, and the
// record lamp.
#include <cmath>

#include "ui/scene.h"
#include "ui/scenes/scene_util.h"

namespace nr {

namespace {

using namespace scenes;

const float kBoxW = 1024.f, kBoxH = 210.f;
const float kLcdX = 96.f, kLcdY = 28.f, kLcdW = 300.f, kLcdH = 96.f;
const float kPadX = 436.f, kPadY = 26.f, kPad = 60.f, kPadGap = 12.f;
const float kSliderX = 776.f, kSliderGap = 42.f, kSliderTop = 34.f, kSliderBottom = 156.f;

}  // namespace

void drawTwelveMachine(Canvas& c, const TapeMachineView& v) {
    const Theme& t = theme();
    c.save();
    fitBox(c, v.area, kBoxW, kBoxH);

    const Color dimLine = shade(t.neutral, 0.55f);
    const float level = v.level[0] > v.level[1] ? v.level[0] : v.level[1];
    const float sec = float(std::fmod(v.positionFrames / double(kSampleRate), 1000.0));

    // The case.
    c.fillRoundedRect(64.f, 10.f, 896.f, 190.f, 10.f, t.panel);
    c.strokeRoundedRect(64.f, 10.f, 896.f, 190.f, 10.f, t.body, stroke::kHair * 1.4f);

    // Structure in one stroke: the display's bezel, the drive's face and its eject button, the
    // eight pads, and the four slider slots.
    c.beginPath();
    c.roundedRect(kLcdX, kLcdY, kLcdW, kLcdH, 6.f);
    c.roundedRect(kLcdX, 140.f, kLcdW, 46.f, 6.f);
    c.roundedRect(340.f, 152.f, 22.f, 22.f, 4.f);
    for (int row = 0; row < 2; ++row)
        for (int col = 0; col < 4; ++col)
            c.roundedRect(kPadX + (kPad + kPadGap) * float(col), kPadY + (kPad + kPadGap) * float(row), kPad, kPad, 9.f);
    for (int s = 0; s < 4; ++s) {
        const float x = kSliderX + kSliderGap * float(s);
        c.moveTo(x, kSliderTop);
        c.lineTo(x, kSliderBottom);
    }
    c.stroke(dimLine, stroke::kHair * 1.6f);

    // The display: dark, with the held wave on it.
    c.fillRoundedRect(kLcdX + 3.f, kLcdY + 3.f, kLcdW - 6.f, kLcdH - 6.f, 4.f, mix(t.background, t.body, 0.3f));
    {
        const float speed = std::fabs(v.rate) > 0.f ? clamp(std::fabs(v.rate), 0.125f, 2.f) : 1.f;
        const int steps = int(36.f * speed + 0.5f);
        const float x0 = kLcdX + 16.f, x1 = kLcdX + kLcdW - 16.f, mid = kLcdY + 38.f;
        const float amp = 8.f + 22.f * meterPos(level);
        const float phase = sec * 0.8f;
        const float w = (x1 - x0) / float(steps);
        c.beginPath();
        for (int k = 0; k < steps; ++k) {
            const float u = (float(k) + 0.5f) / float(steps);
            // A held sample, rounded to a coarse grid so the steps show at this size.
            const float s = std::sin(kTau * (2.f * u + phase));
            const float y = mid - std::floor(s * amp / 4.f + 0.5f) * 4.f;
            if (k == 0) c.moveTo(x0, y);
            else c.lineTo(x0 + w * float(k), y);
            c.lineTo(x0 + w * float(k + 1), y);
        }
        c.stroke(t.neutral, stroke::kHair * 1.6f);

        // The tape's place: a row of blocks along the bottom of the display.
        const float frac = v.lengthFrames > 0.0 ? sat(float(v.positionFrames / v.lengthFrames)) : 0.f;
        const int lit = int(frac * 24.f + 0.5f);
        for (int on = 0; on < 2; ++on) {
            c.beginPath();
            for (int i = 0; i < 24; ++i) {
                if ((i < lit) != (on == 1)) continue;
                const float bx = x0 + (x1 - x0) * float(i) / 24.f;
                c.moveTo(bx, kLcdY + kLcdH - 16.f);
                c.lineTo(bx + (x1 - x0) / 24.f * 0.7f, kLcdY + kLcdH - 16.f);
            }
            c.stroke(on == 1 ? t.neutral : shade(t.neutral, 0.28f), 7.f, Cap::Butt);
        }
    }

    // The floppy drive: its slot, and its light, which is the record lamp.
    c.line(kLcdX + 22.f, 163.f, kLcdX + 222.f, 163.f, t.neutral, stroke::kLine);
    if (v.recording) glow(c, 382.f, 163.f, 3.f, 20.f, t.record.alpha(0.55f));
    c.fillCircle(382.f, 163.f, 5.f, v.recording ? t.record : t.body);

    // The pads: while the tape plays, a sequencer steps through them in eighths at 120 bpm,
    // and the one it is on lights with the level.
    if (v.playing) {
        const int step = int(std::floor(std::fabs(double(sec)) * 4.0)) % 8;
        const int row = step / 4, col = step % 4;
        c.fillRoundedRect(kPadX + (kPad + kPadGap) * float(col) + 4.f, kPadY + (kPad + kPadGap) * float(row) + 4.f, kPad - 8.f,
                          kPad - 8.f, 6.f, mix(t.body, t.neutral, 0.3f + 0.6f * meterPos(level)));
    }

    // The sliders: the first is the pitch and sits where the tape's speed is (-2 at the
    // bottom, +2 at the top); the others hold still.
    {
        const float pos[4] = {sat((v.rate + 2.f) * 0.25f), 0.62f, 0.35f, 0.78f};
        const float travel = kSliderBottom - kSliderTop;
        for (int s = 0; s < 4; ++s) {
            const float x = kSliderX + kSliderGap * float(s), y = kSliderBottom - travel * pos[s];
            c.fillRoundedRect(x - 14.f, y - 8.f, 28.f, 16.f, 4.f, mix(t.panel, t.neutral, 0.4f));
        }
        c.beginPath();
        for (int s = 0; s < 4; ++s) {
            const float x = kSliderX + kSliderGap * float(s), y = kSliderBottom - travel * pos[s];
            c.moveTo(x - 9.f, y);
            c.lineTo(x + 9.f, y);
        }
        c.stroke(t.panel, stroke::kHair * 1.6f);
    }

    // Run, stop, and record keys under the pads.
    transportKey(c, kPadX, 170.f, 64.f, 24.f, 1, v.playing);
    transportKey(c, kPadX + 76.f, 170.f, 64.f, 24.f, 2, !v.playing);
    transportKey(c, kPadX + 152.f, 170.f, 64.f, 24.f, 4, v.recording);

    c.restore();
}

}  // namespace nr
