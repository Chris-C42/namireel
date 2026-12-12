// SPDX-License-Identifier: GPL-3.0-or-later
// See bench_watch.h.
#include "app/bench_watch.h"

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "audio/profile.h"

#if defined(__linux__)
#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>
#endif

namespace nr {

#if defined(__linux__)

namespace {

const int kTextSize = 96 * 1024;
const int kIrqSize = 16 * 1024;
const int kSoftSize = 4 * 1024;
const int kMaxSnaps = 40;
const int kBaselineEvery = 32;   // wakes between two looks-before: about one every 170 ms

// Reads a small file whole, without the C library's buffers (no allocation). Returns the
// bytes read, 0 if it cannot be opened; the text is always terminated.
int readSmall(const char* path, char* buf, int size) {
    const int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        buf[0] = '\0';
        return 0;
    }
    int len = 0;
    for (;;) {
        const ssize_t n = read(fd, buf + len, (size_t)(size - 1 - len));
        if (n <= 0) break;
        len += (int)n;
        if (len >= size - 1) break;
    }
    close(fd);
    buf[len] = '\0';
    return len;
}

struct StatInfo {
    char comm[40] = "";
    char state = '?';
    long minflt = 0, majflt = 0, utime = 0, stime = 0;
    int cpu = -1, rt = 0, policy = 0;
};

// One /proc/.../stat line. The name is in brackets and may hold spaces and brackets itself.
bool parseStat(char* text, StatInfo& o) {
    char* open = std::strchr(text, '(');
    char* close = std::strrchr(text, ')');
    if (!open || !close || close < open) return false;
    const size_t n = (size_t)(close - open - 1) < sizeof(o.comm) - 1 ? (size_t)(close - open - 1) : sizeof(o.comm) - 1;
    std::memcpy(o.comm, open + 1, n);
    o.comm[n] = '\0';
    // Fields after the name, counted from 3 (the state) as in proc(5).
    int field = 3;
    char* p = close + 1;
    while (*p) {
        while (*p == ' ') ++p;
        if (!*p || *p == '\n') break;
        char* end = p;
        while (*end && *end != ' ' && *end != '\n') ++end;
        switch (field) {
        case 3: o.state = *p; break;
        case 10: o.minflt = std::strtol(p, nullptr, 10); break;
        case 12: o.majflt = std::strtol(p, nullptr, 10); break;
        case 14: o.utime = std::strtol(p, nullptr, 10); break;
        case 15: o.stime = std::strtol(p, nullptr, 10); break;
        case 39: o.cpu = (int)std::strtol(p, nullptr, 10); break;
        case 40: o.rt = (int)std::strtol(p, nullptr, 10); break;
        case 41: o.policy = (int)std::strtol(p, nullptr, 10); break;
        default: break;
        }
        ++field;
        p = end;
    }
    return field > 41;
}

// The numbers after "voluntary_ctxt_switches:" and "nonvoluntary_ctxt_switches:" in a status file.
void parseSwitches(const char* text, long& voluntary, long& forced) {
    voluntary = forced = -1;
    if (const char* v = std::strstr(text, "\nvoluntary_ctxt_switches:")) voluntary = std::strtol(v + 25, nullptr, 10);
    if (const char* v = std::strstr(text, "nonvoluntary_ctxt_switches:")) forced = std::strtol(v + 27, nullptr, 10);
}

struct DirEnt64 {
    uint64_t ino;
    int64_t off;
    unsigned short reclen;
    unsigned char type;
    char name[1];
};

// Calls fn(name) for every entry of a directory whose name starts with a digit. No allocation.
template <typename Fn>
void eachNumbered(const char* path, Fn fn) {
    const int fd = open(path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd < 0) return;
    char buf[4096];
    for (;;) {
        const long n = syscall(SYS_getdents64, fd, buf, sizeof buf);
        if (n <= 0) break;
        for (long at = 0; at < n;) {
            const DirEnt64* e = reinterpret_cast<const DirEnt64*>(buf + at);
            if (e->name[0] >= '0' && e->name[0] <= '9') fn(e->name);
            at += e->reclen;
        }
    }
    close(fd);
}

const char* policyName(int policy) {
    switch (policy) {
    case 0: return "normal";
    case 1: return "FIFO";
    case 2: return "RR";
    case 3: return "batch";
    case 5: return "idle";
    case 6: return "deadline";
    default: return "?";
    }
}

void sleepUntil(uint64_t when) {
    timespec ts;
    ts.tv_sec = (time_t)(when / 1000000000ull);
    ts.tv_nsec = (long)(when % 1000000000ull);
    while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, nullptr) == EINTR) {}
}

