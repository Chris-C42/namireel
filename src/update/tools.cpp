// SPDX-License-Identifier: GPL-3.0-or-later
#include "update/tools.h"

#include <cstdio>

#ifndef _WIN32
#include <sys/statvfs.h>
#endif

#include "model/fs.h"
#include "update/process.h"

namespace nr {
namespace upd {

namespace {

std::string number(double v) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "%d", int(v + 0.5));
    return buf;
}

// The first line of a program's output, for the log.
std::string firstLine(const std::string& s) {
    const size_t nl = s.find('\n');
    std::string line = nl == std::string::npos ? s : s.substr(0, nl);
    if (line.size() > 200) line.resize(200);
    return line;
}

std::vector<std::string> lines(const std::string& s) {
    std::vector<std::string> out;
    size_t at = 0;
    while (at < s.size()) {
        size_t nl = s.find('\n', at);
        if (nl == std::string::npos) nl = s.size();
        std::string l = s.substr(at, nl - at);
        if (!l.empty() && l.back() == '\r') l.pop_back();
        if (!l.empty()) out.push_back(l);
        at = nl + 1;
    }
    return out;
}

class SystemTools : public UpdateTools {
public:
    FetchResult fetch(const FetchRequest& rq, const std::atomic<bool>* cancel) override {
        FetchResult fr;
        std::vector<std::string> a;
        // -q first: no .curlrc. Only https (and file:// for tests), after redirects too.
        a.push_back("curl");
        a.push_back("-q");
        a.push_back("--silent");
        a.push_back("--show-error");
        a.push_back("--fail");
        a.push_back("--location");
        a.push_back("--max-redirs");
        a.push_back("5");
        a.push_back("--proto");
        a.push_back(rq.allowFileUrls ? "=https,file" : "=https");
        a.push_back("--proto-redir");
        a.push_back(rq.allowFileUrls ? "=https,file" : "=https");
        a.push_back("--tlsv1.2");
        if (!rq.caFile.empty()) {
            a.push_back("--cacert");
            a.push_back(rq.caFile);
        }
        a.push_back("--connect-timeout");
        a.push_back(number(rq.connectSeconds));
        if (rq.maxSeconds > 0.0) {
            a.push_back("--max-time");
            a.push_back(number(rq.maxSeconds));
        }
        if (rq.stallSeconds > 0.0) {
            a.push_back("--speed-limit");
            a.push_back("1");
            a.push_back("--speed-time");
            a.push_back(number(rq.stallSeconds));
        }
        if (rq.maxBytes > 0) {
            a.push_back("--max-filesize");
            a.push_back(std::to_string((long long)rq.maxBytes));
        }
        if (!rq.userAgent.empty()) {
            a.push_back("--user-agent");
            a.push_back(rq.userAgent);
        }
        if (rq.resume) {
            a.push_back("--continue-at");
            a.push_back("-");
        }
        a.push_back("--output");
        a.push_back(rq.path);
        // acceptableUrl() has made sure it starts with a scheme, so curl cannot take it for an option.
        a.push_back(rq.url);
        // The process gets a little longer than curl's own limit, so curl says why it stopped.
        const double limit = rq.maxSeconds > 0.0 ? rq.maxSeconds + 10.0 : 0.0;
        const ProcessResult r = runProcess(a, limit, cancel, 4096, std::vector<std::string>(), rq.tick);
        if (r.ok()) {
            fr.ok = true;
            return fr;
        }
        if (!r.started) {
            fr.why = "curl could not be started (" + r.error + ")";
            return fr;
        }
        if (r.cancelled) {
            fr.why = "cancelled";
            return fr;
        }
        if (r.timedOut) {
            fr.offline = true;
            fr.why = "timed out";
            return fr;
        }
        bool offline = false;
        fr.why = std::string(curlExitText(r.exitCode, &offline));
        fr.offline = offline;
        const std::string said = firstLine(r.output);
        fr.why += " (curl " + r.describe() + (said.empty() ? "" : ": " + said) + ")";
        return fr;
    }

