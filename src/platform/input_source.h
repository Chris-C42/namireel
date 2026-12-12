// SPDX-License-Identifier: GPL-3.0-or-later
// Where an InputFrame comes from. SDL (keyboard and game controllers) is the source on the
// desktop; evdev (the Brick Pro's own pad, read from the kernel) is the source on the device.
#pragma once

#include <cmath>
#include <memory>
#include <string>

#include "ui/input.h"

namespace nr {
namespace plat {

// Sticks: a radial dead zone of this radius (full throw = 1). What is left is rescaled so the
// edge of the zone is 0 and full throw is 1. Every source uses this, so sticks feel the same
// on any device.
const float kStickDeadZone = 0.15f;

inline void applyRadialDeadZone(float& x, float& y) {
    const float m = std::sqrt(x * x + y * y);
    if (m <= kStickDeadZone) {
        x = y = 0.f;
        return;
    }
    float out = (m - kStickDeadZone) / (1.f - kStickDeadZone);
    if (out > 1.f) out = 1.f;
    x = x / m * out;
    y = y / m * out;
}

class InputSource {
public:
    virtual ~InputSource() {}

    // Gathers everything since the last call and sets every field of `frame`.
    // `now` (seconds, monotonic) and `dt` are the caller's frame clock; edges in
    // frame.events carry times on that same clock.
    virtual void poll(double now, float dt, InputFrame& frame) = 0;

    // True once the user has asked to leave through this source (window closed, Ctrl+Q).
    virtual bool quitRequested() const = 0;
};

// Owns the SDL event queue: poll() drains it. Needs SDL's video subsystem running.
std::unique_ptr<InputSource> makeSdlInput();

// The Brick Pro's pad read straight from evdev (Linux builds only; see evdev_input.cpp).
struct EvdevSettings {
    std::string devicePath;     // "" = find the device named `deviceName` in /dev/input
    std::string deviceName = "TRIMUI Player1";
    int sliderPlayValue = 0;    // the slider's EV_SW value that means PLAY (1 is its resting state)
};

// Also drains SDL's event queue (for quit requests) but never opens SDL's joystick or game
// controller subsystems, so the pad is read once. Leaving: Select + Start held for a second.
std::unique_ptr<InputSource> makeEvdevInput(const EvdevSettings& settings);

// Held buttons, and the edges of the frame being put together. Shared by the sources.
class ButtonTracker {
public:
    void beginFrame() {
        pressed_ = released_ = 0;
        eventCount_ = 0;
    }
    // Records an edge if `down` differs from the button's current state.
    void set(Btn b, bool down, double time) {
        const uint32_t m = bit(b);
        if (((held_ & m) != 0) == down) return;
        if (down) {
            held_ |= m;
            pressed_ |= m;
        } else {
            held_ &= ~m;
            released_ |= m;
        }
        // Past kMaxEvents the edge still counts in pressed/released; only its time is lost.
        if (eventCount_ < InputFrame::kMaxEvents) {
            BtnEvent& e = events_[eventCount_++];
            e.button = b;
            e.down = down;
            e.time = time;
        }
    }
    void fill(InputFrame& f) const {
        f.held = held_;
        f.pressed = pressed_;
        f.released = released_;
        f.eventCount = eventCount_;
        for (int i = 0; i < eventCount_; ++i) f.events[i] = events_[i];
    }
    uint32_t held() const { return held_; }

private:
    uint32_t held_ = 0, pressed_ = 0, released_ = 0;
    BtnEvent events_[InputFrame::kMaxEvents];
    int eventCount_ = 0;
};

}  // namespace plat
}  // namespace nr
