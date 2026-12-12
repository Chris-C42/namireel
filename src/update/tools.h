// SPDX-License-Identifier: GPL-3.0-or-later
// The outside programs the updater leans on, behind an interface so the tests can stand in for
// them: curl for HTTPS (the device's own /usr/bin/curl, given the CA bundle the app ships), tar
// to list and unpack a release, and the new version's own program for its checks.
#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace nr {
namespace upd {

struct FetchRequest {
    std::string url;
    std::string path;          // where it goes
    std::string caFile;        // the CA bundle curl checks the server against ("" none)
    std::string userAgent;     // "NamiReel/0.8.0": the only thing the request says about us
    bool resume = false;       // keep what is in `path` and ask for the rest
    bool allowFileUrls = false;   // tests only: file:// as well as https://
    int64_t maxBytes = 0;      // refuse anything larger (0: no limit)
    double connectSeconds = 8.0;
    double maxSeconds = 0.0;   // the whole transfer (0: no limit)
    double stallSeconds = 60.0;   // give up when nothing arrives for this long
    std::function<void()> tick;   // called now and then while it runs (to report progress)
};

struct FetchResult {
    bool ok = false;
    bool offline = false;      // the network or the server: try again later
    std::string why;           // a short reason, for the log and the card
};

class UpdateTools {
public:
    virtual ~UpdateTools() {}
    // Turning true stops whatever is running (the app is closing).
    void setCancel(const std::atomic<bool>* cancel) { cancel_ = cancel; }
    virtual FetchResult fetch(const FetchRequest& rq, const std::atomic<bool>* cancel) = 0;
    // The archive's names, and the kind of each ('-' file, 'd' folder, ...; may be left empty).
    // "" when listed, else why not.
    virtual std::string listArchive(const std::string& archive, std::vector<std::string>& names,
                                    std::vector<char>& types) = 0;
    virtual std::string unpack(const std::string& archive, const std::string& intoDir) = 0;
    // The unpacked version proves it loads and runs: its run.sh parses, "namireel --version"
    // names `version`, and "namireel --self-test-input" passes. "" when it did.
    virtual std::string selfTest(const std::string& slotDir, const std::string& version) = 0;
    // Bytes free where `dir` is; -1 when it cannot be told.
    virtual int64_t freeBytes(const std::string& dir) = 0;

protected:
    const std::atomic<bool>* cancel_ = nullptr;
};

// The real ones: curl, tar, sh, and the program itself.
std::unique_ptr<UpdateTools> makeSystemTools();

// curl's exit codes in words, and whether they mean "no network" rather than a bad file.
const char* curlExitText(int code, bool* offline);

}  // namespace upd
}  // namespace nr
