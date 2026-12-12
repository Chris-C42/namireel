// SPDX-License-Identifier: GPL-3.0-or-later
// A made-up updater for scripted runs, so the updates row and its cards can be photographed
// and tested without a network or a launcher. It never reads or writes a file and never runs a
// program. It moves on with the frames, so a script gives the same pictures on every run:
//
//   check     0.5 s of "checking", then an offer of the running version plus 0.0.1, with three
//             lines that say it is made up
//   install   3 s of downloading, then verifying, unpacking, and testing, then Ready (the app
//             does not restart in a scripted run)
//   go back   to the running version's minor version minus one ("0.7.0" from 0.8.0), at once
#pragma once

#include "update/updater.h"

namespace nr {
namespace upd {

class ScriptedUpdates : public UpdateClient {
public:
    explicit ScriptedUpdates(const std::string& running);

    UpdateStatus status() const override { return st_; }
    void check() override;
    void install() override;
    void cancel() override;
    void goBack() override;
    void cameUp() override {}
    std::string takeNote() override { return std::string(); }
    void tick(double dt) override;
    bool shown() const override { return true; }

    static constexpr double kCheckSeconds = 0.5;
    static constexpr double kDownloadSeconds = 3.0;
    static constexpr double kStepSeconds = 0.5;

private:
    void phase(Phase p);
    UpdateStatus st_;
    double t_ = 0.0;   // time in the current phase
};

}  // namespace upd
}  // namespace nr
