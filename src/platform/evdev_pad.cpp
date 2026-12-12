// SPDX-License-Identifier: GPL-3.0-or-later
#include "platform/evdev_pad.h"

namespace nr {
namespace plat {

namespace {

// Triggers count as pressed from half travel and as let go below a quarter. The Brick Pro's
// only ever report 0 or 255, so this matters only for other pads.
const float kTriggerOn = 0.5f;
const float kTriggerOff = 0.25f;

}  // namespace

void EvdevSnapshot::setKey(int code, bool down) {
    if (code < 0 || code >= evc::kKeyCount) return;
    const uint8_t m = uint8_t(1u << (code & 7));
    if (down) keys[code >> 3] |= m;
    else keys[code >> 3] &= uint8_t(~m);
}

bool EvdevSnapshot::key(int code) const {
    if (code < 0 || code >= evc::kKeyCount) return false;
    return (keys[code >> 3] & (1u << (code & 7))) != 0;
}

void EvdevSnapshot::setAbs(int code, int32_t value) {
    if (code < 0 || code >= evc::kAbsCount) return;
    abs[code] = value;
    haveAbs |= uint64_t(1) << code;
}

bool evdevKeyToButton(int code, Btn& out) {
    switch (code) {
    case evc::kBtnB: out = Btn::A; return true;        // positional codes: east is printed A
    case evc::kBtnA: out = Btn::B; return true;        // south is printed B
    case evc::kBtnY: out = Btn::X; return true;        // north is printed X
    case evc::kBtnX: out = Btn::Y; return true;        // west is printed Y
    case evc::kBtnTL: out = Btn::L1; return true;
    case evc::kBtnTR: out = Btn::R1; return true;
    case evc::kBtnSelect: out = Btn::Select; return true;
    case evc::kBtnStart: out = Btn::Start; return true;
    case evc::kBtnMode: out = Btn::Menu; return true;
    case evc::kBtnThumbL: out = Btn::L3; return true;
    case evc::kBtnThumbR: out = Btn::R3; return true;
    case evc::kKeyF1: out = Btn::F1; return true;
    case evc::kKeyF2: out = Btn::F2; return true;
    default: return false;   // Home, volume, and anything else: the system's or unknown
    }
}

EvdevPad::EvdevPad(int sliderPlayValue) : sliderPlayValue_(sliderPlayValue) {
    for (int i = 0; i < evc::kAbsCount; ++i) {
        range_[i].min = -32767;
        range_[i].max = 32767;
    }
    range_[evc::kAbsZ].min = range_[evc::kAbsRz].min = 0;
    range_[evc::kAbsZ].max = range_[evc::kAbsRz].max = 255;
    range_[evc::kAbsHat0X].min = range_[evc::kAbsHat0Y].min = -1;
    range_[evc::kAbsHat0X].max = range_[evc::kAbsHat0Y].max = 1;
}

void EvdevPad::setAxisRange(int code, int32_t min, int32_t max) {
    if (code < 0 || code >= evc::kAbsCount || max <= min) return;
    range_[code].min = min;
    range_[code].max = max;
}

void EvdevPad::beginFrame() { tracker_.beginFrame(); }

void EvdevPad::setButton(Btn b, bool down, double time) {
    const uint32_t m = bit(b);
    if (masked_ & m) {
        if (!down) masked_ &= ~m;   // let go at last: from now on it counts
        return;
    }
    tracker_.set(b, down, time);
}

void EvdevPad::setKey(int code, bool down, double time) {
    if (code == evc::kBtnTL2) {
        l2Key_ = down;
        setButton(Btn::L2, l2Key_ || l2Axis_, time);
        return;
    }
    if (code == evc::kBtnTR2) {
        r2Key_ = down;
        setButton(Btn::R2, r2Key_ || r2Axis_, time);
        return;
    }
    Btn b;
    if (evdevKeyToButton(code, b)) setButton(b, down, time);
}

void EvdevPad::setTrigger(bool& state, Btn b, int code, int32_t value, double time) {
    const Range& r = range_[code];
    const float u = float(value - r.min) / float(r.max - r.min);
    if (!state && u >= kTriggerOn) state = true;
    else if (state && u < kTriggerOff) state = false;
    const bool key = b == Btn::L2 ? l2Key_ : r2Key_;
    setButton(b, state || key, time);
}

void EvdevPad::setAbs(int code, int32_t value, double time) {
    if (code < 0 || code >= evc::kAbsCount) return;
    abs_[code] = value;
    switch (code) {
    case evc::kAbsHat0X:
        hatX_ = value < 0 ? -1 : (value > 0 ? 1 : 0);
        setButton(Btn::Left, hatX_ < 0, time);
        setButton(Btn::Right, hatX_ > 0, time);
        break;
    case evc::kAbsHat0Y:
        hatY_ = value < 0 ? -1 : (value > 0 ? 1 : 0);
        setButton(Btn::Up, hatY_ < 0, time);
        setButton(Btn::Down, hatY_ > 0, time);
        break;
    case evc::kAbsZ: setTrigger(l2Axis_, Btn::L2, code, value, time); break;
    case evc::kAbsRz: setTrigger(r2Axis_, Btn::R2, code, value, time); break;
    default: break;   // sticks are read in fill()
    }
}

void EvdevPad::start(const EvdevSnapshot& s) {
    // Sticks and the slider as they are now.
    static const int kSticks[4] = {evc::kAbsX, evc::kAbsY, evc::kAbsRx, evc::kAbsRy};
    for (int i = 0; i < 4; ++i) {
        const int code = kSticks[i];
        const Range& r = range_[code];
        abs_[code] = (s.haveAbs & (uint64_t(1) << code)) ? s.abs[code] : r.min + (r.max - r.min) / 2;
    }
    if (s.slider >= 0) slider_ = s.slider;

    // Anything already down is masked until it is let go.
    masked_ = 0;
    tracker_ = ButtonTracker();
    if (s.haveKeys) {
        for (int code = 0; code < evc::kKeyCount; ++code) {
            if (!s.key(code)) continue;
            Btn b;
            if (evdevKeyToButton(code, b)) masked_ |= bit(b);
            if (code == evc::kBtnTL2) masked_ |= bit(Btn::L2);
            if (code == evc::kBtnTR2) masked_ |= bit(Btn::R2);
        }
    }
    if (s.haveAbs & (uint64_t(1) << evc::kAbsHat0X)) {
        const int32_t v = s.abs[evc::kAbsHat0X];
        if (v < 0) masked_ |= bit(Btn::Left);
        if (v > 0) masked_ |= bit(Btn::Right);
    }
    if (s.haveAbs & (uint64_t(1) << evc::kAbsHat0Y)) {
        const int32_t v = s.abs[evc::kAbsHat0Y];
        if (v < 0) masked_ |= bit(Btn::Up);
        if (v > 0) masked_ |= bit(Btn::Down);
    }
    static const int kTriggers[2] = {evc::kAbsZ, evc::kAbsRz};
    for (int i = 0; i < 2; ++i) {
        const int code = kTriggers[i];
        if (!(s.haveAbs & (uint64_t(1) << code))) continue;
        const Range& r = range_[code];
        if (float(s.abs[code] - r.min) / float(r.max - r.min) >= kTriggerOn)
            masked_ |= bit(i == 0 ? Btn::L2 : Btn::R2);
    }
    hatX_ = hatY_ = 0;
    l2Axis_ = r2Axis_ = l2Key_ = r2Key_ = false;
    dropping_ = resyncDue_ = false;
}

void EvdevPad::feed(const RawInputEvent* events, int count) {
    for (int i = 0; i < count; ++i) {
        const RawInputEvent& e = events[i];
        if (e.type == evc::kSyn) {
            if (e.code == evc::kSynDropped) {
                dropping_ = true;
                ++drops_;
            } else if (e.code == evc::kSynReport && dropping_) {
                dropping_ = false;
                resyncDue_ = true;
            }
            continue;
        }
        if (dropping_) continue;   // part of a broken report: the snapshot will cover it
        switch (e.type) {
        case evc::kKey:
            if (e.value == 0 || e.value == 1) setKey(e.code, e.value == 1, e.time);   // 2 is a repeat
            break;
        case evc::kAbs:
            setAbs(e.code, e.value, e.time);
            break;
        case evc::kSw:
            if (e.code == evc::kSwTabletMode) slider_ = e.value ? 1 : 0;
            break;
        default:
            break;
        }
    }
}

void EvdevPad::resync(const EvdevSnapshot& s, double time) {
    resyncDue_ = false;
    dropping_ = false;
    if (s.haveKeys) {
        static const int kCodes[] = {evc::kBtnA, evc::kBtnB, evc::kBtnX, evc::kBtnY, evc::kBtnTL,
                                     evc::kBtnTR, evc::kBtnTL2, evc::kBtnTR2, evc::kBtnSelect,
                                     evc::kBtnStart, evc::kBtnMode, evc::kBtnThumbL, evc::kBtnThumbR,
                                     evc::kKeyF1, evc::kKeyF2};
        for (size_t i = 0; i < sizeof(kCodes) / sizeof(kCodes[0]); ++i) setKey(kCodes[i], s.key(kCodes[i]), time);
    }
    for (int code = 0; code < evc::kAbsCount; ++code)
        if (s.haveAbs & (uint64_t(1) << code)) setAbs(code, s.abs[code], time);
    if (s.slider >= 0) slider_ = s.slider;
}

void EvdevPad::releaseAll(double time) {
    dropping_ = resyncDue_ = false;
    for (int i = 0; i < int(Btn::Count); ++i) setButton(Btn(i), false, time);
    masked_ = 0;
    hatX_ = hatY_ = 0;
    l2Axis_ = r2Axis_ = l2Key_ = r2Key_ = false;
    // Sticks to the middle of their range, which is where fill() measures from.
    static const int kSticks[4] = {evc::kAbsX, evc::kAbsY, evc::kAbsRx, evc::kAbsRy};
    for (int i = 0; i < 4; ++i) {
        const Range& r = range_[kSticks[i]];
        abs_[kSticks[i]] = r.min + (r.max - r.min) / 2;
    }
}

float EvdevPad::axisUnit(int code) const {
    const Range& r = range_[code];
    const double centre = (double(r.min) + double(r.max)) * 0.5;
    const double half = (double(r.max) - double(r.min)) * 0.5;
    double u = (double(abs_[code]) - centre) / half;
    if (u < -1.0) u = -1.0;
    if (u > 1.0) u = 1.0;
    return float(u);
}

void EvdevPad::fill(InputFrame& f) const {
    tracker_.fill(f);
    // evdev counts down as positive; the app wants up positive.
    float lx = axisUnit(evc::kAbsX), ly = -axisUnit(evc::kAbsY);
    float rx = axisUnit(evc::kAbsRx), ry = -axisUnit(evc::kAbsRy);
    applyRadialDeadZone(lx, ly);
    applyRadialDeadZone(rx, ry);
    f.lx = lx;
    f.ly = ly;
    f.rx = rx;
    f.ry = ry;
    f.play = play();
}

}  // namespace plat
}  // namespace nr
