// SPDX-License-Identifier: GPL-3.0-or-later
// The guard on anything that takes work away: the press only counts once it has been held for
// half a second, and a ring fills while it is held so the wait can be seen. Let go early and
// the press was a tap, which does something harmless instead (or nothing at all).
//
// A room keeps one Hold. It calls begin() when the button goes down, update() once a frame,
// and release() when the button comes up:
//
//     hold_.begin(kLift, s.time);                 // B went down
//     if (hold_.update(s.time) == kLift) lift();  // each frame: true once, when the ring is full
//     if (hold_.release() == kLift) copy();       // B came up before that: the tap
//
// cancel() drops a hold without either happening (the room, the mode, or the track changed).
#pragma once

#include "gfx/canvas.h"

namespace nr {
namespace kit {

class Hold {
public:
    static constexpr double kSeconds = 0.5;

    // `what` is the caller's own name for the action, above 0.
    void begin(int what, double now) {
        what_ = what > 0 ? what : 0;
        at_ = now;
        fired_ = false;
    }
    // Once a frame. Gives the action once, in the frame the hold completes; 0 otherwise.
    int update(double now) {
        if (what_ == 0 || fired_ || now - at_ < kSeconds - 1e-9) return 0;
        fired_ = true;
        return what_;
    }
    // The button came up. Gives the action when that was a tap (the hold had not completed),
    // 0 when the hold had already done its work or none was running.
    int release() {
        const int tapped = fired_ ? 0 : what_;
        what_ = 0;
        fired_ = false;
        return tapped;
    }
    void cancel() {
        what_ = 0;
        fired_ = false;
    }

    // The action being held and not yet done; 0 when idle or done.
    int holding() const { return fired_ ? 0 : what_; }
    // The action whose button is still down, done or not.
    int down() const { return what_; }
    // How full the ring is, 0..1.
    float progress(double now) const {
        if (what_ == 0) return 0.f;
        if (fired_) return 1.f;
        const double p = (now - at_) / kSeconds;
        return float(p < 0.0 ? 0.0 : (p > 1.0 ? 1.0 : p));
    }

private:
    int what_ = 0;
    double at_ = 0.0;
    bool fired_ = false;
};

// The ring, centred on (cx, cy), with the action's name beside it. It is drawn in the neutral
// tone: it is not one of the four controls.
void holdRing(Canvas& c, float cx, float cy, float progress, const char* label);

}  // namespace kit
}  // namespace nr
