// SPDX-License-Identifier: GPL-3.0-or-later
// First-day tips (wave 9): the rules alone (ui/help/tips.h). Their place in the app, and the
// system sheet's switch, are in tests/app/test_help.cpp.
#include <cmath>
#include <cstring>
#include <set>
#include <string>

#include "doctest.h"
#include "ui/help/tips.h"

using namespace nr;

namespace {

// A frame of a still session, in SOUND at EDIT on a synth track.
TipMoment quiet(double now) {
    TipMoment m;
    m.now = now;
    m.active = true;
    m.quiet = true;
    m.room = RoomId::Sound;
    return m;
}

// Runs frames of 1/60 s from `from` to `to`; returns the time a tip first showed, or -1.
double run(TipGiver& g, double from, double to, TipMoment m) {
    double first = -1.0;
    for (double t = from; t < to; t += 1.0 / 60.0) {
        m.now = t;
        g.update(m);
        if (g.showing() && first < 0.0) first = t;
    }
    return first;
}

int indexOf(const Tip* t) { return t ? int(t - kTips) : -1; }

}  // namespace

TEST_CASE("tips: about twenty, each one line the strip can hold, each with its own id") {
    CHECK(kTipCount >= 18);
    CHECK(kTipCount <= 30);
    std::set<std::string> ids;
    for (int i = 0; i < kTipCount; ++i) {
        const Tip& t = kTips[i];
        CAPTURE(t.id);
        CHECK(ids.insert(t.id).second);
        CHECK(std::strchr(t.id, ',') == nullptr);   // state.json joins them with commas
        CHECK(std::strlen(t.text) >= 20);
        CHECK(std::strlen(t.text) <= 50);           // the strip holds about fifty at its size
        CHECK(std::strchr(t.text, '\n') == nullptr);
        const std::string room = t.room, slider = t.slider;
        CHECK((room == "any" || room == "not-notes" || room == "sound" || room == "tape" || room == "mix" || room == "notes"));
        CHECK((slider == "any" || slider == "edit" || slider == "play"));
        CHECK((t.track >= 0 && t.track <= 3));
    }
    // Every room and slider position has at least one tip of its own or a general one.
    const RoomId rooms[4] = {RoomId::Sound, RoomId::Tape, RoomId::Mix, RoomId::Notes};
    for (RoomId r : rooms) {
        for (int play = 0; play < 2; ++play) {
            int own = 0;
            for (int i = 0; i < kTipCount; ++i)
                if (TipGiver::fits(kTips[i], r, play != 0, false, false) && std::strcmp(kTips[i].room, "any") != 0) ++own;
            CAPTURE(roomName(r));
            CAPTURE(play);
            CHECK(own >= 1);
        }
    }
}

TEST_CASE("tips: a tip comes at a quiet moment: nothing pressed for five seconds") {
    TipGiver g;
    TipMoment m = quiet(0.0);
    const double first = run(g, 0.0, 6.0, m);
    REQUIRE(first >= 0.0);
    CHECK(first == doctest::Approx(TipGiver::kQuietSeconds).epsilon(0.01));
    CHECK(std::string(g.showing()->id) == "rooms");   // the first: the way round the rooms
    CHECK(g.alpha(first + 1.0) == 1.f);
}

TEST_CASE("tips: not while anything is pressed, recording, a message shows, or something is open") {
    TipGiver g;
    TipMoment m = quiet(0.0);
    // Pressing every second: never five quiet seconds.
    for (double t = 0.0; t < 30.0; t += 1.0 / 60.0) {
        m.now = t;
        m.input = std::fmod(t, 1.0) < 1.0 / 60.0;
        g.update(m);
        CHECK(g.showing() == nullptr);
    }
    // Quiet for long, but not a quiet moment (recording, a message, the sheet open).
    TipGiver h;
    TipMoment busy = quiet(0.0);
    busy.quiet = false;
    CHECK(run(h, 0.0, 30.0, busy) < 0.0);
    // Tips off.
    TipGiver off;
    TipMoment inactive = quiet(0.0);
    inactive.active = false;
    CHECK(run(off, 0.0, 30.0, inactive) < 0.0);
}

TEST_CASE("tips: a press, a message, or ten seconds end a tip, and the next waits") {
    TipGiver g;
    TipMoment m = quiet(0.0);
    const double first = run(g, 0.0, 6.0, m);
    REQUIRE(first >= 0.0);
    REQUIRE(g.showing());
    // A press: gone at once.
    m.now = 6.5;
    m.input = true;
    g.update(m);
    CHECK(g.showing() == nullptr);
    m.input = false;
    // Not again for a while, however quiet.
    CHECK(run(g, 6.6, 6.5 + TipGiver::kGapSeconds - 0.1, m) < 0.0);
    const double second = run(g, 6.5 + TipGiver::kGapSeconds - 0.1, 6.5 + TipGiver::kGapSeconds + 2.0, m);
    REQUIRE(second >= 0.0);
    CHECK(std::string(g.showing()->id) != "rooms");   // never twice in a session
    // A message wants the strip: the tip goes.
    TipMoment msg = m;
    msg.now = second + 1.0;
    msg.quiet = false;
    g.update(msg);
    CHECK(g.showing() == nullptr);
    // Left alone, a tip stays ten seconds at most, fading at the end.
    TipGiver h;
    const double t0 = run(h, 0.0, 6.0, quiet(0.0));
    REQUIRE(t0 >= 0.0);
    CHECK(h.alpha(t0 + TipGiver::kShowSeconds - 0.1) < 1.f);
    run(h, 6.0, t0 + TipGiver::kShowSeconds + 0.05, quiet(0.0));
    CHECK(h.showing() == nullptr);
}

