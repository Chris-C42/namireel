// SPDX-License-Identifier: GPL-3.0-or-later
// What the updater is doing, as the screen shows it (update/updater.h does the work). Plain
// data: the UI reads it through StudioHost::updateStatus().
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace nr {
namespace upd {

// The app's exit status that asks the launcher to act on update/pending and start it again.
constexpr int kRestartExitCode = 75;

enum class Phase : uint8_t {
    Off,          // no updates in this run
    Idle,         // not checked yet
    Checking,
    UpToDate,     // the lane has nothing newer for this version
    NoAnswer,     // no network, or the lane file could not be used
    Offer,        // a newer version is out: UpdateStatus::offered
    Downloading,
    Verifying,
    Unpacking,
    Testing,
    Ready,        // installed beside the running version (or going back is set up): restart
    Failed,       // installing failed; nothing was changed
};
const char* phaseName(Phase p);
// Installing, from the download to Ready: the card stays up and shows how far it has got.
bool installing(Phase p);

struct UpdateStatus {
    Phase phase = Phase::Off;
    std::string running;            // this version
    std::string lane;               // "stable" or "test"
    std::string offered;            // the newer version (Offer and the phases after it), or
                                    // the one being gone back to
    std::vector<std::string> notes; // its three lines
    int64_t got = 0, total = 0;     // the download, in bytes
    std::string detail;             // why: NoAnswer, UpToDate, Failed; "stopped" after a cancel
    std::string previous;           // the version kept to go back to ("" when there is none)
    bool goingBack = false;         // Ready because going back was asked for
    int checks = 0;                 // checks finished this run
    uint32_t serial = 0;            // changes whenever anything here does
};

}  // namespace upd
}  // namespace nr
