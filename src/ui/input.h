// SPDX-License-Identifier: GPL-3.0-or-later
// The Brick Pro's controls as the app sees them, whatever device they come from.
// The platform layer fills an InputFrame from SDL (keyboard and game controller) or evdev.
// Positions follow the device: A is the right face button, B bottom, X top, Y left.
#pragma once

#include <cstdint>

namespace nr {

enum class Btn : uint8_t {
    Up = 0, Down, Left, Right,
    A, B, X, Y,
    L1, R1, L2, R2,
    L3, R3,
    Start, Select, Menu,
    F1, F2,
    Count
};

constexpr uint32_t bit(Btn b) { return 1u << uint32_t(b); }

// One edge, with the time it happened, so notes can be placed more finely than a screen frame.
struct BtnEvent {
    Btn button = Btn::Up;
    bool down = false;
    double time = 0.0;    // seconds, same clock as InputFrame::time
};

struct InputFrame {
    double time = 0.0;         // seconds since start, monotonic
    float dt = 1.f / 60.f;     // seconds since the previous frame

    uint32_t held = 0;         // bits by Btn: down now
    uint32_t pressed = 0;      // went down since the previous frame
    uint32_t released = 0;     // went up since the previous frame

    // Sticks after the dead zone, -1..1. Up and right are positive.
    float lx = 0.f, ly = 0.f, rx = 0.f, ry = 0.f;

    bool play = false;         // the slider: false = EDIT, true = PLAY

    // Edges in the order they happened (also folded into pressed/released above).
    static constexpr int kMaxEvents = 32;
    BtnEvent events[kMaxEvents];
    int eventCount = 0;

    bool isHeld(Btn b) const { return (held & bit(b)) != 0; }
    bool wasPressed(Btn b) const { return (pressed & bit(b)) != 0; }
    bool wasReleased(Btn b) const { return (released & bit(b)) != 0; }
};

}  // namespace nr
