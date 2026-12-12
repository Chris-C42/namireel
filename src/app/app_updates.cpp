// SPDX-License-Identifier: GPL-3.0-or-later
// Updates over Wi-Fi in the app (wave 8; update/updater.h has the whole story).
//
//   - At start, a Live run checks its lane in the background and reads the launcher's note.
//   - The start-up card offers a newer version only if the answer comes before the player has
//     pressed anything; after that nothing interrupts until the next start (the updates row in
//     the system sheet has it).
//   - Two seconds in, the app tells the launcher it came up (update/up), which ends a new
//     version's trial.
//   - When an install is in place (or going back is set up), the card says so, and a moment
//     later the app quits with upd::kRestartExitCode; the launcher does the rest.
#include <cstdio>

#include "app/app_core.h"
#include "core/version.h"
#include "update/scripted.h"

namespace nr {

namespace {

constexpr double kCameUpSeconds = 2.0;
constexpr double kRestartSeconds = 1.5;   // "restarting into ..." shows this long

}  // namespace

void AppCore::startUpdates() {
    switch (config_.updates) {
    case AppConfig::Updates::Off: return;
    case AppConfig::Updates::Scripted:
        updater_.reset(new upd::ScriptedUpdates(appVersion()));
        updatesLive_ = false;
        if (config_.scriptedOfferAtStart) updater_->check();
        break;
    case AppConfig::Updates::Live: {
        upd::UpdaterSettings u;
        u.appRoot = config_.appRoot;
        u.dataDir = config_.dataDir;
        u.baseUrl = config_.updateUrl;
        u.lane = config_.updateLane.empty() ? upd::AppFolder(config_.appRoot).laneFromFile() : config_.updateLane;
        u.running = appVersion();
        u.caFile = config_.caFile;
        updater_.reset(new upd::Updater(u, upd::makeSystemTools()));
        updatesLive_ = true;
        if (logTimes)
            std::printf("namireel: update: %s lane, %s\n", u.lane.c_str(),
                        updater_->shown() ? "checking at start" : "no update address: not checking");
        break;
    }
    }
    liveStart();
}

// A live run's start: the launcher's note, then the check.
void AppCore::liveStart() {
    if (!updatesLive_) return;
    // The launcher went back to the version before: say so once.
    const std::string note = updater_->takeNote();
    if (!note.empty()) {
        if (logTimes) std::printf("namireel: update: the launcher says: %s\n", note.c_str());
        if (note.size() > 5 && note.compare(note.size() - 5, 5, " auto") == 0) {
            startCard_.setNote(note);
            startCard_.open(UpdatesCard::Mode::Note, *studio_);
            startOfferDone_ = true;   // one card at a time; the offer waits for another start
        } else {
            studio_->say("now on " + updater_->status().running, 3.0);
        }
    }
    if (updater_->shown()) updater_->check();
}

void AppCore::setUpdateClientForTests(std::unique_ptr<upd::UpdateClient> client, bool live) {
    updater_ = std::move(client);
    updatesLive_ = live && bool(updater_);
    updateStatus_ = updater_ ? updater_->status() : upd::UpdateStatus();
    startOfferDone_ = false;
    cameUp_ = false;
    restartAt_ = -1.0;
    startCard_.close();
    liveStart();
}

const upd::UpdateStatus* AppCore::updateStatus() const {
    return updater_ && updater_->shown() ? &updateStatus_ : nullptr;
}

void AppCore::checkUpdates() {
    if (updater_) updater_->check();
}

void AppCore::installUpdate() {
    if (!updater_) return;
    if (logTimes) std::printf("namireel: update: the player asked to install %s\n", updateStatus_.offered.c_str());
    updater_->install();
}

void AppCore::cancelUpdate() {
    if (updater_) updater_->cancel();
}

void AppCore::goBackVersion() {
    if (!updater_) return;
    if (logTimes) std::printf("namireel: update: the player asked to go back to %s\n", updateStatus_.previous.c_str());
    updater_->goBack();
}

void AppCore::pollUpdates() {
    if (!updater_) return;
    Studio& s = *studio_;
    updater_->tick(s.dt);
    updateStatus_ = updater_->status();
    const upd::UpdateStatus& st = updateStatus_;
    const bool offerAtStart = updatesLive_ || config_.scriptedOfferAtStart;
    if (!offerAtStart) return;

    // The start-up offer: the first check's answer, if nothing has been played yet.
    if (!startOfferDone_) {
        if (sessionStarted_ || (st.checks > 0 && st.phase != upd::Phase::Offer)) {
            startOfferDone_ = true;
        } else if (st.phase == upd::Phase::Offer && !desk_->sheetOpen() && !startCard_.isOpen() && !welcome_.isOpen()) {
            // (The welcome comes first: the offer waits for it to be closed.)
            startOfferDone_ = true;
            startCard_.open(UpdatesCard::Mode::Offer, s);
            if (logTimes) std::printf("namireel: update: offering %s at start\n", st.offered.c_str());
        }
    }
    if (!updatesLive_) return;   // a scripted run neither comes up nor restarts
    if (!cameUp_ && s.time >= kCameUpSeconds) {
        cameUp_ = true;
        updater_->cameUp();
    }
    if (st.phase == upd::Phase::Ready) {
        if (restartAt_ < 0.0) restartAt_ = s.time + kRestartSeconds;
        if (s.time >= restartAt_ && !quit_) {
            if (logTimes)
                std::printf("namireel: update: quitting for the launcher to %s %s\n", st.goingBack ? "go back to" : "start",
                            st.offered.c_str());
            quit_ = true;
            exitCode_ = upd::kRestartExitCode;
        }
    }
}

namespace {

// The frame's edges, as the Desk takes them: the events in order, or the bits when there are none.
int frameEdges(const InputFrame& f, BtnEvent* out, int cap) {
    if (f.eventCount > 0) {
        const int n = f.eventCount < cap ? f.eventCount : cap;
        for (int i = 0; i < n; ++i) out[i] = f.events[i];
        return n;
    }
    int n = 0;
    for (int i = 0; i < int(Btn::Count) && n + 2 <= cap; ++i) {
        const Btn b = Btn(i);
        BtnEvent e;
        e.button = b;
        e.time = f.time;
        if (f.wasPressed(b)) {
            e.down = true;
            out[n++] = e;
        }
        if (f.wasReleased(b) && !f.isHeld(b)) {
            e.down = false;
            out[n++] = e;
        }
    }
    return n;
}

}  // namespace

// The start-up card has the buttons while it is open. True when it took the frame.
bool AppCore::startCardInput(const InputFrame& f) {
    if (!startCard_.isOpen()) return false;
    BtnEvent edges[InputFrame::kMaxEvents * 2];
    const int n = frameEdges(f, edges, InputFrame::kMaxEvents * 2);
    for (int i = 0; i < n && startCard_.isOpen(); ++i) {
        if (edges[i].down) swallowed_ |= bit(edges[i].button);
        startCard_.button(*studio_, edges[i].button, edges[i].down);
    }
    // Buttons let go while the card was up need no hiding from the Desk.
    swallowed_ &= f.held;
    return true;
}

// Buttons pressed on the start-up card stay away from the Desk until they are let go.
void AppCore::filterSwallowed(InputFrame& f) {
    if (swallowed_ == 0) return;
    int kept = 0;
    for (int i = 0; i < f.eventCount; ++i)
        if (!(swallowed_ & bit(f.events[i].button))) f.events[kept++] = f.events[i];
    f.eventCount = kept;
    f.pressed &= ~swallowed_;
    f.released &= ~swallowed_;
    f.held &= ~swallowed_;
    swallowed_ &= frame_.held;
}

}  // namespace nr
