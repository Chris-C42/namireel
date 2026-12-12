// SPDX-License-Identifier: GPL-3.0-or-later
#include "update/updater.h"

#include <cstdarg>
#include <cstdio>

#ifndef _WIN32
#include <fcntl.h>
#include <unistd.h>
#endif

#include "model/fs.h"
#include "update/package.h"
#include "update/sha256.h"
#include "update/versions.h"

namespace nr {
namespace upd {

namespace {

constexpr int64_t kMiB = int64_t(1) << 20;
constexpr int64_t kSpareBytes = 16 * kMiB;   // room left over after an install

int64_t fileSize(const std::string& path) {
    std::FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return -1;
    int64_t size = -1;
    if (std::fseek(f, 0, SEEK_END) == 0) size = int64_t(std::ftell(f));
    std::fclose(f);
    return size;
}

// Puts everything written to the filesystem that holds `path` on storage (the SD card), not the
// whole system's: syncfs where there is one, sync otherwise.
void flushStorage(const std::string& path) {
#if defined(__linux__)
    const int fd = ::open(path.c_str(), O_RDONLY);
    if (fd >= 0) {
        const int r = ::syncfs(fd);
        ::close(fd);
        if (r == 0) return;
    }
    ::sync();
#elif !defined(_WIN32)
    (void)path;
    ::sync();
#else
    (void)path;
#endif
}

std::string trimSlash(std::string s) {
    while (!s.empty() && s.back() == '/') s.pop_back();
    return s;
}

}  // namespace

void updateLog(const char* fmt, ...) {
    char line[600];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    std::printf("namireel: update: %s\n", line);
    std::fflush(stdout);
}

const char* phaseName(Phase p) {
    switch (p) {
    case Phase::Off: return "off";
    case Phase::Idle: return "not checked";
    case Phase::Checking: return "checking";
    case Phase::UpToDate: return "up to date";
    case Phase::NoAnswer: return "no answer";
    case Phase::Offer: return "offer";
    case Phase::Downloading: return "downloading";
    case Phase::Verifying: return "verifying";
    case Phase::Unpacking: return "unpacking";
    case Phase::Testing: return "testing";
    case Phase::Ready: return "ready";
    case Phase::Failed: return "failed";
    }
    return "";
}

bool installing(Phase p) {
    return p == Phase::Downloading || p == Phase::Verifying || p == Phase::Unpacking || p == Phase::Testing ||
           p == Phase::Ready;
}

Updater::Updater(const UpdaterSettings& settings, std::unique_ptr<UpdateTools> tools)
    : settings_(settings), tools_(std::move(tools)), folder_(settings.appRoot) {
    tools_->setCancel(&quitting_);
    settings_.baseUrl = trimSlash(settings_.baseUrl);
    st_.running = settings_.running;
    st_.lane = settings_.lane.empty() ? "stable" : settings_.lane;
    settings_.lane = st_.lane;
    st_.phase = shown() ? Phase::Idle : Phase::Off;
    const std::string prev = folder_.previous();
    if (!prev.empty() && prev != settings_.running && folder_.slotComplete(prev)) st_.previous = prev;
}

Updater::~Updater() {
    cancel_ = true;
    quitting_ = true;
    {
        std::lock_guard<std::mutex> lock(qm_);
        stopping_ = true;
        queue_.clear();
    }
    qcv_.notify_all();
    if (worker_.joinable()) worker_.join();
}

bool Updater::shown() const {
    return folder_.valid() && !settings_.baseUrl.empty() && acceptableUrl(settings_.baseUrl + "/x.json", settings_.allowFileUrls);
}

std::string Updater::laneUrl() const { return settings_.baseUrl + "/" + settings_.lane + ".json"; }

UpdateStatus Updater::status() const {
    std::lock_guard<std::mutex> lock(m_);
    return st_;
}

void Updater::set(const std::function<void(UpdateStatus&)>& change) {
    std::lock_guard<std::mutex> lock(m_);
    change(st_);
    ++st_.serial;
}

void Updater::post(std::function<void()> work) {
    if (inline_) {
        work();
        return;
    }
    {
        std::lock_guard<std::mutex> lock(qm_);
        if (stopping_) return;
        queue_.push_back(std::move(work));
        if (!worker_.joinable()) worker_ = std::thread(&Updater::workerLoop, this);
    }
    qcv_.notify_all();
}

void Updater::workerLoop() {
    for (;;) {
        std::function<void()> work;
        {
            std::unique_lock<std::mutex> lock(qm_);
            qcv_.wait(lock, [this] { return stopping_ || !queue_.empty(); });
            if (stopping_) return;
            work = std::move(queue_.front());
            queue_.pop_front();
            busy_ = true;
        }
        work();
        {
            std::lock_guard<std::mutex> lock(qm_);
            busy_ = false;
        }
        qcv_.notify_all();
    }
}

void Updater::wait() {
    std::unique_lock<std::mutex> lock(qm_);
    qcv_.wait(lock, [this] { return stopping_ || (queue_.empty() && !busy_); });
}

void Updater::check() {
    {
        std::lock_guard<std::mutex> lock(m_);
        if (st_.phase == Phase::Off || st_.phase == Phase::Checking || installing(st_.phase)) return;
        st_.phase = Phase::Checking;
        st_.detail.clear();
        ++st_.serial;
    }
    post([this] { runCheck(); });
}

void Updater::runCheck() {
    const std::string dir = fs::join(settings_.dataDir, "update");
    const std::string part = fs::join(dir, settings_.lane + ".json.part");
    const std::string url = laneUrl();
    std::string why;
    Lane lane;
    bool ok = false;
    if (settings_.dataDir.empty() || !fs::makeDirs(dir)) {
        why = "cannot write to " + dir;
    } else {
        fs::removeFile(part);
        FetchRequest rq;
        rq.url = url;
        rq.path = part;
        rq.caFile = settings_.caFile;
        rq.userAgent = "NamiReel/" + settings_.running;
        rq.allowFileUrls = settings_.allowFileUrls;
        rq.maxBytes = int64_t(kMaxLaneBytes);
        rq.connectSeconds = 6.0;
        rq.maxSeconds = 15.0;
        rq.stallSeconds = 10.0;
        const FetchResult fr = tools_->fetch(rq, &cancel_);
        std::string text;
        if (!fr.ok) {
            why = fr.why;
        } else if (!fs::readFile(part, &text)) {
            why = "the lane file could not be read back";
        } else if (parseLane(text, settings_.lane, settings_.allowFileUrls, lane, why)) {
            ok = true;
        }
        fs::removeFile(part);
    }
    if (!ok) {
        updateLog("checking the %s lane (%s): no answer: %s", settings_.lane.c_str(), url.c_str(), why.c_str());
        set([&](UpdateStatus& s) {
            s.phase = Phase::NoAnswer;
            s.detail = why;
            ++s.checks;
        });
        return;
    }
    const OfferWhy decision = decideOffer(settings_.running, lane, folder_.skipped());
    updateLog("checked the %s lane: it has %s; this is %s: %s", settings_.lane.c_str(), lane.version.c_str(),
              settings_.running.c_str(), offerWhyText(decision));
    {
        std::lock_guard<std::mutex> lock(m_);
        ++st_.checks;
        ++st_.serial;
        if (decision == OfferWhy::Offer) {
            offer_ = lane;
            haveOffer_ = true;
            st_.phase = Phase::Offer;
            st_.offered = lane.version;
            st_.notes = lane.notes;
            st_.total = lane.size;
            st_.got = 0;
            st_.detail.clear();
        } else {
            haveOffer_ = false;
            st_.phase = Phase::UpToDate;
            st_.offered.clear();
            st_.notes.clear();
            st_.detail = offerWhyText(decision);
        }
    }
}

void Updater::install() {
    Lane lane;
    {
        std::lock_guard<std::mutex> lock(m_);
        if (!haveOffer_ || (st_.phase != Phase::Offer && st_.phase != Phase::Failed)) return;
        lane = offer_;
        st_.phase = Phase::Downloading;
        st_.got = 0;
        st_.total = lane.size;
        st_.detail.clear();
        ++st_.serial;
    }
    cancel_ = false;
    post([this, lane] { runInstall(lane); });
}

void Updater::cancel() {
    bool downloading;
    {
        std::lock_guard<std::mutex> lock(m_);
        downloading = st_.phase == Phase::Downloading;
    }
    if (downloading) cancel_ = true;
}

void Updater::fail(const std::string& why) {
    updateLog("installing failed: %s (nothing was changed)", why.c_str());
    set([&](UpdateStatus& s) {
        s.phase = Phase::Failed;
        s.detail = why;
    });
}

void Updater::runInstall(const Lane& lane) {
    const std::string version = lane.version;
    const std::string stage = fs::join(settings_.dataDir, "update");
    const std::string downloads = fs::join(stage, "download");
    const std::string unpack = fs::join(stage, "unpack");
    const std::string name = "namireel-" + version + "-brick.tar.gz";
    const std::string file = fs::join(downloads, name);
    const std::string part = file + ".part";
    updateLog("installing %s from %s (%lld bytes)", version.c_str(), lane.url.c_str(), (long long)lane.size);

    if (!folder_.valid()) return fail("the app was not started by its launcher (no --app-root)");
    if (version == folder_.current()) return fail(version + " is the version that runs now");
    if (settings_.dataDir.empty() || !fs::makeDirs(downloads)) return fail("cannot write to " + downloads);

    // Only this version's download is kept: others are from offers that have moved on.
    {
        std::vector<std::string> names;
        fs::listDir(downloads, &names);
        for (const std::string& n : names)
            if (n != name && n != name + ".part") fs::removeFile(fs::join(downloads, n));
    }
    removeTree(unpack);

    int64_t have = fileSize(file);
    if (have >= 0 && have != lane.size) {
        fs::removeFile(file);
        have = -1;
    }
    int64_t partHave = fileSize(part);
    if (partHave > lane.size) {
        fs::removeFile(part);
        partHave = -1;
    }
    {
        const int64_t unpacked = lane.unpackedSize > 0 ? lane.unpackedSize : 3 * lane.size;
        const int64_t need = (have == lane.size ? 0 : lane.size - (partHave > 0 ? partHave : 0)) + unpacked + kSpareBytes;
        const int64_t free = tools_->freeBytes(stage);
        if (free >= 0 && free < need) {
            char buf[160];
            std::snprintf(buf, sizeof buf, "not enough room on the card: %lld MB free, %lld MB needed",
                          (long long)(free / kMiB), (long long)((need + kMiB - 1) / kMiB));
            return fail(buf);
        }
    }

    if (have != lane.size) {
        bool resume = partHave > 0;
        for (int attempt = 0; attempt < 2; ++attempt) {
            FetchRequest rq;
            rq.url = lane.url;
            rq.path = part;
            rq.caFile = settings_.caFile;
            rq.userAgent = "NamiReel/" + settings_.running;
            rq.allowFileUrls = settings_.allowFileUrls;
            rq.maxBytes = lane.size;
            rq.connectSeconds = 10.0;
            rq.stallSeconds = 60.0;
            rq.resume = resume;
            int ticks = 0;
            rq.tick = [&] {
                // About four times a second: how much has arrived.
                if (++ticks % 5 != 0) return;
                const int64_t got = fileSize(part);
                if (got >= 0)
                    set([&](UpdateStatus& s) { s.got = got; });
            };
            if (partHave == lane.size) break;   // complete already: nothing to fetch
            const FetchResult fr = tools_->fetch(rq, &cancel_);
            if (fr.ok) break;
            if (cancel_.load()) {
                updateLog("the download of %s was stopped; %lld bytes are kept for next time", version.c_str(),
                          (long long)(fileSize(part) > 0 ? fileSize(part) : 0));
                set([&](UpdateStatus& s) {
                    s.phase = Phase::Offer;
                    s.detail = "stopped";
                    s.got = fileSize(part) > 0 ? fileSize(part) : 0;
                });
                return;
            }
            if (resume && attempt == 0 && !fr.offline) {
                // The server would not carry on, or what was kept is bad: once more from the start.
                updateLog("carrying on the download failed (%s); starting it again", fr.why.c_str());
                fs::removeFile(part);
                resume = false;
                partHave = -1;
                continue;
            }
            if (!fr.offline) fs::removeFile(part);
            return fail("the download failed: " + fr.why);
        }
        const int64_t got = fileSize(part);
        if (got != lane.size) {
            fs::removeFile(part);
            char buf[120];
            std::snprintf(buf, sizeof buf, "the download is %lld bytes, not %lld", (long long)got, (long long)lane.size);
            return fail(buf);
        }
        if (!fs::replaceFile(part, file)) return fail("could not keep the download");
    }
    set([&](UpdateStatus& s) {
        s.phase = Phase::Verifying;
        s.got = lane.size;
    });

    const std::string hash = sha256File(file, nullptr, &cancel_);
    if (hash != lane.sha256) {
        fs::removeFile(file);
        return fail("the download is damaged (its SHA-256 does not match the lane file's)");
    }
    updateLog("%s: %lld bytes, SHA-256 %s as published", name.c_str(), (long long)lane.size, hash.c_str());

    set([&](UpdateStatus& s) { s.phase = Phase::Unpacking; });
    std::vector<std::string> names;
    std::vector<char> types;
    std::string why = tools_->listArchive(file, names, types);
    if (why.empty() && !checkArchiveNames(names, types, version, why)) {}
    if (!why.empty()) {
        fs::removeFile(file);
        return fail(why);
    }
    if (!fs::makeDirs(unpack)) return fail("cannot write to " + unpack);
    why = tools_->unpack(file, unpack);
    const std::string staged = fs::join(fs::join(unpack, "NamiReel"), "v" + version);
    if (why.empty() && !fs::isDir(staged)) why = "the download does not hold NamiReel/v" + version;
    if (why.empty() && !verifyManifest(staged, why, &cancel_)) {}
    if (!why.empty()) {
        removeTree(unpack);
        fs::removeFile(file);
        return fail(why);
    }

    set([&](UpdateStatus& s) { s.phase = Phase::Testing; });
    why = tools_->selfTest(staged, version);
    if (!why.empty()) {
        removeTree(unpack);
        fs::removeFile(file);
        return fail("the new version did not pass its checks: " + why);
    }
    updateLog("%s passed its checks (run.sh parses, --version, --self-test-input)", version.c_str());

    // Into place: one rename, on the same card, beside the running version.
    const std::string target = folder_.slotDir(version);
    if (fs::exists(target)) {
        // Left by an install that stopped before it was taken up: never the one that runs.
        const std::string trash = fs::join(folder_.root(), "trash-v" + version);
        removeTree(trash);
        if (!fs::renameDir(target, trash) || !removeTree(trash)) {
            removeTree(unpack);
            return fail("an old copy of " + version + " is in the way and could not be removed");
        }
    }
    if (!fs::renameDir(staged, target)) {
        removeTree(unpack);
        fs::removeFile(file);
        return fail("could not move the new version beside the running one");
    }
    flushStorage(folder_.root());
    if (!folder_.writePending("install " + version)) {
        return fail("could not write update/pending");
    }
    flushStorage(folder_.root());
    removeTree(unpack);
    fs::removeFile(file);
    updateLog("%s is in place beside %s; the launcher takes it up at the restart", version.c_str(),
              settings_.running.c_str());
    set([&](UpdateStatus& s) {
        s.phase = Phase::Ready;
        s.goingBack = false;
        s.detail.clear();
    });
}

void Updater::goBack() {
    {
        std::lock_guard<std::mutex> lock(m_);
        if (st_.phase == Phase::Off || st_.previous.empty() || installing(st_.phase)) return;
    }
    post([this] { runGoBack(); });
}

void Updater::runGoBack() {
    const std::string prev = folder_.previous();
    if (prev.empty() || !folder_.slotComplete(prev)) {
        updateLog("going back: there is no complete earlier version to go back to");
        set([&](UpdateStatus& s) {
            s.previous.clear();
            s.detail = "nothing to go back to";
        });
        return;
    }
    if (!folder_.writePending("back")) {
        set([&](UpdateStatus& s) { s.detail = "could not write update/pending"; });
        return;
    }
    flushStorage(folder_.root());
    updateLog("going back from %s to %s at the restart", settings_.running.c_str(), prev.c_str());
    set([&](UpdateStatus& s) {
        s.phase = Phase::Ready;
        s.goingBack = true;
        s.offered = prev;
    });
}

void Updater::cameUp() {
    if (!folder_.valid()) return;
    post([this] {
        if (!folder_.writeUp(settings_.running)) updateLog("could not write update/up");
    });
}

std::string Updater::takeNote() {
    if (!folder_.valid()) return std::string();
    const std::string note = readFirstLine(folder_.stateFile("note"));
    if (note.empty()) return note;
    post([this] { folder_.takeNote(); });
    return note;
}

}  // namespace upd
}  // namespace nr
