// SPDX-License-Identifier: GPL-3.0-or-later
#include "update/scripted.h"

#include "update/versions.h"

namespace nr {
namespace upd {

namespace {

std::string text(const Version& v, int count) {
    std::string s;
    for (int i = 0; i < count; ++i) {
        if (i) s += '.';
        s += std::to_string(v.parts[i]);
    }
    return s;
}

}  // namespace

ScriptedUpdates::ScriptedUpdates(const std::string& running) {
    st_.running = running;
    st_.lane = "stable";
    st_.phase = Phase::Idle;
    Version v;
    if (parseVersion(running, v)) {
        Version prev = v;
        if (prev.parts[1] > 0) {
            prev.parts[1] -= 1;
            prev.parts[2] = prev.parts[3] = 0;
            st_.previous = text(prev, 3);
        }
    }
}

void ScriptedUpdates::phase(Phase p) {
    st_.phase = p;
    t_ = 0.0;
    ++st_.serial;
}

void ScriptedUpdates::check() {
    if (st_.phase == Phase::Checking || installing(st_.phase)) return;
    st_.detail.clear();
    phase(Phase::Checking);
}

void ScriptedUpdates::install() {
    if (st_.phase != Phase::Offer && st_.phase != Phase::Failed) return;
    st_.got = 0;
    st_.detail.clear();
    phase(Phase::Downloading);
}

void ScriptedUpdates::cancel() {
    if (st_.phase != Phase::Downloading) return;
    st_.detail = "stopped";
    phase(Phase::Offer);
}

void ScriptedUpdates::goBack() {
    if (st_.previous.empty() || installing(st_.phase)) return;
    st_.goingBack = true;
    st_.offered = st_.previous;
    phase(Phase::Ready);
}

void ScriptedUpdates::tick(double dt) {
    t_ += dt;
    switch (st_.phase) {
    case Phase::Checking:
        if (t_ >= kCheckSeconds) {
            Version v;
            if (parseVersion(st_.running, v)) {
                v.parts[2] += 1;
                st_.offered = text(v, 3);
            } else {
                st_.offered = "0.0.1";
            }
            st_.notes = {"a made-up update for a scripted run:", "nothing is downloaded,", "and nothing changes"};
            st_.total = 9 << 20;
            st_.got = 0;
            ++st_.checks;
            phase(Phase::Offer);
        }
        break;
    case Phase::Downloading: {
        const double share = t_ / kDownloadSeconds;
        st_.got = share >= 1.0 ? st_.total : int64_t(double(st_.total) * share);
        ++st_.serial;
        if (share >= 1.0) phase(Phase::Verifying);
        break;
    }
    case Phase::Verifying:
        if (t_ >= kStepSeconds) phase(Phase::Unpacking);
        break;
    case Phase::Unpacking:
        if (t_ >= kStepSeconds) phase(Phase::Testing);
        break;
    case Phase::Testing:
        if (t_ >= kStepSeconds) {
            st_.goingBack = false;
            phase(Phase::Ready);
        }
        break;
    default: break;
    }
}

}  // namespace upd
}  // namespace nr