// One line of /proc/interrupts or /proc/softirqs: a label, a count per processor, and (for
// interrupts) what follows the counts.
struct CountLine {
    const char* label = nullptr;
    int labelLen = 0;
    long long count[8] = {};
    int cpus = 0;
    const char* rest = nullptr;
    int restLen = 0;
};

// Reads the line at `p` (ending at `end`). False for a line without counts (the heading).
bool parseCountLine(const char* p, const char* end, CountLine& o) {
    while (p < end && *p == ' ') ++p;
    const char* colon = p;
    while (colon < end && *colon != ':') ++colon;
    if (colon >= end) return false;
    o.label = p;
    o.labelLen = (int)(colon - p);
    p = colon + 1;
    o.cpus = 0;
    while (o.cpus < 8) {
        char* e = nullptr;
        const long long v = std::strtoll(p, &e, 10);
        if (e == p || e > end) break;
        // A count is followed by a space or the line's end; anything else is the description.
        if (e < end && *e != ' ') break;
        o.count[o.cpus++] = v;
        p = e;
    }
    while (p < end && *p == ' ') ++p;
    o.rest = p;
    o.restLen = (int)(end - p);
    return o.cpus > 0;
}

// The last word of an interrupt's description: its name ("arch_timer", "twi3").
void lastWord(const char* s, int len, const char*& word, int& wordLen) {
    int e = len;
    while (e > 0 && s[e - 1] == ' ') --e;
    int b = e;
    while (b > 0 && s[b - 1] != ' ') --b;
    word = s + b;
    wordLen = e - b;
}

// Appends "name a/b/c/d" for every line whose counts differ between two readings of the same
// table, a count per processor. Returns the characters written.
int appendChanges(char* out, int size, const char* before, const char* after) {
    int at = 0;
    const char* a = before;
    const char* b = after;
    while (*a && *b && at < size - 96) {
        const char* ae = std::strchr(a, '\n');
        const char* be = std::strchr(b, '\n');
        if (!ae || !be) break;
        CountLine la, lb;
        if (parseCountLine(a, ae, la) && parseCountLine(b, be, lb) && la.cpus == lb.cpus) {
            bool changed = false;
            for (int c = 0; c < la.cpus; ++c) changed = changed || la.count[c] != lb.count[c];
            if (changed) {
                const char* name = lb.label;
                int nameLen = lb.labelLen;
                if (lb.restLen > 0) lastWord(lb.rest, lb.restLen, name, nameLen);
                // The inter-processor interrupts are told apart by their label.
                if (lb.labelLen > 3 && std::strncmp(lb.label, "IPI", 3) == 0) {
                    name = lb.label;
                    nameLen = lb.labelLen;
                }
                at += std::snprintf(out + at, (size_t)(size - at), "%s%.*s ", at > 0 ? ", " : "", nameLen > 24 ? 24 : nameLen, name);
                for (int c = 0; c < la.cpus && at < size - 16; ++c)
                    at += std::snprintf(out + at, (size_t)(size - at), "%s%lld", c ? "/" : "", lb.count[c] - la.count[c]);
            }
        }
        a = ae + 1;
        b = be + 1;
    }
    if (at == 0) at = std::snprintf(out, (size_t)size, "none");
    return at;
}

}  // namespace

BenchWatch::BenchWatch() {}

BenchWatch::~BenchWatch() { stop(); }

void BenchWatch::add(const char* fmt, ...) {
    if (len_ >= kTextSize - 2) return;
    va_list ap;
    va_start(ap, fmt);
    const int n = std::vsnprintf(text_.data() + len_, (size_t)(kTextSize - len_), fmt, ap);
    va_end(ap);
    if (n > 0) len_ = len_ + n < kTextSize - 1 ? len_ + n : kTextSize - 1;
}

