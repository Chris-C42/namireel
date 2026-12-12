// SPDX-License-Identifier: GPL-3.0-or-later
// Keyboard and SDL game controllers as the Brick Pro's controls (DESIGN.md section 3,
// "Desktop"). Keys are read by position (scancode), so the clusters keep their shape on any
// layout:
//
//   W A S D          D-pad                T F G H        left stick (T up, G down, F left, H right)
//   I J K L          X Y B A (I top, J left, K bottom, L right)
//   Q / E            L1 / R1              arrow keys     right stick
//   1 / 3            L2 / R2              Z / C          L3 / R3
//   Enter  Tab  Esc  Start  Select  Menu  F1 / F2        F1 / F2
//   Space            flips the slider     Left Shift     halves stick-key deflection
//   Ctrl+Q           quits (so does closing the window, and "quit" in the system sheet)
//
// Controllers are mapped by position: bottom face button = B, right = A, left = Y, top = X.
#include "platform/input_source.h"

#include <cmath>
#include <vector>

#include <SDL.h>

namespace nr {
namespace plat {

namespace {

const float kKeyRampSeconds = 0.150f;      // stick keys: rest to full deflection
const float kKeyReleaseSeconds = 0.050f;   // and back, about as fast as a real stick recentres
const int kTriggerThreshold = 16384;       // halfway

bool keyToButton(SDL_Scancode sc, Btn& out) {
    switch (sc) {
    case SDL_SCANCODE_W: out = Btn::Up; return true;
    case SDL_SCANCODE_S: out = Btn::Down; return true;
    case SDL_SCANCODE_A: out = Btn::Left; return true;
    case SDL_SCANCODE_D: out = Btn::Right; return true;
    case SDL_SCANCODE_I: out = Btn::X; return true;
    case SDL_SCANCODE_J: out = Btn::Y; return true;
    case SDL_SCANCODE_K: out = Btn::B; return true;
    case SDL_SCANCODE_L: out = Btn::A; return true;
    case SDL_SCANCODE_Q: out = Btn::L1; return true;
    case SDL_SCANCODE_E: out = Btn::R1; return true;
    case SDL_SCANCODE_1: out = Btn::L2; return true;
    case SDL_SCANCODE_3: out = Btn::R2; return true;
    case SDL_SCANCODE_Z: out = Btn::L3; return true;
    case SDL_SCANCODE_C: out = Btn::R3; return true;
    case SDL_SCANCODE_RETURN: out = Btn::Start; return true;
    case SDL_SCANCODE_TAB: out = Btn::Select; return true;
    case SDL_SCANCODE_ESCAPE: out = Btn::Menu; return true;
    case SDL_SCANCODE_F1: out = Btn::F1; return true;
    case SDL_SCANCODE_F2: out = Btn::F2; return true;
    default: return false;
    }
}

// SDL names face buttons after an Xbox pad: its A is the bottom one, B the right one.
bool padToButton(Uint8 button, Btn& out) {
    switch (button) {
    case SDL_CONTROLLER_BUTTON_A: out = Btn::B; return true;
    case SDL_CONTROLLER_BUTTON_B: out = Btn::A; return true;
    case SDL_CONTROLLER_BUTTON_X: out = Btn::Y; return true;
    case SDL_CONTROLLER_BUTTON_Y: out = Btn::X; return true;
    case SDL_CONTROLLER_BUTTON_DPAD_UP: out = Btn::Up; return true;
    case SDL_CONTROLLER_BUTTON_DPAD_DOWN: out = Btn::Down; return true;
    case SDL_CONTROLLER_BUTTON_DPAD_LEFT: out = Btn::Left; return true;
    case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: out = Btn::Right; return true;
    case SDL_CONTROLLER_BUTTON_LEFTSHOULDER: out = Btn::L1; return true;
    case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: out = Btn::R1; return true;
    case SDL_CONTROLLER_BUTTON_LEFTSTICK: out = Btn::L3; return true;
    case SDL_CONTROLLER_BUTTON_RIGHTSTICK: out = Btn::R3; return true;
    case SDL_CONTROLLER_BUTTON_BACK: out = Btn::Select; return true;
    case SDL_CONTROLLER_BUTTON_START: out = Btn::Start; return true;
    case SDL_CONTROLLER_BUTTON_GUIDE: out = Btn::Menu; return true;
    default: return false;
    }
}

float axisUnit(Sint16 v) {
    const float f = float(v) / 32767.f;
    return f < -1.f ? -1.f : f;
}

float approach(float current, float target, float dt) {
    // Returning to rest is quicker than pushing out.
    const bool releasing = std::fabs(target) < std::fabs(current) || target * current < 0.f;
    const float step = dt / (releasing ? kKeyReleaseSeconds : kKeyRampSeconds);
    const float d = target - current;
    if (d > step) return current + step;
    if (d < -step) return current - step;
    return target;
}

float clampUnit(float v) { return v < -1.f ? -1.f : (v > 1.f ? 1.f : v); }

class SdlInput : public InputSource {
public:
    SdlInput() {
        // Face buttons by position on every pad, Nintendo ones included.
        SDL_SetHint(SDL_HINT_GAMECONTROLLER_USE_BUTTON_LABELS, "0");
        if (!SDL_WasInit(SDL_INIT_GAMECONTROLLER)) SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER);
    }
    ~SdlInput() override {
        for (size_t i = 0; i < pads_.size(); ++i) SDL_GameControllerClose(pads_[i]);
    }

