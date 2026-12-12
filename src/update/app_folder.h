// SPDX-License-Identifier: GPL-3.0-or-later
// The app's folder on the SD card, as the launcher keeps it (packaging/launch.sh):
//
//   <root>/launch.sh        the launcher; never replaced by an update
//   <root>/config.json, icon.png, README.txt, args-example.txt
//   <root>/args.txt         the player's options (never touched by an update)
//   <root>/lane.txt         "test" puts this Brick on the test lane (never touched)
//   <root>/v<version>/      one version, whole: namireel, run.sh, assets/, licenses/,
//                           cacert.pem, build.txt, MANIFEST
//   <root>/update/current   the version that runs
//   <root>/update/previous  the one kept to go back to
//   <root>/update/pending   "install <version>" or "back": what the app asks of the launcher
//                           at the next start (the app quits to let it happen)
//   <root>/update/trial     "<version> <starts>": a new version not yet seen to come up
//   <root>/update/up        "<version>": written by the app once it has come up
//   <root>/update/skip      versions gone back from, one a line: never offered by themselves
//   <root>/update/note      "back <from> <to> auto|hand": the launcher went back; the app says
//                           so once and removes it
//   <root>/update/journal   the launcher's own record of a change it is making
//
// The launcher owns current, previous, trial, skip, note, and journal; the app writes pending
// and up, and removes note. Every file is written whole to "<name>.tmp" and renamed over.
#pragma once

#include <string>
#include <vector>

namespace nr {
namespace upd {

class AppFolder {
public:
    AppFolder() {}
    explicit AppFolder(const std::string& root) : root_(root) {}

    const std::string& root() const { return root_; }
    bool valid() const { return !root_.empty(); }
    std::string slotDir(const std::string& version) const;
    std::string stateFile(const char* name) const;

    // A version folder that has what the launcher needs to run it (run.sh, namireel, MANIFEST).
    bool slotComplete(const std::string& version) const;

    // The state files' first lines, or "" when missing or not what they should hold.
    std::string current() const;
    std::string previous() const;
    std::vector<std::string> skipped() const;
    std::string pending() const;
    // "test" when lane.txt says so, "stable" otherwise.
    std::string laneFromFile() const;

    bool writePending(const std::string& line);
    bool writeUp(const std::string& version);
    // The launcher's note, which is then removed; "" when there is none.
    std::string takeNote();

private:
    std::string root_;
};

// The first line of a file with its ends trimmed; "" when it cannot be read.
std::string readFirstLine(const std::string& path);

}  // namespace upd
}  // namespace nr
