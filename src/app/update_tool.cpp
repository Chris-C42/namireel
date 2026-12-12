// SPDX-License-Identifier: GPL-3.0-or-later
#include "app/update_tool.h"

#include <cstdio>

#include "core/version.h"
#include "model/fs.h"
#include "update/updater.h"

namespace nr {

namespace {

const char* const kUsage =
    "namireel --update-tool COMMAND [options]\n"
    "\n"
    "  check     fetch the lane file and say what it offers\n"
    "  install   check, then download, verify, unpack, and test the newer version, and put it beside\n"
    "            the running one with update/pending; the launcher takes it up at its next start\n"
    "  back      ask the launcher to go back to the previous version at its next start\n"
    "  status    the app folder's update state\n"
    "\n"
    "  --app-root DIR    the app folder (NamiReel/, with launch.sh and update/)\n"
    "  --data DIR        the data folder (downloads go to DIR/update)\n"
    "  --update-url URL  where the lane files are (default: this build's)\n"
    "  --lane L          stable or test (default: lane.txt in the app folder, else stable)\n"
    "  --as-version V    the version taken to be running (default: update/current)\n"
    "  --ca-file FILE    the CA bundle for curl (default: cacert.pem in the running version's folder)\n"
    "  --allow-file      accept file:// addresses as well as https:// (tests only)\n"
    "\n"
    "Exit status: 0 done (check: an offer), 3 nothing newer, 4 no answer, 1 failed, 2 bad command line.\n";

void printStatus(const upd::UpdateStatus& s) {
    std::printf("phase: %s\n", upd::phaseName(s.phase));
    std::printf("running: %s\nlane: %s\n", s.running.c_str(), s.lane.c_str());
    if (!s.offered.empty()) std::printf("offered: %s\n", s.offered.c_str());
    for (const std::string& n : s.notes) std::printf("note: %s\n", n.c_str());
    if (!s.detail.empty()) std::printf("detail: %s\n", s.detail.c_str());
    std::printf("previous: %s\n", s.previous.empty() ? "(none)" : s.previous.c_str());
}

}  // namespace

int runUpdateTool(const AppConfig& config, const std::vector<std::string>& args) {
    if (args.empty() || args[0] == "--help" || args[0] == "-h") {
        std::fputs(kUsage, args.empty() ? stderr : stdout);
        return args.empty() ? 2 : 0;
    }
    const std::string cmd = args[0];
    upd::UpdaterSettings s;
    s.dataDir = config.dataDir;
    s.baseUrl = config.updateUrl.empty() ? builtUpdateUrl() : config.updateUrl;
    std::string asVersion, lane;
    for (size_t i = 1; i < args.size(); ++i) {
        const std::string& a = args[i];
        const bool hasValue = i + 1 < args.size();
        if (a == "--allow-file") {
            s.allowFileUrls = true;
        } else if (a == "--app-root" && hasValue) {
            s.appRoot = args[++i];
        } else if (a == "--data" && hasValue) {
            s.dataDir = args[++i];
        } else if (a == "--update-url" && hasValue) {
            s.baseUrl = args[++i];
        } else if (a == "--lane" && hasValue) {
            lane = args[++i];
        } else if (a == "--as-version" && hasValue) {
            asVersion = args[++i];
        } else if (a == "--ca-file" && hasValue) {
            s.caFile = args[++i];
        } else {
            std::fprintf(stderr, "namireel --update-tool: unknown or incomplete option %s\n\n%s", a.c_str(), kUsage);
            return 2;
        }
    }
    if (s.appRoot.empty()) {
        std::fprintf(stderr, "namireel --update-tool: --app-root is needed\n");
        return 2;
    }
    if (lane != "" && lane != "stable" && lane != "test") {
        std::fprintf(stderr, "namireel --update-tool: --lane is stable or test\n");
        return 2;
    }
    upd::AppFolder folder(s.appRoot);
    s.lane = lane.empty() ? folder.laneFromFile() : lane;
    s.running = !asVersion.empty() ? asVersion : (!folder.current().empty() ? folder.current() : appVersion());
    if (s.caFile.empty()) s.caFile = fs::join(folder.slotDir(s.running), "cacert.pem");

    upd::Updater u(s, upd::makeSystemTools());
    u.setInline(true);

    if (cmd == "status") {
        printStatus(u.status());
        std::printf("current: %s\n", folder.current().c_str());
        std::printf("pending: %s\n", folder.pending().c_str());
        return 0;
    }
    if (cmd == "back") {
        u.goBack();
        printStatus(u.status());
        return u.status().phase == upd::Phase::Ready ? 0 : 1;
    }
    if (cmd != "check" && cmd != "install") {
        std::fprintf(stderr, "namireel --update-tool: unknown command %s\n\n%s", cmd.c_str(), kUsage);
        return 2;
    }
    if (!u.shown()) {
        std::fprintf(stderr, "namireel --update-tool: no usable update address (%s)\n", s.baseUrl.c_str());
        return 2;
    }
    if (s.dataDir.empty()) {
        std::fprintf(stderr, "namireel --update-tool: --data is needed\n");
        return 2;
    }
    std::printf("checking %s as %s\n", u.laneUrl().c_str(), s.running.c_str());
    u.check();
    upd::UpdateStatus st = u.status();
    if (cmd == "install" && st.phase == upd::Phase::Offer) {
        u.install();
        st = u.status();
    }
    printStatus(st);
    switch (st.phase) {
    case upd::Phase::Offer:
    case upd::Phase::Ready: return 0;
    case upd::Phase::UpToDate: return 3;
    case upd::Phase::NoAnswer: return 4;
    default: return 1;
    }
}

}  // namespace nr