bool BenchWatch::start(int priority, int cpu, uint64_t periodNs, bool scan) {
    stop();
    text_.assign((size_t)kTextSize, '\0');
    snaps_.assign((size_t)kMaxSnaps, Snap());
    for (Snap& s : snaps_) {
        s.irq.assign((size_t)kIrqSize, '\0');
        s.soft.assign((size_t)kSoftSize, '\0');
    }
    spare_.irq.assign((size_t)kIrqSize, '\0');
    spare_.soft.assign((size_t)kSoftSize, '\0');
    snapCount_ = 0;
    priority_ = priority;
    cpu_ = cpu;
    scan_ = scan;
    periodNs_ = periodNs > 0 ? periodNs : 5333333;
    selfPid_ = (int)getpid();
    quit_.store(false);
    thread_ = std::thread(&BenchWatch::run, this);
    running_ = true;
    return true;
}

void BenchWatch::stop() {
    if (!running_) return;
    quit_.store(true);
    if (thread_.joinable()) thread_.join();
    running_ = false;
}

void BenchWatch::arm(long id, uint64_t deadlineNs) {
    deadline_.store(deadlineNs, std::memory_order_relaxed);
    lastDeadline_.store(deadlineNs, std::memory_order_relaxed);
    id_.store(id, std::memory_order_release);
}

void BenchWatch::disarm() { id_.store(-1, std::memory_order_release); }

void BenchWatch::release() { full_.store(false); }

void BenchWatch::snap(Snap& s) {
    s.at = nowNs();
    s.irqLen = readSmall("/proc/interrupts", s.irq.data(), kIrqSize);
    s.softLen = readSmall("/proc/softirqs", s.soft.data(), kSoftSize);
}

void BenchWatch::lookOwnThreads(uint64_t now) {
    char path[96], buf[2048];
    const double atMs = ((double)now - (double)textZero_) * 1e-6;
    eachNumbered("/proc/self/task", [&](const char* name) {
        std::snprintf(path, sizeof path, "/proc/self/task/%s/stat", name);
        if (readSmall(path, buf, sizeof buf) <= 0) return;
        StatInfo s;
        if (!parseStat(buf, s)) return;
        long voluntary = -1, forced = -1;
        std::snprintf(path, sizeof path, "/proc/self/task/%s/status", name);
        if (readSmall(path, buf, sizeof buf) > 0) parseSwitches(buf, voluntary, forced);
        add("look +%.2f ms: %-12s tid %-6s state %c  cpu %d  %s %d  cpu time %ld+%ld ticks  faults %ld minor %ld major  "
            "switched out %ld by itself, %ld by force\n",
            atMs, s.comm, name, s.state, s.cpu, policyName(s.policy), s.rt, s.utime, s.stime, s.minflt, s.majflt, voluntary, forced);
    });
}

void BenchWatch::lookBusyTasks() {
    char path[96], sub[64], buf[1024];
    int seen = 0;
    eachNumbered("/proc", [&](const char* pid) {
        if (std::atoi(pid) == selfPid_) return;
        std::snprintf(sub, sizeof sub, "/proc/%s/task", pid);
        eachNumbered(sub, [&](const char* tid) {
            ++seen;
            std::snprintf(path, sizeof path, "/proc/%s/task/%s/stat", pid, tid);
            if (readSmall(path, buf, sizeof buf) <= 0) return;
            StatInfo s;
            if (!parseStat(buf, s)) return;
            if (s.state != 'R' && s.state != 'D') return;
            add("busy: %-16s tid %-6s state %c  cpu %d  %s %d\n", s.comm, tid, s.state, s.cpu, policyName(s.policy), s.rt);
        });
    });
    add("busy: (%d other threads looked at; those sleeping are left out)\n", seen);
}

// Looks until callback `id` is over (or there is no room for another look), then once more.
void BenchWatch::lookThrough(long id) {
    looking_.store(true);
    const uint64_t t0 = nowNs();
    len_ = 0;
    textZero_ = t0;
    takenAt_.store(t0);
    takenId_.store(id);
    add("witness: on cpu %d\n", sched_getcpu());
    // snaps_[0] is the latest look before the stall (if one was ever taken).
    snapCount_ = snaps_[0].at != 0 ? 1 : 0;
    snap(snaps_[(size_t)snapCount_++]);
    lookOwnThreads(nowNs());
    int looks = 1;
    while (!quit_.load(std::memory_order_relaxed) && id_.load(std::memory_order_acquire) == id && snapCount_ < kMaxSnaps - 1) {
        snap(snaps_[(size_t)snapCount_++]);
        if (++looks % 4 == 0) lookOwnThreads(nowNs());
    }
    const uint64_t over = nowNs();
    snap(snaps_[(size_t)snapCount_++]);
    lookOwnThreads(nowNs());
    add("witness: %d looks at the interrupt counts; the callback was over %.2f ms after the first\n", looks, (double)(over - t0) * 1e-6);
    if (scan_) lookBusyTasks();
    full_.store(true);
    looking_.store(false);
}

