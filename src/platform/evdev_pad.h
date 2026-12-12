// SPDX-License-Identifier: GPL-3.0-or-later
// The Brick Pro's pad as raw Linux input events, turned into an InputFrame.
//
// This part reads no device and includes no Linux header: it takes events that have already
// been read, so it builds everywhere and is tested on the desktop (--self-test-input). The
// device side (opening /dev/input, ioctls, clocks) is in evdev_input.cpp.
//
// The pad is "TRIMUI Player1", made by trimui_inputd through uinput:
//
//   D-pad           ABS_HAT0X (left -1, right +1), ABS_HAT0Y (up -1, down +1)
//   A (right)       BTN_B  305         B (bottom)    BTN_A  304
//   X (top)         BTN_Y  308         Y (left)      BTN_X  307
//   L1 / R1         BTN_TL 310 / BTN_TR 311
//   L2 / R2         ABS_Z / ABS_RZ, 0..255 (in practice only 0 or 255)
//   Select / Start  BTN_SELECT 314 / BTN_START 315      Menu  BTN_MODE 316
//   L3 / R3         BTN_THUMBL 317 / BTN_THUMBR 318     F1 / F2  KEY_F1 59 / KEY_F2 60
//   Sticks          ABS_X, ABS_Y and ABS_RX, ABS_RY (down is positive)
//   Slider          EV_SW code 1 (SW_TABLET_MODE); resting value 1
//   Home 172 and the volume keys 114/115 belong to the system and are ignored.
#pragma once

#include <cstdint>

#include "platform/input_source.h"
#include "ui/input.h"

namespace nr {
namespace plat {

// Linux input event codes (linux/input-event-codes.h; stable kernel ABI). evdev_input.cpp
// checks them against the real header where it has one.
namespace evc {
constexpr int kSyn = 0x00, kKey = 0x01, kAbs = 0x03, kSw = 0x05;
constexpr int kSynReport = 0, kSynDropped = 3;

constexpr int kAbsX = 0x00, kAbsY = 0x01, kAbsZ = 0x02, kAbsRx = 0x03, kAbsRy = 0x04, kAbsRz = 0x05;
constexpr int kAbsHat0X = 0x10, kAbsHat0Y = 0x11;
constexpr int kAbsCount = 0x40;   // ABS_CNT

constexpr int kBtnA = 0x130, kBtnB = 0x131, kBtnX = 0x133, kBtnY = 0x134;
constexpr int kBtnTL = 0x136, kBtnTR = 0x137, kBtnTL2 = 0x138, kBtnTR2 = 0x139;
constexpr int kBtnSelect = 0x13a, kBtnStart = 0x13b, kBtnMode = 0x13c;
constexpr int kBtnThumbL = 0x13d, kBtnThumbR = 0x13e;
constexpr int kKeyF1 = 59, kKeyF2 = 60;
constexpr int kKeyVolumeDown = 114, kKeyVolumeUp = 115, kKeyHomepage = 172;
constexpr int kKeyCount = 0x300;  // KEY_CNT

constexpr int kSwTabletMode = 0x01;
}  // namespace evc

// One event as read from the kernel, with its time already moved onto the app's clock.
struct RawInputEvent {
    double time = 0.0;
    uint16_t type = 0;
    uint16_t code = 0;
    int32_t value = 0;
};

// The pad's whole state as the kernel reports it on request (EVIOCGKEY, EVIOCGABS,
// EVIOCGSW): read once at start, and again after the kernel dropped events.
struct EvdevSnapshot {
    uint8_t keys[evc::kKeyCount / 8] = {};   // a bit per key code: down
    bool haveKeys = false;
    int32_t abs[evc::kAbsCount] = {};
    uint64_t haveAbs = 0;                    // a bit per axis code
    int slider = -1;                         // the slider's EV_SW value, or -1 if unknown

    void setKey(int code, bool down);
    bool key(int code) const;
    void setAbs(int code, int32_t value);
};

class EvdevPad {
public:
    // sliderPlayValue: the slider's EV_SW value that means PLAY (0 or 1).
    explicit EvdevPad(int sliderPlayValue = 0);

    // An axis's range, from EVIOCGABS. Until set, sticks are -32767..32767 and triggers 0..255.
    void setAxisRange(int code, int32_t min, int32_t max);

    // The state before the first event. Sticks and the slider take effect. Buttons, the
    // D-pad, and triggers already down are ignored until they are let go, so the press that
    // launched the app does nothing here.
    void start(const EvdevSnapshot& s);

    // Call at the start of each frame: clears the frame's edges.
    void beginFrame();

    // Events in the order the kernel delivered them. Each button change is an edge at the
    // event's time. Home, the volume keys, key repeats, and unknown codes are ignored.
    void feed(const RawInputEvent* events, int count);

    // True once the kernel has said it dropped events (SYN_DROPPED) and the report that
    // ends the gap has arrived. Read a snapshot then and hand it to resync().
    bool needsResync() const { return resyncDue_; }
    // Brings every control to the snapshot, as edges at `time`.
    void resync(const EvdevSnapshot& s, double time);
    // Lets everything go (the device was lost), as edges at `time`.
    void releaseAll(double time);

    // Sets held/pressed/released/events, the sticks (after the dead zone), and play.
    // Leaves frame.time and frame.dt alone.
    void fill(InputFrame& frame) const;

    uint32_t held() const { return tracker_.held(); }
    int sliderRaw() const { return slider_; }   // -1 until known
    bool play() const { return slider_ >= 0 && slider_ == sliderPlayValue_; }
    long dropCount() const { return drops_; }

private:
    struct Range {
        int32_t min, max;
    };

    void setButton(Btn b, bool down, double time);
    void setKey(int code, bool down, double time);
    void setAbs(int code, int32_t value, double time);
    void setTrigger(bool& state, Btn b, int code, int32_t value, double time);
    float axisUnit(int code) const;

    int sliderPlayValue_;
    ButtonTracker tracker_;
    uint32_t masked_ = 0;          // held at start: ignored until let go
    Range range_[evc::kAbsCount];
    int32_t abs_[evc::kAbsCount] = {};
    int hatX_ = 0, hatY_ = 0;
    bool l2Axis_ = false, r2Axis_ = false;   // triggers past their threshold
    bool l2Key_ = false, r2Key_ = false;     // BTN_TL2/TR2, for pads that have them
    int slider_ = -1;
    bool dropping_ = false;        // between SYN_DROPPED and the next SYN_REPORT
    bool resyncDue_ = false;
    long drops_ = 0;
};

// Which button an EV_KEY code is; false for codes the app ignores (Home, volume, unknown).
// L2/R2 come from the trigger axes, so BTN_TL2/TR2 are handled by EvdevPad itself.
bool evdevKeyToButton(int code, Btn& out);

}  // namespace plat
}  // namespace nr