    void poll(double now, float dt, InputFrame& frame) override {
        tracker_.beginFrame();

        SDL_PumpEvents();
        const Uint32 ticksNow = SDL_GetTicks();
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            // SDL stamps events in its own milliseconds; place them on the frame clock by age.
            Sint32 ageMs = Sint32(ticksNow - ev.common.timestamp);
            if (ageMs < 0) ageMs = 0;
            double t = now - double(ageMs) * 0.001;
            if (t < lastNow_) t = lastNow_;
            handle(ev, t);
        }

        // Stick keys ramp, so rate controls can be worked from a keyboard.
        const float full = shift_ ? 0.5f : 1.f;
        keyLx_ = approach(keyLx_, (float(keyL_[3]) - float(keyL_[2])) * full, dt);
        keyLy_ = approach(keyLy_, (float(keyL_[0]) - float(keyL_[1])) * full, dt);
        keyRx_ = approach(keyRx_, (float(keyR_[3]) - float(keyR_[2])) * full, dt);
        keyRy_ = approach(keyRy_, (float(keyR_[0]) - float(keyR_[1])) * full, dt);

        // Controller sticks: with several pads, the one pushed furthest wins each stick.
        float plx = 0.f, ply = 0.f, prx = 0.f, pry = 0.f;
        for (size_t i = 0; i < pads_.size(); ++i) {
            SDL_GameController* pad = pads_[i];
            float x = axisUnit(SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_LEFTX));
            float y = -axisUnit(SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_LEFTY));   // SDL: down is positive
            applyRadialDeadZone(x, y);
            if (x * x + y * y > plx * plx + ply * ply) { plx = x; ply = y; }
            x = axisUnit(SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_RIGHTX));
            y = -axisUnit(SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_RIGHTY));
            applyRadialDeadZone(x, y);
            if (x * x + y * y > prx * prx + pry * pry) { prx = x; pry = y; }
        }

        frame = InputFrame();
        frame.time = now;
        frame.dt = dt;
        tracker_.fill(frame);
        frame.lx = clampUnit(plx + keyLx_);
        frame.ly = clampUnit(ply + keyLy_);
        frame.rx = clampUnit(prx + keyRx_);
        frame.ry = clampUnit(pry + keyRy_);
        frame.play = play_;
        lastNow_ = now;
    }

    bool quitRequested() const override { return quit_; }

