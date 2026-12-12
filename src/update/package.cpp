// SPDX-License-Identifier: GPL-3.0-or-later
#include "update/package.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <map>

#include <sys/stat.h>
#include <sys/types.h>

#include "model/fs.h"
#include "update/sha256.h"

namespace nr {
namespace upd {

namespace {

bool safeRelative(const std::string& p) {
    if (p.empty() || p[0] == '/' || p.find('\\') != std::string::npos) return false;
    size_t at = 0;
    while (at <= p.size()) {
        size_t slash = p.find('/', at);
        if (slash == std::string::npos) slash = p.size();
        const std::string part = p.substr(at, slash - at);
        if (part == ".." || (part.empty() && slash != p.size())) return false;
        at = slash + 1;
    }
    return true;
}

enum class Kind { Missing, File, Dir, Other };

Kind kindOf(const std::string& path) {
#ifdef _WIN32
    if (fs::isDir(path)) return Kind::Dir;
    if (fs::isFile(path)) return Kind::File;
    return Kind::Missing;
#else
    struct stat st;
    if (lstat(path.c_str(), &st) != 0) return Kind::Missing;
    if (S_ISREG(st.st_mode)) return Kind::File;
    if (S_ISDIR(st.st_mode)) return Kind::Dir;
    return Kind::Other;
#endif
}

// Every entry under `dir`, relative to `base`, files and others apart.
bool walk(const std::string& base, const std::string& rel, std::vector<std::string>& files,
          std::vector<std::string>& others) {
    std::vector<std::string> names;
    const std::string dir = rel.empty() ? base : fs::join(base, rel);
    if (!fs::listDir(dir, &names)) return false;
    for (const std::string& n : names) {
        const std::string r = rel.empty() ? n : rel + "/" + n;
        switch (kindOf(fs::join(base, r))) {
        case Kind::File: files.push_back(r); break;
        case Kind::Dir:
            if (!walk(base, r, files, others)) return false;
            break;
        default: others.push_back(r); break;
        }
    }
    return true;
}

}  // namespace

bool checkArchiveNames(const std::vector<std::string>& names, const std::vector<char>& types,
                       const std::string& version, std::string& why) {
    if (names.empty()) {
        why = "the download holds nothing";
        return false;
    }
    if (!types.empty() && types.size() != names.size()) {
        why = "the download's listing does not add up";
        return false;
    }
    const std::string slot = "NamiReel/v" + version;
    bool haveSlot = false;
    for (size_t i = 0; i < names.size(); ++i) {
        std::string n = names[i];
        if (n.compare(0, 2, "./") == 0) n = n.substr(2);
        while (n.size() > 1 && n.back() == '/') n.pop_back();
        if (!safeRelative(n) || (n != "NamiReel" && n.compare(0, 9, "NamiReel/") != 0)) {
            why = "the download holds a path outside NamiReel/: " + names[i];
            return false;
        }
        if (!types.empty() && types[i] != '-' && types[i] != 'd') {
            why = "the download holds something that is neither a file nor a folder: " + names[i];
            return false;
        }
        if (n == slot || n.compare(0, slot.size() + 1, slot + "/") == 0) haveSlot = true;
    }
    if (!haveSlot) {
        why = "the download does not hold " + slot + "/";
        return false;
    }
    return true;
}

bool verifyManifest(const std::string& slotDir, std::string& why, const std::atomic<bool>* cancel) {
    std::string text;
    if (!fs::readFile(fs::join(slotDir, "MANIFEST"), &text)) {
        why = "the new version has no MANIFEST";
        return false;
    }
    std::map<std::string, std::string> listed;
    size_t at = 0;
    while (at < text.size()) {
        size_t nl = text.find('\n', at);
        if (nl == std::string::npos) nl = text.size();
        std::string line = text.substr(at, nl - at);
        at = nl + 1;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;
        // "<64 hex>  <path>" (or " *<path>", sha256sum's binary mark).
        if (line.size() < 67 || line[64] != ' ' || (line[65] != ' ' && line[65] != '*')) {
            why = "the new version's MANIFEST has a line that is not \"<sha256>  <path>\"";
            return false;
        }
        std::string hash = line.substr(0, 64);
        std::transform(hash.begin(), hash.end(), hash.begin(), [](char c) { return char(std::tolower((unsigned char)c)); });
        std::string path = line.substr(66);
        if (path.compare(0, 2, "./") == 0) path = path.substr(2);
        if (!safeRelative(path) || path == "MANIFEST") {
            why = "the new version's MANIFEST names a path it may not: " + path;
            return false;
        }
        listed[path] = hash;
    }
    if (!listed.count("run.sh") || !listed.count("namireel")) {
        why = "the new version's MANIFEST does not list run.sh and namireel";
        return false;
    }
    std::vector<std::string> files, others;
    if (!walk(slotDir, std::string(), files, others)) {
        why = "the new version's folder cannot be read";
        return false;
    }
    if (!others.empty()) {
        why = "the new version holds something that is not a file: " + others[0];
        return false;
    }
    size_t checked = 0;
    for (const std::string& f : files) {
        if (f == "MANIFEST") continue;
        const std::map<std::string, std::string>::const_iterator it = listed.find(f);
        if (it == listed.end()) {
            why = "the new version holds a file its MANIFEST does not list: " + f;
            return false;
        }
        const std::string got = sha256File(fs::join(slotDir, f), nullptr, cancel);
        if (cancel && cancel->load()) {
            why = "cancelled";
            return false;
        }
        if (got != it->second) {
            why = "a file of the new version is not what its MANIFEST says: " + f;
            return false;
        }
        ++checked;
    }
    if (checked != listed.size()) {
        why = "the new version is missing files its MANIFEST lists";
        return false;
    }
    return true;
}

bool removeTree(const std::string& path) {
    switch (kindOf(path)) {
    case Kind::Missing: return true;
    case Kind::Dir: {
        std::vector<std::string> names;
        if (!fs::listDir(path, &names)) return false;
        bool ok = true;
        for (const std::string& n : names) ok = removeTree(fs::join(path, n)) && ok;
        return fs::removeDir(path) && ok;
    }
    default: return std::remove(path.c_str()) == 0 || kindOf(path) == Kind::Missing;
    }
}

}  // namespace upd
}  // namespace nr
