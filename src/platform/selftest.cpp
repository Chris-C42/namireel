// SPDX-License-Identifier: GPL-3.0-or-later
#include "platform/selftest.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#if defined(NR_HAVE_ALSA) && NR_HAVE_ALSA
#include <unistd.h>
#endif

#include "platform/audio_device.h"
#include "platform/bt_route.h"
#include "platform/evdev_pad.h"

namespace nr {
namespace plat {

namespace {

struct Checks {
    const char* suite;
    int count = 0;
    int failed = 0;

    explicit Checks(const char* s) : suite(s) {}

    void that(bool ok, const char* fmt, ...) {
        ++count;
        if (ok) return;
        ++failed;
        char msg[256];
        va_list ap;
        va_start(ap, fmt);
        std::vsnprintf(msg, sizeof(msg), fmt, ap);
        va_end(ap);
        std::printf("FAIL %s: %s\n", suite, msg);
    }

    void near(float got, float want, float tol, const char* what) {
        that(std::fabs(got - want) <= tol, "%s: got %.4f, want %.4f", what, double(got), double(want));
    }

    int finish() {
        if (failed == 0) std::printf("namireel: %s self-test: all %d checks passed\n", suite, count);
        else std::printf("namireel: %s self-test: %d of %d checks FAILED\n", suite, failed, count);
        std::fflush(stdout);
        return failed == 0 ? 0 : 1;
    }
};

// A pad that starts with nothing held and the slider at rest.
struct Rig {
    EvdevPad pad;
    std::vector<RawInputEvent> evs;
    InputFrame f;