private:
    void setKey(Btn b, bool down, double t) {
        if (down) keyHeld_ |= bit(b); else keyHeld_ &= ~bit(b);
        tracker_.set(b, ((keyHeld_ | padHeld_) & bit(b)) != 0, t);
    }
    void setPad(Btn b, bool down, double t) {
        if (down) padHeld_ |= bit(b); else padHeld_ &= ~bit(b);
        tracker_.set(b, ((keyHeld_ | padHeld_) & bit(b)) != 0, t);
    }

    void handle(const SDL_Event& ev, double t) {
        switch (ev.type) {
        case SDL_QUIT:
            quit_ = true;
            break;

        case SDL_KEYDOWN:
        case SDL_KEYUP: {
            if (ev.key.repeat) break;
            const bool down = ev.type == SDL_KEYDOWN;
            const SDL_Scancode sc = ev.key.keysym.scancode;
            // Ctrl+Q quits. (Esc is the Menu button and is held to pick a room, so holding
            // it must never quit.)
            if (sc == SDL_SCANCODE_Q && down && (ev.key.keysym.mod & KMOD_CTRL)) {
                quit_ = true;
                break;
            }
            Btn b;
            if (keyToButton(sc, b)) setKey(b, down, t);
            switch (sc) {
            case SDL_SCANCODE_T: keyL_[0] = down; break;
            case SDL_SCANCODE_G: keyL_[1] = down; break;
            case SDL_SCANCODE_F: keyL_[2] = down; break;
            case SDL_SCANCODE_H: keyL_[3] = down; break;
            case SDL_SCANCODE_UP: keyR_[0] = down; break;
            case SDL_SCANCODE_DOWN: keyR_[1] = down; break;
            case SDL_SCANCODE_LEFT: keyR_[2] = down; break;
            case SDL_SCANCODE_RIGHT: keyR_[3] = down; break;
            case SDL_SCANCODE_LSHIFT: shift_ = down; break;
            case SDL_SCANCODE_SPACE: if (down) play_ = !play_; break;
            default: break;
            }
            break;
        }

        case SDL_CONTROLLERDEVICEADDED: {
            SDL_GameController* pad = SDL_GameControllerOpen(ev.cdevice.which);
            if (!pad) break;
            bool known = false;
            for (size_t i = 0; i < pads_.size(); ++i) known = known || pads_[i] == pad;
            if (known) SDL_GameControllerClose(pad);   // opening twice only bumped its use count
            else pads_.push_back(pad);
            break;
        }
        case SDL_CONTROLLERDEVICEREMOVED:
            for (size_t i = 0; i < pads_.size(); ++i) {
                SDL_Joystick* joy = SDL_GameControllerGetJoystick(pads_[i]);
                if (joy && SDL_JoystickInstanceID(joy) == ev.cdevice.which) {
                    SDL_GameControllerClose(pads_[i]);
                    pads_.erase(pads_.begin() + long(i));
                    break;
                }
            }
            // Whatever that pad was holding is let go.
            for (int i = 0; i < int(Btn::Count); ++i) {
                const Btn b = Btn(i);
                if ((padHeld_ & bit(b)) && !anyPadHolds(b)) setPad(b, false, t);
            }
            break;

        case SDL_CONTROLLERBUTTONDOWN:
        case SDL_CONTROLLERBUTTONUP: {
            const bool down = ev.type == SDL_CONTROLLERBUTTONDOWN;
            Btn b;
            if (padToButton(ev.cbutton.button, b)) {
                setPad(b, down, t);
            } else if (down && (ev.cbutton.button == SDL_CONTROLLER_BUTTON_MISC1 ||
                                ev.cbutton.button == SDL_CONTROLLER_BUTTON_TOUCHPAD)) {
                play_ = !play_;
            }
            break;
        }
        case SDL_CONTROLLERAXISMOTION:
            if (ev.caxis.axis == SDL_CONTROLLER_AXIS_TRIGGERLEFT) setPad(Btn::L2, ev.caxis.value > kTriggerThreshold, t);
            else if (ev.caxis.axis == SDL_CONTROLLER_AXIS_TRIGGERRIGHT) setPad(Btn::R2, ev.caxis.value > kTriggerThreshold, t);
            break;

        default:
            break;
        }
    }

    bool anyPadHolds(Btn b) const {
        for (size_t i = 0; i < pads_.size(); ++i) {
            SDL_GameController* pad = pads_[i];
            if (b == Btn::L2) {
                if (SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_TRIGGERLEFT) > kTriggerThreshold) return true;
                continue;
            }
            if (b == Btn::R2) {
                if (SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_TRIGGERRIGHT) > kTriggerThreshold) return true;
                continue;
            }
            for (int sb = 0; sb < SDL_CONTROLLER_BUTTON_MAX; ++sb) {
                Btn mapped;
                if (padToButton(Uint8(sb), mapped) && mapped == b &&
                    SDL_GameControllerGetButton(pad, SDL_GameControllerButton(sb))) return true;
            }
        }
        return false;
    }

    ButtonTracker tracker_;
    uint32_t keyHeld_ = 0, padHeld_ = 0;
    bool keyL_[4] = {false, false, false, false};   // up, down, left, right
    bool keyR_[4] = {false, false, false, false};
    bool shift_ = false;
    float keyLx_ = 0.f, keyLy_ = 0.f, keyRx_ = 0.f, keyRy_ = 0.f;
    std::vector<SDL_GameController*> pads_;
    bool play_ = false;
    bool quit_ = false;
    double lastNow_ = 0.0;
};

}  // namespace

std::unique_ptr<InputSource> makeSdlInput() {
    return std::unique_ptr<InputSource>(new SdlInput());
}

}  // namespace plat
}  // namespace nr
