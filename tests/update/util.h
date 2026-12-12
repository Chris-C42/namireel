// SPDX-License-Identifier: GPL-3.0-or-later
// Shared by the update tests: a temporary folder, and tools that stand in for curl, tar, and a
// new version's program.
#pragma once

#include <cstdlib>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include <unistd.h>

#include "doctest.h"
#include "model/fs.h"
#include "update/lane.h"
#include "update/package.h"
#include "update/sha256.h"
#include "update/tools.h"

namespace nrtest {

using namespace nr;
using namespace nr::upd;

struct TempDir {
    std::string path;
    TempDir() {
        char tmpl[] = "/tmp/nr-update-test-XXXXXX";
        const char* p = mkdtemp(tmpl);
        path = p ? p : "";
    }
    ~TempDir() {
        if (!path.empty()) removeTree(path);
    }
    std::string operator/(const std::string& name) const { return fs::join(path, name); }
};

inline std::string readAll(const std::string& path) {
    std::string s;
    fs::readFile(path, &s);
    return s;
}

inline void writeAll(const std::string& path, const std::string& text) {
    std::FILE* f = std::fopen(path.c_str(), "wb");
    REQUIRE(f);
    if (!text.empty()) std::fwrite(text.data(), 1, text.size(), f);
    std::fclose(f);
}

// The files of one version, as a release would hold them under NamiReel/v<version>/.
inline std::map<std::string, std::string> slotFiles(const std::string& version) {
    std::map<std::string, std::string> f;
    f["namireel"] = "program " + version;
    f["run.sh"] = "#!/bin/sh\necho run\n";
    f["assets/fonts/a.ttf"] = "font";
    f["cacert.pem"] = "certs";
    return f;
}

inline std::string manifestFor(const std::map<std::string, std::string>& files) {
    std::string m;
    for (const auto& kv : files) m += sha256Hex(kv.second) + "  " + kv.first + "\n";
    return m;
}

inline void writeSlot(const std::string& dir, const std::map<std::string, std::string>& files, bool manifest = true) {
    REQUIRE(fs::makeDirs(dir));
    for (const auto& kv : files) {
        const std::string p = fs::join(dir, kv.first);
        const size_t slash = p.rfind('/');
        REQUIRE(fs::makeDirs(p.substr(0, slash)));
        writeAll(p, kv.second);
    }
    if (manifest) writeAll(fs::join(dir, "MANIFEST"), manifestFor(files));
}

// curl, tar, and the new program, played by the test. A "download" is a string; an "archive"
// is the set of files its NamiReel/v<version>/ holds, keyed by the download's content.
class FakeTools : public UpdateTools {
public:
    std::map<std::string, std::string> web;           // url -> content
    bool offline = false;                             // every fetch fails as offline
    std::string failWith;                             // every fetch fails with this (not offline)
    int64_t cutAfter = -1;                            // the next fetch stops after this many bytes, as offline
    std::map<std::string, std::map<std::string, std::string>> archives;   // content -> slot files
    std::map<std::string, std::vector<std::string>> extraNames;           // content -> more names
    std::string version;                              // the version archives unpack as
    std::string selfTestFails;                        // selfTest() says this
    int64_t free = -1;                                // freeBytes()
    std::string unpackFails;
    int fetches = 0;
    std::function<void()> during;                     // called part way through a fetch
    std::vector<bool> resumed;                        // each fetch: was it asked to resume
    std::vector<std::string> userAgents;

    FetchResult fetch(const FetchRequest& rq, const std::atomic<bool>* cancel) override {
        FetchResult r;
        ++fetches;
        resumed.push_back(rq.resume);
        userAgents.push_back(rq.userAgent);
        if (cancel && cancel->load()) {
            r.why = "cancelled";
            return r;
        }
        if (offline) {
            r.offline = true;
            r.why = "no network";
            return r;
        }
        if (!failWith.empty()) {
            r.why = failWith;
            return r;
        }
        if (!acceptableUrl(rq.url, rq.allowFileUrls)) {
            r.why = "refused: not https";
            return r;
        }
        const auto it = web.find(rq.url);
        if (it == web.end()) {
            r.offline = true;
            r.why = "the server has no such file";
            return r;
        }
        std::string have = rq.resume ? readAll(rq.path) : std::string();
        std::string body = it->second;
        if (have.size() > body.size() || body.compare(0, have.size(), have) != 0) have.clear();
        std::string rest = body.substr(have.size());
        if (rq.maxBytes > 0 && int64_t(body.size()) > rq.maxBytes) {
            r.why = "larger than it should be";
            return r;
        }
        bool cut = false;
        if (cutAfter >= 0 && int64_t(rest.size()) > cutAfter) {
            rest.resize(size_t(cutAfter));
            cut = true;
            cutAfter = -1;
        }
        writeAll(rq.path, have + rest);
        if (rq.tick) rq.tick();
        if (during) during();
        if (cancel && cancel->load()) {
            r.why = "cancelled";
            return r;
        }
        if (cut) {
            r.offline = true;
            r.why = "the connection broke";
            return r;
        }
        r.ok = true;
        return r;
    }

    std::string listArchive(const std::string& archive, std::vector<std::string>& names, std::vector<char>& types) override {
        const std::string content = readAll(archive);
        const auto it = archives.find(content);
        if (it == archives.end()) return "tar: not an archive";
        names.clear();
        types.clear();
        names.push_back("NamiReel/");
        names.push_back("NamiReel/launch.sh");
        names.push_back("NamiReel/v" + version + "/");
        for (const auto& kv : it->second) names.push_back("NamiReel/v" + version + "/" + kv.first);
        names.push_back("NamiReel/v" + version + "/MANIFEST");
        const auto extra = extraNames.find(content);
        if (extra != extraNames.end())
            for (const std::string& n : extra->second) names.push_back(n);
        for (size_t i = 0; i < names.size(); ++i) types.push_back(names[i].back() == '/' ? 'd' : '-');
        return std::string();
    }

    std::string unpack(const std::string& archive, const std::string& intoDir) override {
        if (!unpackFails.empty()) return unpackFails;
        const std::string content = readAll(archive);
        const auto it = archives.find(content);
        if (it == archives.end()) return "tar: not an archive";
        writeSlot(fs::join(intoDir, "NamiReel/v" + version), it->second);
        writeAll(fs::join(intoDir, "NamiReel/launch.sh"), "launcher");
        return std::string();
    }

    std::string selfTest(const std::string& slotDir, const std::string& v) override {
        if (!selfTestFails.empty()) return selfTestFails;
        if (readAll(fs::join(slotDir, "namireel")) != "program " + v) return "it is not " + v;
        return std::string();
    }

    int64_t freeBytes(const std::string&) override { return free; }
};

}  // namespace nrtest