    std::string listArchive(const std::string& archive, std::vector<std::string>& names,
                            std::vector<char>& types) override {
        names.clear();
        types.clear();
        const ProcessResult r = runProcess({"tar", "-tzf", archive}, 300.0, cancel_, 4 << 20);
        if (!r.ok()) return "tar could not list the download (" + r.describe() + ": " + firstLine(r.output) + ")";
        names = lines(r.output);
        const ProcessResult v = runProcess({"tar", "-tvzf", archive}, 300.0, cancel_, 8 << 20);
        if (!v.ok()) return "tar could not list the download (" + v.describe() + ")";
        for (const std::string& l : lines(v.output)) types.push_back(l[0]);
        return std::string();
    }

    std::string unpack(const std::string& archive, const std::string& intoDir) override {
        const ProcessResult r = runProcess({"tar", "-xzf", archive, "-C", intoDir}, 900.0, cancel_, 8192);
        if (!r.ok()) return "tar could not unpack the download (" + r.describe() + ": " + firstLine(r.output) + ")";
        return std::string();
    }

    std::string selfTest(const std::string& slotDir, const std::string& version) override {
        const ProcessResult sh = runProcess({"/bin/sh", "-n", fs::join(slotDir, "run.sh")}, 30.0, cancel_, 4096);
        if (!sh.ok()) return "its run.sh does not parse (" + sh.describe() + ": " + firstLine(sh.output) + ")";
        const std::string prog = fs::join(slotDir, "namireel");
        const ProcessResult v = runProcess({prog, "--version"}, 60.0, cancel_, 4096);
        if (!v.ok()) return "its program does not run (--version: " + v.describe() + ": " + firstLine(v.output) + ")";
        if (v.output.find("NamiReel " + version) == std::string::npos)
            return "its program says it is \"" + firstLine(v.output) + "\", not NamiReel " + version;
        const ProcessResult t = runProcess({prog, "--self-test-input"}, 60.0, cancel_, 16384);
        if (!t.ok()) return "its program fails its self-test (" + t.describe() + ": " + firstLine(t.output) + ")";
        return std::string();
    }

    int64_t freeBytes(const std::string& dir) override {
#ifdef _WIN32
        (void)dir;
        return -1;
#else
        struct statvfs st;
        if (statvfs(dir.c_str(), &st) != 0) return -1;
        return int64_t(st.f_bavail) * int64_t(st.f_frsize);
#endif
    }
};

}  // namespace

const char* curlExitText(int code, bool* offline) {
    bool off = true;
    const char* text = "the download failed";
    switch (code) {
    case 1: text = "refused: not an https:// address"; off = false; break;
    case 3: text = "the address is not usable"; off = false; break;
    case 5: text = "no proxy"; break;
    case 6: text = "no network (the server's name did not resolve)"; break;
    case 7: text = "no network (could not connect)"; break;
    case 18: text = "the download was cut short"; break;
    case 22: text = "the server has no such file"; break;
    case 23: text = "could not write the download (is the card full?)"; off = false; break;
    case 26: text = "could not read a file"; off = false; break;
    case 28: text = "no network (timed out)"; break;
    case 33: text = "the server cannot carry on a download"; break;
    case 35: text = "the secure connection failed"; break;
    case 37: text = "could not read the file"; off = false; break;
    case 47: text = "too many redirects"; break;
    case 51: case 58: case 60: case 77:
        text = "the server's certificate could not be checked (is the clock right?)";
        break;
    case 52: text = "the server sent nothing"; break;
    case 55: case 56: text = "the connection broke"; break;
    case 63: text = "larger than it should be"; off = false; break;
    default: break;
    }
    if (offline) *offline = off;
    return text;
}

std::unique_ptr<UpdateTools> makeSystemTools() { return std::unique_ptr<UpdateTools>(new SystemTools()); }

}  // namespace upd
}  // namespace nr