void BenchWatch::run() {
    pthread_setname_np(pthread_self(), "nr-witness");
    if (cpu_ >= 0) {
        cpu_set_t set;
        CPU_ZERO(&set);
        CPU_SET(cpu_, &set);
        pthread_setaffinity_np(pthread_self(), sizeof set, &set);
    }
    if (priority_ > 0) {
        sched_param sp;
        std::memset(&sp, 0, sizeof sp);
        sp.sched_priority = priority_;
        pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp);
    }
    int wakes = 0;
    while (!quit_.load(std::memory_order_relaxed)) {
        const long id = id_.load(std::memory_order_acquire);
        const uint64_t deadline = deadline_.load(std::memory_order_relaxed);
        const uint64_t now = nowNs();
        if (id >= 0 && id_.load(std::memory_order_acquire) == id && now >= deadline) {
            // The callback under way is overdue.
            if (!full_.load()) lookThrough(id);
            while (!quit_.load(std::memory_order_relaxed) && id_.load(std::memory_order_acquire) == id) sleepUntil(nowNs() + 200000);
            continue;
        }
        // Now and then, a look to compare a stall's first look with.
        if (!full_.load() && ++wakes >= kBaselineEvery) {
            wakes = 0;
            snap(spare_);
            std::swap(spare_, snaps_[0]);
        }
        // Sleep until the callback under way ought to be over, or, between callbacks, until
        // the next one ought to be.
        uint64_t until = id >= 0 ? deadline : lastDeadline_.load(std::memory_order_relaxed) + periodNs_;
        const uint64_t at = nowNs();
        if (until <= at) until = at + periodNs_;
        if (until > at + 4 * periodNs_) until = at + 4 * periodNs_;
        sleepUntil(until);
    }
}

void BenchWatch::print(const char* prefix, uint64_t zeroNs) const {
    const char* p = text_.data();
    const double shift = ((double)textZero_ - (double)zeroNs) * 1e-6;
    while (*p) {
        const char* e = std::strchr(p, '\n');
        if (!e) e = p + std::strlen(p);
        // "look +X ms:" lines were timed from the first look; show them from `zeroNs`.
        double at = 0.0;
        int used = 0;
        if (std::sscanf(p, "look +%lf ms:%n", &at, &used) == 1 && used > 0)
            std::printf("%slook %+.2f ms:%.*s\n", prefix, at + shift, (int)(e - p) - used, p + used);
        else
            std::printf("%s%.*s\n", prefix, (int)(e - p), p);
        p = *e ? e + 1 : e;
    }
    std::printf("%sinterrupts counted between looks, a count per processor (0/1/2/3):\n", prefix);
    char line[2048];
    for (int i = 1; i < snapCount_; ++i) {
        const Snap& a = snaps_[(size_t)i - 1];
        const Snap& b = snaps_[(size_t)i];
        const double from = ((double)a.at - (double)zeroNs) * 1e-6, to = ((double)b.at - (double)zeroNs) * 1e-6;
        appendChanges(line, sizeof line, a.irq.data(), b.irq.data());
        std::printf("%s  %+9.2f to %+7.2f ms: %s\n", prefix, from, to, line);
        appendChanges(line, sizeof line, a.soft.data(), b.soft.data());
        std::printf("%s  %30s %s\n", prefix, "soft:", line);
    }
}

#else   // not Linux

BenchWatch::BenchWatch() {}
BenchWatch::~BenchWatch() {}
bool BenchWatch::start(int, int, uint64_t, bool) { return false; }
void BenchWatch::stop() {}
void BenchWatch::arm(long, uint64_t) {}
void BenchWatch::disarm() {}
void BenchWatch::release() {}
void BenchWatch::print(const char*, uint64_t) const {}
void BenchWatch::run() {}
void BenchWatch::lookThrough(long) {}
void BenchWatch::snap(Snap&) {}
void BenchWatch::lookOwnThreads(uint64_t) {}
void BenchWatch::lookBusyTasks() {}
void BenchWatch::add(const char*, ...) {}

#endif

}  // namespace nr
