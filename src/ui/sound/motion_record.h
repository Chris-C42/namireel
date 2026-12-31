// SPDX-License-Identifier: GPL-3.0-or-later
// Recording a stick gesture for Tiller, the stick motion source (engines/mod/tiller.h), on its
// MOD page in the SOUND room:
//
//   - A click of L3 arms it. Nothing is recorded until the left stick is pushed, so there is time
//     to start the tape, or to wait for a bar.
//   - From the first push the gesture is recorded for one loop (the source's `length`) and heard
//     as it is made: the source gives the hand's own place. With the tape playing and the trigger
//     on free, each moment is written at the place in the loop where the tape was, so it comes
//     back exactly there; otherwise the loop begins at the first push.
//   - After one loop it stops by itself and plays. A click of L3 before that stops it there: what
//     was not reached keeps the gesture there was. L3 before the first push gives it up.
//   - The whole recording is one undo step. `start` and `way` go back to 0 and forward, since the
//     gesture is laid down as the tape runs.
//
// Leaving the page, the track, or EDIT while it records keeps what there is, as L3 does.
#pragma once

#include "core/slots.h"
#include "gfx/canvas.h"
#include "model/motion.h"
#include "ui/rooms/studio.h"

namespace nr {
namespace soundui {

bool isTiller(const ModuleState& ms);

class MotionRecorder {
public:
    enum class Phase { Off, Armed, Recording };

    Phase phase() const { return phase_; }
    bool on() const { return phase_ != Phase::Off; }
    int slot() const { return slot_; }
    // The left stick is the gesture's: while on(), and after one ends until the stick has been let
    // go, so a hand still steering when the loop is over does not turn the page's cells.
    bool holdsStick() const { return on() || settling_; }
    // How much of the loop is recorded, 0..1.
    float progress() const;

    // L3 on the page of a Tiller in `slot` (kSlotMod, kSlotModB) of the focused track.
    void click(Studio& s, int slot);
    // Once a frame, with the slot of the MOD page that is showing (-1 when it is another page).
    void update(Studio& s, int slotShown);
    // The room is being left.
    void letGo(Studio& s);

private:
    void begin(Studio& s);
    void capture(Studio& s);
    void write(double from, double to, float x0, float y0, float x1, float y1);
    void finish(Studio& s);
    void show(Studio& s, bool live);

    Phase phase_ = Phase::Off;
    bool settling_ = false;
    int track_ = 0, slot_ = kSlotMod;
    double armedAt_ = 0.0;
    MotionPtr before_;           // the gesture there was
    ModuleState was_;            // ... and the whole source as it was
    MotionState now_;            // the gesture being made
    double beats_ = 4.0;         // the loop
    bool byTape_ = false;        // each moment lies where the tape is
    double place_ = 0.0;         // in the loop, 0..1
    double done_ = 0.0;          // loops recorded
    float x_ = 0.f, y_ = 0.f;
};

// The strip across the foot of the scene while it is armed or recording (over the MOD page's
// picture and list, as the depth banner is).
void drawMotionBanner(Canvas& c, const MotionRecorder& r, float x, float y);

}  // namespace soundui
}  // namespace nr