TEST_CASE("tips: once a session, those never seen first; when every one has been shown, no more") {
    TipGiver g;
    TipMoment m = quiet(0.0);
    std::set<int> shown;
    bool was = false;
    // An hour of a still session, frame by frame: each tip that starts is a new one.
    for (double t = 0.0; t < 3600.0; t += 1.0 / 60.0) {
        m.now = t;
        g.update(m);
        const bool is = g.showing() != nullptr;
        if (is && !was) CHECK(shown.insert(indexOf(g.showing())).second);   // never the same one twice
        was = is;
    }
    // Every tip for SOUND at EDIT on a synth track came, once.
    int fitting = 0;
    for (int i = 0; i < kTipCount; ++i) fitting += TipGiver::fits(kTips[i], RoomId::Sound, false, false, false) ? 1 : 0;
    CHECK(int(shown.size()) == fitting);
    for (int i : shown) CHECK(g.seen(i));

    // The next session remembers what was seen: the room's other tips come first.
    TipGiver next;
    next.setSeen(g.seenText());
    TipMoment tape = quiet(0.0);
    tape.room = RoomId::Tape;
    REQUIRE(run(next, 0.0, 6.0, tape) >= 0.0);
    CHECK(std::strcmp(next.showing()->room, "tape") == 0);   // "rooms" was seen in SOUND already
    // And a session where all have been seen still offers them, once each.
    TipGiver again;
    again.setSeen(g.seenText());
    REQUIRE(run(again, 0.0, 6.0, m) >= 0.0);
    CHECK(again.seen(indexOf(again.showing())));
}

TEST_CASE("tips: what was seen goes to state.json and back") {
    TipGiver g;
    run(g, 0.0, 6.0, quiet(0.0));
    REQUIRE(g.showing());
    CHECK(g.takeSeenChanged());
    CHECK_FALSE(g.takeSeenChanged());   // once
    const std::string seen = g.seenText();
    CHECK(seen == "rooms");
    TipGiver h;
    h.setSeen("tape-loop,rooms,no-such-tip,,");
    CHECK(h.seenText() == "rooms,tape-loop");   // in the list's order; unknown ids are let go
}

TEST_CASE("tips: they belong to the room, the slider, and the track") {
    TipGiver g;
    TipMoment m = quiet(0.0);
    m.room = RoomId::Mix;
    m.play = false;
    g.setSeen("rooms,sheet");
    REQUIRE(run(g, 0.0, 6.0, m) >= 0.0);
    CHECK(std::strcmp(g.showing()->room, "mix") == 0);
    // PLAY on a drum track: the banks, not the octave or the chords.
    for (int i = 0; i < kTipCount; ++i) {
        const Tip& t = kTips[i];
        CAPTURE(t.id);
        if (std::strcmp(t.id, "play-banks") == 0) {
            CHECK(TipGiver::fits(t, RoomId::Sound, true, true, false));
            CHECK_FALSE(TipGiver::fits(t, RoomId::Sound, true, false, false));
        }
        if (std::strcmp(t.id, "play-octave") == 0) {
            CHECK(TipGiver::fits(t, RoomId::Tape, true, false, false));
            CHECK_FALSE(TipGiver::fits(t, RoomId::Tape, true, false, true));   // on chords L1 / R1 add notes
            CHECK_FALSE(TipGiver::fits(t, RoomId::Tape, true, true, false));
            CHECK_FALSE(TipGiver::fits(t, RoomId::Notes, true, false, false));
        }
        if (std::strcmp(t.slider, "edit") == 0) CHECK_FALSE(TipGiver::fits(t, RoomId::Sound, true, false, false));
    }
}

TEST_CASE("tips: they stop by themselves after the first sessions, and the switch is the player's") {
    Prefs p;
    CHECK(p.tips == TipsMode::Auto);
    for (int s = 1; s <= kTipSessions; ++s) CHECK(tipsActive(p, s));
    CHECK_FALSE(tipsActive(p, kTipSessions + 1));
    p.tips = TipsMode::Off;
    CHECK_FALSE(tipsActive(p, 1));
    p.tips = TipsMode::On;
    CHECK(tipsActive(p, 1));
    CHECK(tipsActive(p, 1000));   // turned back on, they stay on
}
