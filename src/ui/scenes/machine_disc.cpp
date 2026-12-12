// SPDX-License-Identifier: GPL-3.0-or-later
// nami.disc: a magneto-optical disc recorder. On the left the disc in its clear caddy, seen
// from above: it spins with the tape (two glints go round it), and in the slot its shutter has
// slid away from, the head travels out from the hub to the rim as the tape goes from start to
// end. On the right the deck: a display with the spinning-disc ring such decks have (lit
// segments chase round it while the tape moves), two level bars, and the tape's place; a jog
// wheel that turns with the tape; and the keys. Machines use no control colours: neutral,
// body, panel, and the record lamp.
#include <cmath>

#include "ui/scene.h"
#include "ui/scenes/scene_util.h"

namespace nr {

namespace {

using namespace scenes;

const float kBoxW = 1024.f, kBoxH = 210.f;
const float kCadX = 138.f, kCadY = 18.f, kCadW = 196.f, kCadH = 176.f;
const float kDiscX = 236.f, kDiscY = 104.f, kDiscR = 62.f, kHubR = 15.f;
const float kSlotX = 226.f, kSlotY = 120.f, kSlotW = 20.f, kSlotH = 66.f;
const float kDispX = 380.f, kDispY = 24.f, kDispW = 316.f, kDispH = 98.f;
const float kRingX = kDispX + 52.f, kRingY = kDispY + 49.f;
const float kJogX = 800.f, kJogY = 78.f, kJogR = 48.f;

void addSegments(Canvas& c, float x0, float x1, float y, int n, int lit, bool on) {
    const float step = (x1 - x0) / float(n);
    for (int i = 0; i < n; ++i) {
        if ((i < lit) != on) continue;
        c.moveTo(x0 + step * float(i), y);
        c.lineTo(x0 + step * (float(i) + 0.62f), y);
    }
}

}  // namespace

void drawDiscMachine(Canvas& c, const TapeMachineView& v) {
    const Theme& t = theme();
    c.save();
    fitBox(c, v.area, kBoxW, kBoxH);

    const Color dimLine = shade(t.neutral, 0.55f);
    const double secD = v.positionFrames / double(kSampleRate);
    const float frac = v.lengthFrames > 0.0 ? sat(float(v.positionFrames / v.lengthFrames)) : 0.f;

    // The deck.
    c.fillRoundedRect(110.f, 10.f, 804.f, 190.f, 14.f, t.panel);
    c.strokeRoundedRect(110.f, 10.f, 804.f, 190.f, 14.f, t.body, stroke::kHair * 1.4f);

    // The caddy: a clear shell, a label strip along its top, and the shutter slid aside.
    c.fillRoundedRect(kCadX, kCadY, kCadW, kCadH, 8.f, mix(t.panel, t.body, 0.4f));
    c.fillRoundedRect(kCadX + 12.f, kCadY + 6.f, kCadW - 24.f, 18.f, 4.f, mix(t.panel, t.neutral, 0.12f));
    c.fillRoundedRect(kCadX + kCadW - 30.f, 112.f, 22.f, 76.f, 4.f, mix(t.panel, t.neutral, 0.3f));

    // The disc. It turns about once a second of tape at normal speed (a phase of the tape's
    // position, so it stands when the tape does and turns back when it goes back).
    const float spin = float(std::fmod(secD * 0.9, 1.0)) * kTau;
    c.fillCircle(kDiscX, kDiscY, kDiscR, mix(t.background, t.body, 0.4f));
    for (int k = 0; k < 2; ++k) {
        const float a = spin + float(k) * kPi;
        c.beginPath();
        c.moveTo(kDiscX + std::cos(a) * kHubR, kDiscY + std::sin(a) * kHubR);
        c.arc(kDiscX, kDiscY, kDiscR - 3.f, a, a + 0.5f, true);
        c.lineTo(kDiscX + std::cos(a + 0.5f) * kHubR, kDiscY + std::sin(a + 0.5f) * kHubR);
        c.closePath();
        c.fill(t.neutral.alpha(0.16f));
    }
    c.beginPath();
    c.circle(kDiscX, kDiscY, kDiscR - 4.f);
    c.circle(kDiscX, kDiscY, 30.f);
    c.roundedRect(kCadX + 12.f, kCadY + 6.f, kCadW - 24.f, 18.f, 4.f);
    c.stroke(dimLine, stroke::kHair * 1.4f);
    c.fillCircle(kDiscX, kDiscY, kHubR, mix(t.neutral, t.panel, 0.4f));
    c.fillCircle(kDiscX, kDiscY, 4.f, t.background);

    // The slot and the head in it: from the hub at the start of the tape to the rim at its end.
    {
        const float hy = kSlotY + 6.f + (kSlotH - 22.f) * frac;
        c.fillRoundedRect(kSlotX + 2.f, hy, kSlotW - 4.f, 12.f, 3.f, v.recording ? t.record : t.neutral);
    }

    // Bright edges in one stroke: the caddy, the disc's rim, the slot, and the hub's keys.
    c.beginPath();
    c.roundedRect(kCadX, kCadY, kCadW, kCadH, 8.f);
    c.circle(kDiscX, kDiscY, kDiscR);
    c.roundedRect(kSlotX, kSlotY, kSlotW, kSlotH, 4.f);
    for (int k = 0; k < 3; ++k) {
        const float a = spin + float(k) * (kTau / 3.f);
        c.moveTo(kDiscX + std::cos(a) * 6.f, kDiscY + std::sin(a) * 6.f);
        c.lineTo(kDiscX + std::cos(a) * (kHubR - 3.f), kDiscY + std::sin(a) * (kHubR - 3.f));
    }
    c.stroke(t.neutral, stroke::kLine);

    // The display.
    c.fillRoundedRect(kDispX, kDispY, kDispW, kDispH, 10.f, mix(t.background, t.body, 0.3f));
    {
        // The disc ring: three lit segments chase round while the tape moves.
        const int lead = int(std::floor(std::fabs(secD) * 9.0)) % 12;
        const bool moving = v.rate != 0.f;
        const int litL = int(meterPos(v.level[0]) * 18.f + 0.5f), litR = int(meterPos(v.level[1]) * 18.f + 0.5f);
        const int litPos = int(frac * 18.f + 0.5f);
        for (int on = 0; on < 2; ++on) {
            c.beginPath();
            for (int k = 0; k < 12; ++k) {
                const int back = v.rate < 0.f ? (k - lead + 12) % 12 : (lead - k + 12) % 12;
                const bool lit = moving && back < 3;
                if (lit != (on == 1)) continue;
                const float a = kTau * float(k) / 12.f - kPi * 0.5f;
                c.moveTo(kRingX + std::cos(a) * 18.f, kRingY + std::sin(a) * 18.f);
                c.lineTo(kRingX + std::cos(a) * 30.f, kRingY + std::sin(a) * 30.f);
            }
            addSegments(c, kDispX + 110.f, kDispX + kDispW - 18.f, kDispY + 30.f, 18, litL, on == 1);
            addSegments(c, kDispX + 110.f, kDispX + kDispW - 18.f, kDispY + 48.f, 18, litR, on == 1);
            addSegments(c, kDispX + 110.f, kDispX + kDispW - 18.f, kDispY + 72.f, 18, litPos, on == 1);
            c.stroke(on == 1 ? t.neutral : shade(t.neutral, 0.28f), 6.f, Cap::Butt);
        }
    }

    // The jog wheel turns with the tape, slowly.
    {
        const float a = float(std::fmod(secD * 0.12, 1.0)) * kTau - kPi * 0.5f;
        c.fillCircle(kJogX, kJogY, kJogR, mix(t.panel, t.body, 0.5f));
        c.beginPath();
        c.circle(kJogX, kJogY, kJogR);
        c.circle(kJogX, kJogY, kJogR - 14.f);
        c.roundedRect(kDispX, kDispY, kDispW, kDispH, 10.f);
        c.stroke(dimLine, stroke::kHair * 1.6f);
        c.fillCircle(kJogX + std::cos(a) * (kJogR - 7.f), kJogY + std::sin(a) * (kJogR - 7.f), 4.5f, t.neutral);
    }

    // The keys and the record lamp.
    {
        const bool fwd = v.playing && v.rate > 0.f, back = v.playing && v.rate < 0.f;
        transportKey(c, kDispX + 8.f, 146.f, 52.f, 34.f, 0, back);
        transportKey(c, kDispX + 68.f, 146.f, 52.f, 34.f, 1, fwd);
        transportKey(c, kDispX + 128.f, 146.f, 52.f, 34.f, 2, !v.playing);
        transportKey(c, kDispX + 188.f, 146.f, 52.f, 34.f, 3, false);
        transportKey(c, kDispX + 248.f, 146.f, 52.f, 34.f, 4, v.recording);
        if (v.recording) glow(c, kJogX, 163.f, 4.f, 24.f, t.record.alpha(0.55f));
        c.fillCircle(kJogX, 163.f, 8.f, v.recording ? t.record : t.body);
    }

    c.restore();
}

}  // namespace nr
