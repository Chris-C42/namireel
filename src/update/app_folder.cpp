// SPDX-License-Identifier: GPL-3.0-or-later
#include "update/app_folder.h"

#include <cstdio>

#include "model/fs.h"
#include "update/versions.h"

namespace nr {
namespace upd {

namespace {

bool nonEmptyFile(const std::string& path) {
    std::FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    const int c = std::fgetc(f);
    std::fclose(f);
    return c != EOF;
}

std::string trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) ++a;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) --b;
    return s.substr(a, b - a);
}

std::string versionIn(const std::string& path) {
    const std::string v = readFirstLine(path);
    return isVersion(v) ? v : std::string();
}

}  // namespace

std::string readFirstLine(const std::string& path) {
    std::string text;
    if (!fs::readFile(path, &text)) return std::string();
    const size_t nl = text.find('\n');
    return trim(nl == std::string::npos ? text : text.substr(0, nl));
}

std::string AppFolder::slotDir(const std::string& version) const { return fs::join(root_, "v" + version); }

std::string AppFolder::stateFile(const char* name) const { return fs::join(fs::join(root_, "update"), name); }

bool AppFolder::slotComplete(const std::string& version) const {
    if (!valid() || !isVersion(version)) return false;
    const std::string d = slotDir(version);
    return nonEmptyFile(fs::join(d, "run.sh")) && nonEmptyFile(fs::join(d, "namireel")) &&
           nonEmptyFile(fs::join(d, "MANIFEST"));
}

std::string AppFolder::current() const { return valid() ? versionIn(stateFile("current")) : std::string(); }
std::string AppFolder::previous() const { return valid() ? versionIn(stateFile("previous")) : std::string(); }

std::vector<std::string> AppFolder::skipped() const {
    std::vector<std::string> out;
    if (!valid()) return out;
    std::string text;
    if (!fs::readFile(stateFile("skip"), &text)) return out;
    size_t at = 0;
    while (at < text.size()) {
        size_t nl = text.find('\n', at);
        if (nl == std::string::npos) nl = text.size();
        const std::string line = trim(text.substr(at, nl - at));
        if (isVersion(line)) out.push_back(line);
        at = nl + 1;
    }
    return out;
}

std::string AppFolder::pending() const { return valid() ? readFirstLine(stateFile("pending")) : std::string(); }

std::string AppFolder::laneFromFile() const {
    if (!valid()) return "stable";
    const std::string line = readFirstLine(fs::join(root_, "lane.txt"));
    return line.compare(0, 4, "test") == 0 ? "test" : "stable";
}

bool AppFolder::writePending(const std::string& line) {
    if (!valid() || !fs::makeDirs(fs::join(root_, "update"))) return false;
    return fs::writeFile(stateFile("pending"), line + "\n");
}

bool AppFolder::writeUp(const std::string& version) {
    if (!valid() || !fs::makeDirs(fs::join(root_, "update"))) return false;
    return fs::writeFile(stateFile("up"), version + "\n");
}

std::string AppFolder::takeNote() {
    if (!valid()) return std::string();
    const std::string path = stateFile("note");
    const std::string note = readFirstLine(path);
    if (fs::exists(path)) fs::removeFile(path);
    return note;
}

}  // namespace upd
}  // namespace nr