    explicit Rig(int playValue = 0, int slider = 1) : pad(playValue) {
        EvdevSnapshot s;
        s.haveKeys = true;
        s.slider = slider;
        pad.start(s);
    }
    Rig& ev(double t, int type, int code, int value) {
        RawInputEvent e;
        e.time = t;
        e.type = uint16_t(type);
        e.code = uint16_t(code);
        e.value = value;
        evs.push_back(e);
        return *this;
    }
    Rig& key(double t, int code, int value) { return ev(t, evc::kKey, code, value).ev(t, evc::kSyn, evc::kSynReport, 0); }
    Rig& abs(double t, int code, int value) { return ev(t, evc::kAbs, code, value).ev(t, evc::kSyn, evc::kSynReport, 0); }
    // Feeds what was queued as one frame and reads the result.
    const InputFrame& frame() {
        pad.beginFrame();
        pad.feed(evs.data(), int(evs.size()));
        evs.clear();
        f = InputFrame();
        pad.fill(f);
        return f;
    }
};

const char* btnName(Btn b) {
    static const char* const kNames[] = {"Up", "Down", "Left", "Right", "A", "B", "X", "Y", "L1", "R1",
                                         "L2", "R2", "L3", "R3", "Start", "Select", "Menu", "F1", "F2"};
    const int i = int(b);
    return i >= 0 && i < int(Btn::Count) ? kNames[i] : "?";
}

void testButtons(Checks& c) {
    struct Case { int code; Btn btn; const char* name; };
    static const Case kCases[] = {
        {evc::kBtnB, Btn::A, "BTN_B 305 (printed A)"},     {evc::kBtnA, Btn::B, "BTN_A 304 (printed B)"},
        {evc::kBtnY, Btn::X, "BTN_Y 308 (printed X)"},     {evc::kBtnX, Btn::Y, "BTN_X 307 (printed Y)"},
        {evc::kBtnTL, Btn::L1, "BTN_TL 310"},              {evc::kBtnTR, Btn::R1, "BTN_TR 311"},
        {evc::kBtnSelect, Btn::Select, "BTN_SELECT 314"},  {evc::kBtnStart, Btn::Start, "BTN_START 315"},
        {evc::kBtnMode, Btn::Menu, "BTN_MODE 316"},        {evc::kBtnThumbL, Btn::L3, "BTN_THUMBL 317"},
        {evc::kBtnThumbR, Btn::R3, "BTN_THUMBR 318"},      {evc::kKeyF1, Btn::F1, "KEY_F1 59"},
        {evc::kKeyF2, Btn::F2, "KEY_F2 60"},
    };
    for (size_t i = 0; i < sizeof(kCases) / sizeof(kCases[0]); ++i) {
        const Case& k = kCases[i];
        Rig r;
        const InputFrame& a = r.key(1.25, k.code, 1).frame();
        c.that(a.held == bit(k.btn) && a.pressed == bit(k.btn) && a.released == 0,
               "%s down: held %08x pressed %08x released %08x, want %s", k.name, a.held, a.pressed, a.released,
               btnName(k.btn));
        c.that(a.eventCount == 1 && a.events[0].button == k.btn && a.events[0].down && a.events[0].time == 1.25,
               "%s down: %d events, first %s %s at %.3f", k.name, a.eventCount, btnName(a.events[0].button),
               a.events[0].down ? "down" : "up", a.events[0].time);

        const InputFrame& b = r.key(1.5, k.code, 2).frame();   // auto-repeat: nothing new
        c.that(b.held == bit(k.btn) && b.pressed == 0 && b.eventCount == 0, "%s repeat: an edge appeared", k.name);

        const InputFrame& u = r.key(1.75, k.code, 0).frame();
        c.that(u.held == 0 && u.pressed == 0 && u.released == bit(k.btn), "%s up: held %08x released %08x", k.name,
               u.held, u.released);
        c.that(u.eventCount == 1 && !u.events[0].down && u.events[0].time == 1.75, "%s up: event", k.name);
    }

    // The system's keys and anything unknown leave no trace.
    static const int kIgnored[] = {evc::kKeyHomepage, evc::kKeyVolumeDown, evc::kKeyVolumeUp, 0x132 /* BTN_C */,
                                   30 /* KEY_A */, 0x2ff};
    for (size_t i = 0; i < sizeof(kIgnored) / sizeof(kIgnored[0]); ++i) {
        Rig r;
        const InputFrame& f = r.key(1.0, kIgnored[i], 1).frame();
        c.that(f.held == 0 && f.pressed == 0 && f.eventCount == 0, "key %d should be ignored", kIgnored[i]);
    }

    // Several edges in one frame keep their order and times.
    Rig r;
    r.key(2.0, evc::kBtnA, 1).key(2.01, evc::kBtnB, 1).key(2.02, evc::kBtnA, 0);
    const InputFrame& f = r.frame();
    c.that(f.eventCount == 3 && f.events[0].button == Btn::B && f.events[1].button == Btn::A &&
               f.events[2].button == Btn::B && !f.events[2].down && f.events[1].time == 2.01,
           "edges in one frame out of order");
    c.that(f.held == bit(Btn::A) && f.pressed == (bit(Btn::A) | bit(Btn::B)) && f.released == bit(Btn::B),
           "edges in one frame: held %08x pressed %08x released %08x", f.held, f.pressed, f.released);

    // More edges than InputFrame holds: the bits still count.
    Rig o;
    for (int i = 0; i < 20; ++i) o.key(3.0 + i * 0.001, evc::kBtnStart, 1).key(3.0 + i * 0.001, evc::kBtnStart, 0);
    o.key(3.5, evc::kBtnY, 1);
    const InputFrame& of = o.frame();
    c.that(of.eventCount == InputFrame::kMaxEvents && (of.pressed & bit(Btn::X)) && (of.held & bit(Btn::X)),
           "overflowing frame: %d events, X pressed %d", of.eventCount, int((of.pressed & bit(Btn::X)) != 0));
}

void testHat(Checks& c) {
    Rig r;
    const InputFrame& a = r.abs(1.0, evc::kAbsHat0X, -1).frame();
    c.that(a.held == bit(Btn::Left) && a.pressed == bit(Btn::Left), "hat X -1 is Left");
    const InputFrame& b = r.abs(1.1, evc::kAbsHat0X, 1).frame();
    c.that(b.held == bit(Btn::Right) && b.released == bit(Btn::Left) && b.pressed == bit(Btn::Right),
           "hat X -1 to +1 is Left up, Right down");
    c.that(b.eventCount == 2 && b.events[0].button == Btn::Left && !b.events[0].down && b.events[1].button == Btn::Right,
           "hat X -1 to +1: release comes first");
    const InputFrame& z = r.abs(1.2, evc::kAbsHat0X, 0).frame();
    c.that(z.held == 0 && z.released == bit(Btn::Right), "hat X 0 lets Right go");
    const InputFrame& u = r.abs(1.3, evc::kAbsHat0Y, -1).frame();
    c.that(u.held == bit(Btn::Up), "hat Y -1 is Up");
    const InputFrame& d = r.abs(1.4, evc::kAbsHat0Y, 1).frame();
    c.that(d.held == bit(Btn::Down) && d.released == bit(Btn::Up), "hat Y +1 is Down");
    const InputFrame& diag = r.abs(1.5, evc::kAbsHat0X, -1).frame();
    c.that(diag.held == (bit(Btn::Down) | bit(Btn::Left)), "hat diagonal holds two directions");
}

void testSticks(Checks& c) {
    const float tol = 1e-3f;
    {
        Rig r;
        const InputFrame& f = r.abs(1.0, evc::kAbsX, 32767).frame();
        c.near(f.lx, 1.f, tol, "left stick full right");
        c.near(f.ly, 0.f, tol, "left stick Y at rest");
        const InputFrame& g = r.abs(1.1, evc::kAbsX, -32767).frame();
        c.near(g.lx, -1.f, tol, "left stick full left");
        const InputFrame& h = r.abs(1.2, evc::kAbsX, 0).abs(1.2, evc::kAbsY, -32767).frame();
        c.near(h.ly, 1.f, tol, "left stick pushed up (raw negative) is +1");
        c.near(h.lx, 0.f, tol, "left stick X back at rest");
        const InputFrame& k = r.abs(1.3, evc::kAbsY, 32767).frame();
        c.near(k.ly, -1.f, tol, "left stick pushed down is -1");
        c.that(k.held == 0 && k.eventCount == 0, "sticks make no button edges");
    }
    {
        Rig r;
        const InputFrame& f = r.abs(1.0, evc::kAbsRx, 32767).abs(1.0, evc::kAbsRy, -32767).frame();
        // Diagonal at full throw: the radial zone keeps the direction and caps the length at 1.
        c.near(f.rx, 0.7071f, 2e-3f, "right stick up-right X");
        c.near(f.ry, 0.7071f, 2e-3f, "right stick up-right Y");
        c.near(f.lx + f.ly, 0.f, tol, "left stick untouched by the right one");
        const InputFrame& g = r.abs(1.1, evc::kAbsRx, -32767).abs(1.1, evc::kAbsRy, 0).frame();
        c.near(g.rx, -1.f, tol, "right stick full left");
        c.near(g.ry, 0.f, tol, "right stick Y at rest");
    }
    {
        // The dead zone is the SDL backend's: radial, 0.15, rescaled.
        Rig r;
        const int small = int(0.10f * 32767.f);
        const InputFrame& a = r.abs(1.0, evc::kAbsX, small).abs(1.0, evc::kAbsY, small).frame();
        c.that(a.lx == 0.f && a.ly == 0.f, "inside the radial dead zone (0.14 diagonal): %.4f %.4f", double(a.lx),
               double(a.ly));
        const InputFrame& b = r.abs(1.1, evc::kAbsX, int(0.575f * 32767.f)).abs(1.1, evc::kAbsY, 0).frame();
        c.near(b.lx, 0.5f, 2e-3f, "0.575 out is 0.5 after the dead zone");
        const InputFrame& d = r.abs(1.2, evc::kAbsX, int(0.6f * 32767.f)).abs(1.2, evc::kAbsY, int(-0.6f * 32767.f)).frame();
        float x = 0.6f, y = 0.6f;
        applyRadialDeadZone(x, y);
        c.near(d.lx, x, 2e-3f, "diagonal X matches the shared dead zone");
        c.near(d.ly, y, 2e-3f, "diagonal Y matches the shared dead zone");
    }
    {
        // Another range: 0..255 has its middle at 127.5.
        Rig r;
        r.pad.setAxisRange(evc::kAbsX, 0, 255);
        const InputFrame& f = r.abs(1.0, evc::kAbsX, 255).frame();
        c.near(f.lx, 1.f, tol, "0..255 axis at 255");
        const InputFrame& g = r.abs(1.1, evc::kAbsX, 0).frame();
        c.near(g.lx, -1.f, tol, "0..255 axis at 0");
        const InputFrame& h = r.abs(1.2, evc::kAbsX, 128).frame();
        c.near(h.lx, 0.f, tol, "0..255 axis at 128 is rest");
    }
}

void testTriggers(Checks& c) {
    Rig r;
    const InputFrame& a = r.abs(1.0, evc::kAbsZ, 255).frame();
    c.that(a.held == bit(Btn::L2) && a.pressed == bit(Btn::L2), "ABS_Z 255 is L2");
    const InputFrame& b = r.abs(1.1, evc::kAbsZ, 0).frame();
    c.that(b.held == 0 && b.released == bit(Btn::L2), "ABS_Z 0 lets L2 go");
    const InputFrame& d = r.abs(1.2, evc::kAbsRz, 255).frame();
    c.that(d.held == bit(Btn::R2), "ABS_RZ 255 is R2");
    c.near(d.lx + d.ly + d.rx + d.ry, 0.f, 1e-6f, "triggers do not move the sticks");
    const InputFrame& e = r.abs(1.3, evc::kAbsRz, 0).frame();
    c.that(e.held == 0 && e.released == bit(Btn::R2), "ABS_RZ 0 lets R2 go");

    // In between (other pads): on from half travel, off below a quarter.
    const InputFrame& f = r.abs(1.4, evc::kAbsZ, 100).frame();
    c.that(f.held == 0, "ABS_Z 100 is not yet L2");
    const InputFrame& g = r.abs(1.5, evc::kAbsZ, 130).frame();
    c.that(g.held == bit(Btn::L2), "ABS_Z 130 is L2");
    const InputFrame& h = r.abs(1.6, evc::kAbsZ, 80).frame();
    c.that(h.held == bit(Btn::L2) && h.eventCount == 0, "ABS_Z 80 still holds L2 (no chatter)");
    const InputFrame& k = r.abs(1.7, evc::kAbsZ, 40).frame();
    c.that(k.held == 0, "ABS_Z 40 lets L2 go");

    // Digital trigger buttons, on pads that have them, share the same bit.
    const InputFrame& m = r.key(1.8, evc::kBtnTL2, 1).frame();
    c.that(m.held == bit(Btn::L2), "BTN_TL2 is L2");
    const InputFrame& n = r.abs(1.9, evc::kAbsZ, 255).abs(1.9, evc::kAbsZ, 0).frame();
    c.that(n.held == bit(Btn::L2) && n.eventCount == 0, "L2 stays held while BTN_TL2 is down");
}

void testSlider(Checks& c) {
    for (int playValue = 0; playValue <= 1; ++playValue) {
        Rig r(playValue, 1);
        c.that(r.frame().play == (playValue == 1), "play value %d: slider at rest (1) at start", playValue);
        const InputFrame& a = r.ev(1.0, evc::kSw, evc::kSwTabletMode, 0).ev(1.0, evc::kSyn, evc::kSynReport, 0).frame();
        c.that(a.play == (playValue == 0), "play value %d: slider moved to 0", playValue);
        c.that(a.held == 0 && a.eventCount == 0, "the slider makes no button edges");
        const InputFrame& b = r.ev(1.1, evc::kSw, evc::kSwTabletMode, 1).ev(1.1, evc::kSyn, evc::kSynReport, 0).frame();
        c.that(b.play == (playValue == 1), "play value %d: slider back to 1", playValue);
        const InputFrame& d = r.ev(1.2, evc::kSw, 0 /* SW_LID */, 0).ev(1.2, evc::kSyn, evc::kSynReport, 0).frame();
        c.that(d.play == (playValue == 1), "play value %d: another switch is ignored", playValue);

        Rig s(playValue, 0);   // started with the slider already moved
        c.that(s.frame().play == (playValue == 0), "play value %d: slider at 0 at start", playValue);
    }
    Rig none(0, -1);
    c.that(!none.frame().play, "no slider reading means EDIT");
}

void testStartAndResync(Checks& c) {
    // Held at start (the press that launched the app): ignored until let go.
    {
        EvdevPad pad(0);
        EvdevSnapshot s;
        s.haveKeys = true;
        s.setKey(evc::kBtnB, true);          // printed A
        s.setAbs(evc::kAbsHat0Y, -1);        // Up
        s.setAbs(evc::kAbsZ, 255);           // L2
        s.setAbs(evc::kAbsX, 32767);         // left stick pushed right
        s.slider = 0;
        pad.start(s);
        InputFrame f;
        pad.beginFrame();
        pad.fill(f);
        c.that(f.held == 0 && f.eventCount == 0, "buttons held at start are not seen: %08x", f.held);
        c.near(f.lx, 1.f, 1e-3f, "a stick pushed at start is seen");
        c.that(f.play, "the slider's start position is seen");

        RawInputEvent ev[4];
        ev[0].time = 1.0; ev[0].type = evc::kKey; ev[0].code = evc::kBtnB; ev[0].value = 0;
        ev[1].time = 1.0; ev[1].type = evc::kAbs; ev[1].code = evc::kAbsHat0Y; ev[1].value = 0;
        ev[2].time = 1.0; ev[2].type = evc::kAbs; ev[2].code = evc::kAbsZ; ev[2].value = 0;
        ev[3].time = 1.0; ev[3].type = evc::kSyn; ev[3].code = evc::kSynReport; ev[3].value = 0;
        pad.beginFrame();
        pad.feed(ev, 4);
        f = InputFrame();
        pad.fill(f);
        c.that(f.released == 0 && f.eventCount == 0, "letting go of a start-held button makes no edge");
        ev[0].value = 1;
        pad.beginFrame();
        pad.feed(ev, 1);
        f = InputFrame();
        pad.fill(f);
        c.that(f.pressed == bit(Btn::A), "after letting go, the button works");
    }
    // The kernel dropped events: the rest of that report is ignored, then the snapshot rules.
    {
        Rig r;
        r.key(1.0, evc::kBtnB, 1);   // A down
        r.ev(1.1, evc::kSyn, evc::kSynDropped, 0).ev(1.1, evc::kKey, evc::kBtnY, 1).ev(1.1, evc::kSyn, evc::kSynReport, 0);
        const InputFrame& f = r.frame();
        c.that(r.pad.needsResync(), "SYN_DROPPED then SYN_REPORT asks for a resync");
        c.that(f.held == bit(Btn::A), "events inside the gap are ignored: %08x", f.held);
        EvdevSnapshot s;
        s.haveKeys = true;
        s.setKey(evc::kBtnY, true);   // X down, A up
        s.setAbs(evc::kAbsHat0X, 1);
        s.slider = 0;
        r.pad.beginFrame();
        r.pad.resync(s, 1.2);
        InputFrame g;
        r.pad.fill(g);
        c.that(!r.pad.needsResync(), "resync clears the request");
        c.that(g.held == (bit(Btn::X) | bit(Btn::Right)) && g.released == bit(Btn::A) &&
                   g.pressed == (bit(Btn::X) | bit(Btn::Right)),
               "resync: held %08x pressed %08x released %08x", g.held, g.pressed, g.released);
        c.that(g.play, "resync reads the slider");
        c.that(r.pad.dropCount() == 1, "drops are counted");
    }
    // The pad went away: everything is let go.
    {
        Rig r;
        r.key(1.0, evc::kBtnStart, 1).abs(1.0, evc::kAbsRx, 32767);
        r.frame();
        r.pad.beginFrame();
        r.pad.releaseAll(2.0);
        InputFrame f;
        r.pad.fill(f);
        c.that(f.held == 0 && f.released == bit(Btn::Start), "releaseAll lets Start go");
        c.near(f.rx, 0.f, 1e-3f, "releaseAll centres the sticks");
    }
}

// Which output the sound should be on (platform/bt_route.h).
void testBtRoute(Checks& c) {
    c.that(parseBtAddress("12:34:56:AB:CD:EF") == "12:34:56:AB:CD:EF", "an address is read as it is");
    c.that(parseBtAddress("12:34:56:ab:cd:ef\n") == "12:34:56:AB:CD:EF", "small letters and a line end");
    c.that(parseBtAddress("  12:34:56:AB:CD:EF \r\n") == "12:34:56:AB:CD:EF", "spaces around it");
    c.that(parseBtAddress("").empty(), "an empty file names no headset");
    c.that(parseBtAddress("\n").empty(), "a line end alone names none");
    c.that(parseBtAddress("12:34:56:AB:CD").empty(), "five pairs are not an address");
    c.that(parseBtAddress("12:34:56:AB:CD:EF:00").empty(), "seven pairs are not an address");
    c.that(parseBtAddress("12-34-56-AB-CD-EF").empty(), "dashes are not colons");
    c.that(parseBtAddress("12:34:56:AB:CD:EG").empty(), "G is not a hex digit");
    c.that(parseBtAddress("12:34:56:AB:CD:EF,PROFILE=sco").empty(), "nothing may follow the address");
    c.that(parseBtAddress("00:00:00:00:00:00").empty(), "all zeros is no headset");
    c.that(readBtAddress("").empty(), "no marker file is asked about");
    c.that(readBtAddress("/nonexistent/namireel/btdev_addr").empty(), "a missing marker names no headset");
    c.that(btPcmName("12:34:56:AB:CD:EF") == "bluealsa:DEV=12:34:56:AB:CD:EF,PROFILE=a2dp", "the headset's PCM name");

    const std::string a = "12:34:56:AB:CD:EF", b = "11:22:33:44:55:66";
    const OutputRouter::Route codec = OutputRouter::Codec, bt = OutputRouter::Bluetooth;
    {
        OutputRouter r;
        c.that(r.want(0.0, "", codec) == codec, "no headset: the codec");
        c.that(r.want(10.0, a, codec) == codec, "a headset just named: not yet");
        c.that(r.want(10.5, a, codec) == codec, "half a second: not yet");
        c.that(r.want(11.0, a, codec) == bt, "named for a second: the headset");
        c.that(r.want(11.5, a, bt) == bt, "on the headset it stays");
        c.that(r.want(12.0, "", bt) == codec, "the headset gone: the codec at once");
        c.that(r.want(12.5, "", codec) == codec, "and it stays there");
        c.that(r.want(13.0, a, codec) == codec, "named again: the second starts again");
        c.that(r.want(14.0, a, codec) == bt, "and then the headset");
    }
    {
        OutputRouter r;   // a try that fails is waited out, twice as long each time
        r.want(0.0, a, codec);
        c.that(r.want(1.0, a, codec) == bt, "first try after the second");
        r.bluetoothFailed(1.0);
        c.near(float(r.retryIn(1.0)), 1.5f, 1e-3f, "the first wait");
        c.that(r.want(2.0, a, codec) == codec, "waiting after the first failure");
        c.that(r.want(2.5, a, codec) == bt, "the first wait is over");
        r.bluetoothFailed(2.5);
        c.that(r.want(5.0, a, codec) == codec, "the second wait is 3 s");
        c.that(r.want(5.5, a, codec) == bt, "the second wait is over");
        for (int i = 0; i < 10; ++i) r.bluetoothFailed(5.5);
        c.near(float(r.retryIn(5.5)), 30.f, 1e-3f, "the wait grows to 30 s and no further");
        c.that(r.want(35.0, a, codec) == codec, "still waiting at 29.5 s");
        c.that(r.want(35.5, a, codec) == bt, "tried again after 30 s");
        // Another headset, or the same one gone and back, starts with a clean sheet.
        c.that(r.want(36.0, b, codec) == codec, "another headset: its second first");
        c.that(r.want(37.0, b, codec) == bt, "then it is tried at once");
        // A headset that is named but not connected is looked for again soon, however often.
        for (int i = 0; i < 10; ++i) r.headsetAbsent(37.0);
        c.near(float(r.retryIn(37.0)), 5.f, 1e-3f, "not there: the wait grows to 5 s and no further");
        c.that(r.want(41.9, b, codec) == codec, "still waiting at 4.9 s");
        c.that(r.want(42.0, b, codec) == bt, "looked for again after 5 s");
        c.that(r.want(42.5, b, bt) == bt, "it plays there");
        r.headsetAbsent(60.0);
        c.near(float(r.retryIn(60.0)), 1.5f, 1e-3f, "after it has played, the waits start short again");
        r.want(61.5, b, codec);
        r.bluetoothFailed(62.0);
        r.want(63.0, "", codec);
        r.want(64.0, b, codec);
        c.that(r.want(65.0, b, codec) == bt, "gone and back: what failed is forgotten");
        c.near(float(r.retryIn(65.0)), 0.f, 1e-3f, "no wait is left");
    }
    {
        OutputRouter r;   // the headset breaks while playing: the codec, then the headset again later
        r.want(0.0, a, codec);
        c.that(r.want(1.0, a, codec) == bt, "playing on the headset");
        r.bluetoothFailed(20.0);
        c.that(r.want(20.1, a, codec) == codec, "its output broke: not at once again");
        c.that(r.want(21.5, a, codec) == bt, "a second and a half later it is tried");
    }
    {
        OutputRouter r;   // one headset is replaced by another while the sound is on the first
        r.want(0.0, a, codec);
        r.want(1.0, a, codec);
        c.that(r.want(5.0, b, bt) == codec, "another headset: leave the first one's output");
        c.that(r.want(5.5, b, codec) == codec, "its second first");
        c.that(r.want(6.0, b, codec) == bt, "then the new one");
        c.that(r.address() == b, "the router names the new one");
    }
}

}  // namespace

int runInputSelfTest() {
    Checks c("input");
    testButtons(c);
    testHat(c);
    testSticks(c);
    testTriggers(c);
    testSlider(c);
    testStartAndResync(c);
    return c.finish();
}

int runAudioSelfTest() {
    Checks c("audio");
    const float inf = std::numeric_limits<float>::infinity();
    const float in[] = {0.f, 1.f, -1.f, 0.5f, -0.5f, 2.f, -2.f, inf, -inf, std::nanf(""), 1e-30f, 0.99999f};
    const int16_t want[] = {0, 32767, -32767, 16384, -16384, 32767, -32767, 32767, -32767, 0, 0, 32767};
    const size_t n = sizeof(in) / sizeof(in[0]);
    int16_t out[sizeof(in) / sizeof(in[0])];
    floatToS16(in, out, n);
    for (size_t i = 0; i < n; ++i)
        c.that(out[i] == want[i], "floatToS16(%g) = %d, want %d", double(in[i]), int(out[i]), int(want[i]));

#if defined(NR_HAVE_ALSA) && NR_HAVE_ALSA
    std::string error;
    c.that(alsaCheckConfig(error), "the softvol definition: %s", error.c_str());
#endif
    testBtRoute(c);
    return c.finish();
}

#if defined(NR_HAVE_ALSA) && NR_HAVE_ALSA
namespace {

void countFrames(void* user, float* out, int frames, const float*) {
    static_cast<std::atomic<long>*>(user)->fetch_add(frames);
    for (int i = 0; i < frames * 2; ++i) out[i] = 0.f;
}

void writeText(const std::string& path, const char* text) {
    std::FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return;
    std::fputs(text, f);
    std::fclose(f);
}

// Waits up to `seconds` for the device to have moved `changes` times.
bool waitChanges(AudioDevice& dev, uint32_t changes, double seconds) {
    for (int i = 0; i < int(seconds * 100.0); ++i) {
        if (dev.routeChanges() >= changes) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return dev.routeChanges() >= changes;
}

}  // namespace

// The ALSA backend moving between two outputs while it plays, with alsa-lib's "null" PCM
// standing in for both the codec and the headset, and a file in the temporary folder for the
// firmware's marker. Needs alsa-lib's configuration, but no sound card and no headset.
int runAudioRouteSelfTest() {
    Checks c("audio route");
    const char* tmp = std::getenv("TMPDIR");
    const std::string marker = std::string(tmp && *tmp ? tmp : "/tmp") + "/namireel-selftest-btdev-" + std::to_string(long(getpid()));
    std::remove(marker.c_str());

    std::atomic<long> frames(0);
    AudioFormat want;
    want.bufferFrames = 256;
    std::string error;
    {
        // A headset comes while it plays, and goes again.
        AlsaSettings s;
        s.device = "null";
        s.priority = 0;
        s.bluetoothMarker = marker;
        s.bluetoothPcm = "null";
        std::unique_ptr<AudioDevice> dev = makeAlsaAudioDevice(s);
        if (!dev->open(want, countFrames, &frames, error)) {
            // No alsa-lib configuration here (a bare build machine): nothing to check.
            std::printf("namireel: audio route self-test: skipped, the null PCM does not open (%s)\n", error.c_str());
            return 0;
        }
        c.that(dev->format().bufferFrames == 256, "the app is asked for 256 frames a time, got %d", dev->format().bufferFrames);
        c.that(!dev->onBluetooth(), "no marker: it starts on its own output");
        dev->start();
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        c.that(frames.load() > 0, "it renders");
        c.that(dev->routeChanges() == 0, "nothing has moved yet");

        writeText(marker, "12:34:56:AB:CD:EF\n");
        c.that(waitChanges(*dev, 1, 5.0), "a headset is named: the sound moves (within 5 s)");
        c.that(dev->onBluetooth(), "and is on the headset");
        long before = frames.load();
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        c.that(frames.load() > before, "it renders on the headset");

        std::remove(marker.c_str());
        c.that(waitChanges(*dev, 2, 4.0), "the headset is gone: the sound moves back (within 4 s)");
        c.that(!dev->onBluetooth(), "and is on its own output");
        before = frames.load();
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        c.that(frames.load() > before, "it renders there again");

        writeText(marker, "not an address\n");
        std::this_thread::sleep_for(std::chrono::milliseconds(2500));
        c.that(dev->routeChanges() == 2 && !dev->onBluetooth(), "a marker without an address moves nothing");
        dev->stop();
        dev->close();
    }
    {
        // A headset is there at the start.
        writeText(marker, "12:34:56:AB:CD:EF\n");
        AlsaSettings s;
        s.device = "null";
        s.priority = 0;
        s.bluetoothMarker = marker;
        s.bluetoothPcm = "null";
        std::unique_ptr<AudioDevice> dev = makeAlsaAudioDevice(s);
        c.that(dev->open(want, countFrames, &frames, error), "opens with a headset named: %s", error.c_str());
        c.that(!dev->onBluetooth(), "it opens on its own output: the headset's is the audio thread's to open");
        dev->start();
        c.that(waitChanges(*dev, 1, 1.0), "a headset at the start: the sound is on it within a second");
        c.that(dev->onBluetooth(), "and is there");
        std::remove(marker.c_str());
        c.that(waitChanges(*dev, 2, 4.0), "the headset goes: the sound moves to its own output");
        c.that(!dev->onBluetooth(), "and is there");
        dev->stop();
        dev->close();

        // Stopped while on the headset: the audio thread closes the headset's output itself,
        // and the device can be started again.
        writeText(marker, "12:34:56:AB:CD:EF\n");
        std::unique_ptr<AudioDevice> dev2 = makeAlsaAudioDevice(s);
        c.that(dev2->open(want, countFrames, &frames, error), "opens again: %s", error.c_str());
        dev2->start();
        c.that(waitChanges(*dev2, 1, 1.0) && dev2->onBluetooth(), "on the headset again");
        dev2->stop();
        long before = frames.load();
        dev2->start();
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        c.that(frames.load() > before, "stopped on the headset and started again: it renders");
        dev2->stop();
        dev2->close();
    }
    {
        // A headset is named, but its output does not open: the sound stays where it is, and
        // the app goes on rendering.
        std::remove(marker.c_str());
        AlsaSettings s;
        s.device = "null";
        s.priority = 0;
        s.bluetoothMarker = marker;
        s.bluetoothPcm = "namireel_no_such_pcm";
        std::unique_ptr<AudioDevice> dev = makeAlsaAudioDevice(s);
        c.that(dev->open(want, countFrames, &frames, error), "opens: %s", error.c_str());
        dev->start();
        writeText(marker, "12:34:56:AB:CD:EF\n");
        std::this_thread::sleep_for(std::chrono::milliseconds(3500));
        c.that(dev->routeChanges() == 0 && !dev->onBluetooth(), "a headset that will not open moves nothing");
        const long before = frames.load();
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        c.that(frames.load() > before, "and the sound goes on");
        dev->stop();
        dev->close();

        // The same at the start: it opens on its own output.
        std::unique_ptr<AudioDevice> dev2 = makeAlsaAudioDevice(s);
        c.that(dev2->open(want, countFrames, &frames, error), "opens with a headset that will not: %s", error.c_str());
        c.that(!dev2->onBluetooth(), "and is on its own output");
        dev2->close();
    }
    std::remove(marker.c_str());
    return c.finish();
}
#else
int runAudioRouteSelfTest() { return 0; }
#endif

}  // namespace plat
}  // namespace nr
