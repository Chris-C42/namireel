// SPDX-License-Identifier: GPL-3.0-or-later
// Help for a newcomer in the app (wave 9; the cards and the tips' rules are in ui/help/).
//
//   - Each start is a session, counted in state.json. The first-day tips are offered during the
//     first kTipSessions of them (ui/rooms/prefs.h), unless the player turned them off or on.
//   - A data folder with no state.json is a first start: the welcome is pending until A closes
//     it, which state.json remembers, so a start cut short shows it again. It greets by name when
//     welcome.txt is there; that file is read here once, at start, and never written.
//   - The welcome comes before the updates' start-up card: the offer waits for it.
//   - The tips: once a frame, after everything else has had its say about the frame.
#include <cstdio>

#include "app/app_core.h"
#include "ui/rooms/chord_surface.h"
#include "ui/rooms/key_surface.h"

namespace nr {

void AppCore::startHelp(bool firstStart) {
    if (firstStart) state_.welcomePending = config_.welcome;
    state_.sessions = (state_.sessions > 0 ? state_.sessions : 0) + 1;
    studio_->sessions = state_.sessions;
    tips_.setSeen(state_.tipsSeen);
    welcomeText_ = readWelcomeFile(config_.dataDir);
    if (logTimes && welcomeText_.fromFile)
        std::printf("namireel: help: welcome.txt is here (%s)\n", welcomeText_.name.empty() ? "no name" : "a name and a note");
}

void AppCore::showWelcome(const WelcomeText& text) {
    welcomeText_ = text;
    welcome_.open(welcomeText_);
}

// The welcome has the buttons while it is up. True when it took the frame.
bool AppCore::welcomeInput(const InputFrame& f) {
    if (!welcome_.isOpen()) return false;
    for (int i = 0; i < f.eventCount; ++i) {
        const BtnEvent& e = f.events[i];
        if (e.down) swallowed_ |= bit(e.button);
        if (welcome_.button(e.button, e.down) == WelcomeCard::Did::Close) break;
    }
    if (f.eventCount == 0) {
        // Frames made by hand without events: the presses, from the bits.
        for (int b = 0; b < int(Btn::Count) && welcome_.isOpen(); ++b) {
            if (!f.wasPressed(Btn(b))) continue;
            swallowed_ |= bit(Btn(b));
            welcome_.button(Btn(b), true);
        }
    }
    if (!welcome_.isOpen()) {
        // Shown: not again. (A start cut short before this shows it once more.)
        state_.welcomePending = false;
        prefsChanged();
    }
    // Buttons let go while it was up need no hiding from the Desk.
    swallowed_ &= f.held;
    return true;
}

void AppCore::pollTips(bool input) {
    Studio& s = *studio_;
    TipMoment m;
    m.now = s.time;
    m.active = config_.tips && tipsActive(s.prefs, s.sessions);
    m.input = input;
    const bool message = !s.flash.empty() && s.time < s.flashUntil;
    m.quiet = !welcome_.isOpen() && !startCard_.isOpen() && !desk_->sheetOpen() && !desk_->compassOpen() &&
              !recorder_.on() && !takeRec_.on() && !s.rec.on && !s.rec.counting && micState_ == 0 && !newSample_ &&
              !message && s.busy.empty() && s.time >= s.overloadUntil;
    m.room = desk_->room();
    m.play = s.in.play;
    m.drums = KeySurface::pads(s);
    m.chords = !m.drums && ChordSurface::on(s);
    tips_.update(m);
    const Tip* t = tips_.showing();
    s.tip = t ? t->text : "";
    s.tipAlpha = t ? tips_.alpha(s.time) : 0.f;
    if (tips_.takeSeenChanged()) {
        // Seen: the next sessions offer the others first.
        state_.tipsSeen = tips_.seenText();
        prefsChanged();
        if (logTimes) std::printf("namireel: help: tip \"%s\"\n", t ? t->id : "?");
    }
}

}  // namespace nr
