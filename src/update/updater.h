// SPDX-License-Identifier: GPL-3.0-or-later
// Updates over Wi-Fi (wave 8). The app asks; the launcher changes versions.
//
// At start the app checks its lane in the background: <url>/<lane>.json, a few hundred bytes
// over HTTPS (update/lane.h). When it names a newer version the player has not gone back from,
// a card offers it. Installing, in the background with a progress bar:
//
//   Downloading  the release, to <data>/update/download/ (a cut-off download carries on where
//                it stopped next time), refused if larger than the lane file says
//   Verifying    its size and SHA-256 against the lane file's
//   Unpacking    into <data>/update/unpack/ (the same card as the app), every name checked
//                first; then every file against the version's MANIFEST
//   Testing      the new program proves it loads and runs: --version names the version, and
//                --self-test-input passes
//   Ready        the new version's folder is moved beside the running one (<root>/v<version>,
//                one rename on the same card) and update/pending says "install <version>".
//                The app then quits with kRestartExitCode, and the launcher switches to the new
//                version and starts it (packaging/launch.sh)
//
// Any failure leaves the running version as it was and removes what was unpacked. Nothing
// here touches the player's tapes, samples, patches, exports, or state.json, or args.txt.
// Every network failure is "no answer": logged, nothing shown at start, nothing delayed.
//
// Going back writes update/pending "back" and restarts the same way; the launcher swaps
// current and previous and remembers the version gone back from, which is then never offered
// by itself again.
//
// Desktop builds never update themselves; this is compiled and tested there all the same.
#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "update/app_folder.h"
#include "update/lane.h"
#include "update/status.h"
#include "update/tools.h"

namespace nr {
namespace upd {

// What the app talks to: the real updater, or a made-up one for scripted runs.
class UpdateClient {
public:
    virtual ~UpdateClient() {}
    virtual UpdateStatus status() const = 0;
    virtual void check() = 0;      // ignored while checking or installing
    virtual void install() = 0;    // the version on offer (also again after Failed)
    virtual void cancel() = 0;     // stops a download; what came is kept for next time
    virtual void goBack() = 0;     // to the previous version, through a restart
    virtual void cameUp() = 0;     // the app is up and running: the launcher's trial is passed
    // The launcher's note about going back ("back <from> <to> auto|hand"), once; "" when none.
    virtual std::string takeNote() = 0;
    virtual void tick(double dt) { (void)dt; }   // once a frame on the UI thread
    // True when the version can be changed from here (there is something to go back to, or a
    // lane to check). The app shows the updates row only then.
    virtual bool shown() const = 0;
};

struct UpdaterSettings {
    std::string appRoot;      // the app folder the launcher runs (AppFolder)
    std::string dataDir;      // <data>; downloads go to <data>/update
    std::string baseUrl;      // where <lane>.json is; "" = no checks
    std::string lane;         // "stable" or "test"
    std::string running;      // this version
    std::string caFile;       // the CA bundle for curl
    bool allowFileUrls = false;   // tests only
};

class Updater : public UpdateClient {
public:
    Updater(const UpdaterSettings& settings, std::unique_ptr<UpdateTools> tools);
    ~Updater() override;

    // Tests: the work runs on the calling thread, inside the call.
    void setInline(bool on) { inline_ = on; }
    // Waits until the background work queued so far is done (tests and tools).
    void wait();

    UpdateStatus status() const override;
    void check() override;
    void install() override;
    void cancel() override;
    void goBack() override;
    void cameUp() override;
    std::string takeNote() override;
    bool shown() const override;

    const UpdaterSettings& settings() const { return settings_; }
    AppFolder& folder() { return folder_; }
    // The lane file's URL.
    std::string laneUrl() const;

private:
    void post(std::function<void()> work);
    void workerLoop();
    void set(const std::function<void(UpdateStatus&)>& change);
    void runCheck();
    void runInstall(const Lane& lane);
    void runGoBack();
    void fail(const std::string& why);

    UpdaterSettings settings_;
    std::unique_ptr<UpdateTools> tools_;
    AppFolder folder_;
    bool inline_ = false;

    mutable std::mutex m_;
    UpdateStatus st_;
    Lane offer_;   // the lane file behind st_.offered
    bool haveOffer_ = false;

    std::mutex qm_;
    std::condition_variable qcv_;
    std::deque<std::function<void()>> queue_;
    bool busy_ = false;
    bool stopping_ = false;
    std::thread worker_;
    std::atomic<bool> cancel_{false};     // stop the download (B, or closing)
    std::atomic<bool> quitting_{false};   // stop anything (closing)
};

// Log lines ("namireel: update: ...") go to stdout, which the launcher keeps in the log.
void updateLog(const char* fmt, ...)
#if defined(__GNUC__)
    __attribute__((format(printf, 1, 2)))
#endif
    ;

}  // namespace upd
}  // namespace nr
