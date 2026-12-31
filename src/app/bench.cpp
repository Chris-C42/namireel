// SPDX-License-Identifier: GPL-3.0-or-later
// See bench.h.
#include "app/bench.h"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <thread>

#if defined(__linux__)
#include <pthread.h>
#include <sched.h>
#include <semaphore.h>
#include <sys/mman.h>
#include <time.h>
#ifndef MCL_ONFAULT
#define MCL_ONFAULT 4   // Linux 4.4 and later; older C libraries lack the name
#endif
#endif

#include "app/bench_watch.h"
#include "audio/engine.h"
#include "audio/heavy_tape.h"
#include "audio/machine.h"
#include "audio/snapshot.h"
#include "core/cpu_list.h"
#include "dsp/denormal.h"
#include "engines/inst/sample_library.h"
#include "engines/registry.h"
#include "model/document.h"
#include "model/fs.h"
#include "model/project_io.h"
#include "model/toy.h"

namespace nr {

namespace {

struct BenchOptions {
    std::string tape;
    int threads = 1;
    bool always = true;
    double seconds = 20.0;
    double warm = 2.0;
    int period = 256;
    bool paced = false;
    int periods = 3;
    int priority = 50;
    int cpu = -1;
    int chordTrack = -1;   // 0-based; -1: none
    int arpTrack = -1;
    bool stopped = false;
    bool profile = false;
    // --trace: explain stalls (see bench.h).
    bool trace = false;
    bool witness = true;
    bool witnessScan = false;
    int witnessCpu = -2;       // -2: a processor the render threads do not use (else the last); -1: any
    double stallMs = 3.5;      // a callback longer than this is a stall
    double lateMs = 2.0;       // ... and so is the audio thread waking this late
    int stallReports = 6;      // print this many, count the rest
    // How the render threads share their processors (audio/render_pool.h, PoolTuning).
    std::string tuning;        // "" (as the app runs on this kind of machine), "legacy", "neighbourly"
    int spinUs = -1, stretchUs = -1, easeUs = -1, breathUs = -1;   // -1: as the tuning has it
    std::string cpus;          // "": as the tuning has it; "any"; or a list like 1-3 or 1,2,3
    // The imitation sound device's interrupt (see bench.h).
    int deviceCpu = -1;        // -1: none; the audio thread sleeps on its own clock
    double ownTimerMs = -1.0;  // with deviceCpu: the audio thread also wakes by itself this long after it was due; < 0: never
};

bool parseInt(const std::string& s, int lo, int hi, int& out) {
    if (s.empty()) return false;
    char* end = nullptr;
    const long v = std::strtol(s.c_str(), &end, 10);
    if (!end || *end != '\0' || v < lo || v > hi) return false;
    out = (int)v;
    return true;
}

bool parseSeconds(const std::string& s, double lo, double& out) {
    if (s.empty()) return false;
    char* end = nullptr;
    const double v = std::strtod(s.c_str(), &end);
    if (!end || *end != '\0' || !(v >= lo) || v > 3600.0) return false;
    out = v;
    return true;
}

bool parse(const std::vector<std::string>& args, BenchOptions& o, std::string& error) {
    for (size_t i = 0; i < args.size(); ++i) {
        const std::string& a = args[i];
        int* number = nullptr;
        int lo = 0, hi = 0;
        double* secs = nullptr;
        double secsLo = 0.0;
        if (a == "--threads") { number = &o.threads; lo = 1; hi = PoolStats::kMaxThreads; }
        else if (a == "--period") { number = &o.period; lo = 16; hi = 8192; }
        else if (a == "--periods") { number = &o.periods; lo = 2; hi = 16; }
        else if (a == "--priority") { number = &o.priority; lo = 0; hi = 99; }
        else if (a == "--cpu") { number = &o.cpu; lo = 0; hi = 63; }
        else if (a == "--chord") { number = &o.chordTrack; lo = 1; hi = kTracks; }
        else if (a == "--arp") { number = &o.arpTrack; lo = 1; hi = kTracks; }
        else if (a == "--seconds") { secs = &o.seconds; secsLo = 0.1; }
        else if (a == "--warm") { secs = &o.warm; secsLo = 0.0; }
        else if (a == "--stall-ms") { secs = &o.stallMs; secsLo = 0.1; }
        else if (a == "--late-ms") { secs = &o.lateMs; secsLo = 0.1; }
        else if (a == "--stall-reports") { number = &o.stallReports; lo = 0; hi = 1000; }
        else if (a == "--witness-cpu") { number = &o.witnessCpu; lo = -1; hi = 63; }
        else if (a == "--spin-us") { number = &o.spinUs; lo = 0; hi = 100000; }
        else if (a == "--stretch-us") { number = &o.stretchUs; lo = 0; hi = 100000; }
        else if (a == "--ease-us") { number = &o.easeUs; lo = 0; hi = 100000; }
        else if (a == "--breath-us") { number = &o.breathUs; lo = 1; hi = 10000; }
        else if (a == "--device-cpu") { number = &o.deviceCpu; lo = 0; hi = 63; }
        else if (a == "--own-timer-ms") { secs = &o.ownTimerMs; secsLo = 0.0; }

        if (number || secs) {
            if (i + 1 >= args.size()) {
                error = a + " needs a value";
                return false;
            }
            const std::string& v = args[++i];
            if (number ? !parseInt(v, lo, hi, *number) : !parseSeconds(v, secsLo, *secs)) {
                error = a + " cannot be " + v;
                return false;
            }
            if (number == &o.chordTrack || number == &o.arpTrack) --*number;
        } else if (a == "--auto") {
            o.always = false;
        } else if (a == "--paced") {
            o.paced = true;
        } else if (a == "--stopped") {
            o.stopped = true;
        } else if (a == "--profile") {
            o.profile = true;
        } else if (a == "--trace") {
            o.trace = true;
        } else if (a == "--no-witness") {
            o.witness = false;
        } else if (a == "--witness-scan") {
            o.witnessScan = true;
        } else if (a == "--tuning" || a == "--cpus") {
            if (i + 1 >= args.size()) {
                error = a + " needs a value";
                return false;
            }
            const std::string& v = args[++i];
            uint64_t mask = 0;
            if (a == "--tuning" && (v == "legacy" || v == "neighbourly")) o.tuning = v;
            else if (a == "--cpus" && parseCpuList(v, mask)) o.cpus = v;
            else {
                error = a + " cannot be " + v;
                return false;
            }
        } else if (!a.empty() && a[0] != '-' && o.tape.empty()) {
            o.tape = a;
        } else {
            error = "unknown benchmark option: " + a;
            return false;
        }
    }
    if (o.tape.empty()) {
        error = "--bench needs a tape folder, or the word synthetic";
        return false;
    }
    return true;
}

inline uint64_t fnv(uint64_t h, const void* data, size_t bytes) {
    const unsigned char* p = static_cast<const unsigned char*>(data);
    for (size_t i = 0; i < bytes; ++i) {
        h ^= p[i];
        h *= 1099511628211ull;
    }
    return h;
}

void sleepUntilNs(uint64_t when) {
#if defined(__linux__)
    // nowNs() is the steady clock, which is CLOCK_MONOTONIC here.
    timespec ts;
    ts.tv_sec = (time_t)(when / 1000000000ull);
    ts.tv_nsec = (long)(when % 1000000000ull);
    while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, nullptr) != 0) {}
#else
    const uint64_t now = nowNs();
    if (when > now) std::this_thread::sleep_for(std::chrono::nanoseconds(when - now));
#endif
}

double processCpuSeconds() {
#if defined(__linux__)
    timespec ts;
    if (clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &ts) == 0) return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
#endif
    return 0.0;
}

// The CPU's clock right now, in kHz; 0 where the system does not say. Reading only.
long cpuKhz() {
    static const char* const kPaths[2] = {"/sys/devices/system/cpu/cpufreq/policy0/scaling_cur_freq",
                                          "/sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq"};
    for (const char* path : kPaths) {
        if (std::FILE* f = std::fopen(path, "r")) {
            long v = 0;
            const int got = std::fscanf(f, "%ld", &v);
            std::fclose(f);
            if (got == 1 && v > 0) return v;
        }
    }
    return 0;
}

// Seven-note chords for the live hand, around middle C.
const int kLiveChords[4][7] = {{45, 52, 55, 60, 64, 67, 71},
                               {41, 48, 53, 57, 60, 64, 69},
                               {48, 52, 55, 59, 62, 64, 69},
                               {43, 50, 53, 57, 59, 62, 67}};

// What the measuring thread and the main thread share.
struct Run {
    const BenchOptions& o;
    AudioEngine& engine;
    int64_t barFrames = 96000;

    std::vector<uint32_t> ns;         // each measured callback
    std::vector<float> buffer;
    uint64_t hash = 1469598103934665603ull;
    float peak = 0.f;
    int underruns = 0;
    uint64_t lateSum = 0, lateMax = 0;   // how late the thread woke, against when it asked to
    long wakes = 0;
    double cpuSeconds = 0.0;
    double wallSeconds = 0.0;
    std::string threadInfo;
    std::atomic<bool> measuring{false}, done{false};

    // --trace: a stall the audio thread has seen and the main thread has yet to print.
    BenchWatch* watch = nullptr;         // the witness; null without one
    uint64_t stallNs = 0, lateNs = 0;
    std::atomic<int> stallKind{0};       // 1: a long callback; 2: a late wake-up; 0: none waiting
    long stallId = 0;
    uint64_t stallBegan = 0, stallTook = 0;
    std::atomic<long> stalls{0}, lateWakes{0};

    // Where the audio thread is kept, and what a short sleep costs it.
    uint64_t cpus = 0;
    double breathCostUs = 0.0;
    uint32_t breathNs = 50000;

    // --device-cpu: the imitation device's interrupt, a thread kept to one processor that
    // wakes the audio thread when the device has room.
#if defined(__linux__)
    sem_t deviceRoom, deviceArmed;
#endif
    std::thread deviceThread;
    std::atomic<uint64_t> deviceWhen{0};
    std::atomic<bool> deviceQuit{false};
    long ownTimerWakes = 0;              // times the audio thread's own clock woke it first

    Run(const BenchOptions& options, AudioEngine& e) : o(options), engine(e) {}

    // Audio thread: a callback, or the sleep before one, went on too long. Freezes the render
    // threads' trace and leaves the rest to the main thread.
    void noteStall(int kind, long id, uint64_t began, uint64_t took) {
        (kind == 1 ? stalls : lateWakes).fetch_add(1);
        if (stallKind.load() != 0) return;   // the one before has not been printed yet
        engine.setPoolTrace(false);
        stallId = id;
        stallBegan = began;
        stallTook = took;
        stallKind.store(kind);
    }

#if defined(__linux__)
    void deviceMain() {
        pthread_setname_np(pthread_self(), "nr-device");
        cpu_set_t set;
        CPU_ZERO(&set);
        CPU_SET(o.deviceCpu, &set);
        pthread_setaffinity_np(pthread_self(), sizeof set, &set);
        if (o.paced && o.priority > 0) {
            // An interrupt comes before any thread: well above the audio thread.
            sched_param sp;
            std::memset(&sp, 0, sizeof sp);
            sp.sched_priority = std::min(o.priority + 40, 98);
            pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp);
        }
        for (;;) {
            while (sem_wait(&deviceArmed) != 0) {}
            if (deviceQuit.load()) return;
            sleepUntilNs(deviceWhen.load());
            sem_post(&deviceRoom);
        }
    }

    // Audio thread: sleeps until the device has room at `when`. Returns when it woke.
    uint64_t waitForRoom(uint64_t when) {
        if (o.deviceCpu < 0) {
            sleepUntilNs(when);
            return nowNs();
        }
        while (sem_trywait(&deviceRoom) == 0) {}   // a wake-up that came after its time
        deviceWhen.store(when);
        sem_post(&deviceArmed);
        if (o.ownTimerMs < 0.0) {
            while (sem_wait(&deviceRoom) != 0) {}
            return nowNs();
        }
        // Either the device's wake-up or this thread's own clock, a little after it was due.
        timespec ts;
        clock_gettime(CLOCK_REALTIME, &ts);
        const uint64_t now = nowNs();
        const uint64_t due = when + (uint64_t)(o.ownTimerMs * 1e6);
        uint64_t real = (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec + (due > now ? due - now : 0);
        ts.tv_sec = (time_t)(real / 1000000000ull);
        ts.tv_nsec = (long)(real % 1000000000ull);
        for (;;) {
            if (sem_timedwait(&deviceRoom, &ts) == 0) break;
            if (errno == ETIMEDOUT) {
                ++ownTimerWakes;
                break;
            }
        }
        return nowNs();
    }
#else
    uint64_t waitForRoom(uint64_t when) {
        sleepUntilNs(when);
        return nowNs();
    }
#endif

    // The live hand: called before each period, by its number, so a run always sends the
    // same notes at the same frames.
    void play(long period) {
        const int64_t at = (int64_t)period * o.period;
        const int64_t bar = at / barFrames;
        const bool barStarts = period == 0 || (at - o.period) / barFrames != bar;
        if (!barStarts) return;
        const int* now = kLiveChords[bar & 3];
        if (o.chordTrack >= 0) {
            if (period > 0) {
                const int* before = kLiveChords[(bar + 3) & 3];
                for (int i = 0; i < 7; ++i) engine.noteOff(o.chordTrack, before[i]);
            }
            for (int i = 0; i < 7; ++i) engine.noteOn(o.chordTrack, now[i], 0.8f);
        }
        if (o.arpTrack >= 0) {
            if (period == 0) {
                PerformSettings s;
                s.arp = ArpMode::UpDown;
                s.arpRate = 3;        // sixteenths
                s.arpOctaves = 2;
                s.arpGate = 100;
                engine.setPerform(o.arpTrack, s);
            }
            int notes[7];
            for (int i = 0; i < 7; ++i) notes[i] = now[i] + 12;
            engine.performNotes(o.arpTrack, notes, 7, 0.8f, true);
        }
    }

    void setUpThread() {
        enableFlushToZero();
        char info[160] = "normal priority";
#if defined(__linux__)
        pthread_setname_np(pthread_self(), "nr-audio");
        if (o.paced && o.priority > 0) {
            sched_param sp;
            std::memset(&sp, 0, sizeof sp);
            sp.sched_priority = o.priority;
            const int rc = pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp);
            if (rc == 0) std::snprintf(info, sizeof info, "SCHED_FIFO priority %d", o.priority);
            else std::snprintf(info, sizeof info, "normal priority (SCHED_FIFO %d refused: %s)", o.priority, std::strerror(rc));
        }
        threadInfo = info;
        if (o.cpu >= 0) {
            cpu_set_t set;
            CPU_ZERO(&set);
            CPU_SET(o.cpu, &set);
            const int rc = pthread_setaffinity_np(pthread_self(), sizeof set, &set);
            char b[64];
            if (rc == 0) std::snprintf(b, sizeof b, " on CPU %d", o.cpu);
            else std::snprintf(b, sizeof b, " (CPU %d refused)", o.cpu);
            threadInfo += b;
        } else if (cpus != 0) {
            threadInfo += RenderPool::keepThisThreadTo(cpus) ? " kept to processors " + cpuListText(cpus)
                                                             : " (processors " + cpuListText(cpus) + " refused)";
        }
        if (o.paced) {
            const bool locked = mlockall(MCL_CURRENT | MCL_FUTURE | MCL_ONFAULT) == 0 || mlockall(MCL_CURRENT | MCL_FUTURE) == 0;
            threadInfo += locked ? ", memory locked" : ", memory not locked";
        }
#else
        threadInfo = info;
#endif
    }

    void audioMain() {
        setUpThread();
        {
            // What one of the pool's short sleeps really costs this thread here.
#if defined(__linux__)
            timespec ts;
            ts.tv_sec = 0;
            ts.tv_nsec = (long)breathNs;
#endif
            const uint64_t t = nowNs();
            for (int i = 0; i < 50; ++i) {
#if defined(__linux__)
                clock_nanosleep(CLOCK_MONOTONIC, 0, &ts, nullptr);
#else
                std::this_thread::yield();
#endif
            }
            breathCostUs = (double)(nowNs() - t) * 1e-3 / 50.0;
        }
        const long warmPeriods = (long)std::ceil(o.warm * kSampleRate / o.period);
        const long measured = (long)ns.size();
        const uint64_t periodNs = (uint64_t)((double)o.period * 1e9 / kSampleRate);
        const int64_t capacity = (int64_t)o.period * o.periods;

        // The imitation of the sound device: frames written since the stream last started,
        // and when it started. It starts once the buffer is full, as the ALSA output does.
        bool running = false;
        int64_t written = 0;
        uint64_t startedAt = 0;

        double cpuBegan = 0.0;
        uint64_t wallBegan = 0;
        for (long p = 0; p < warmPeriods + measured; ++p) {
            if (p == warmPeriods) {
                measuring.store(true);
                cpuBegan = processCpuSeconds();
                wallBegan = nowNs();
            }
            play(p);
            const uint64_t t0 = nowNs();
            if (watch) watch->arm(p, t0 + stallNs);
            engine.render(buffer.data(), o.period, nullptr);
            const uint64_t t1 = nowNs();
            if (watch) watch->disarm();
            if (p >= warmPeriods) ns[(size_t)(p - warmPeriods)] = (uint32_t)std::min<uint64_t>(t1 - t0, 0xffffffffu);
            if (o.trace && t1 - t0 > stallNs) noteStall(1, p, t0, t1 - t0);

            hash = fnv(hash, buffer.data(), buffer.size() * sizeof(float));
            for (float v : buffer) {
                const float a = std::fabs(v);
                if (a > peak) peak = a;
            }
            if (!o.paced) continue;

            // Hand the period to the device.
            uint64_t now = nowNs();
            if (running) {
                const int64_t playedNow = (int64_t)((double)(now - startedAt) * kSampleRate / 1e9);
                if (playedNow > written) {
                    // It ran dry before this period arrived: an underrun. The stream stops,
                    // is prepared again, and restarts when the buffer has been refilled.
                    if (p >= warmPeriods) ++underruns;
                    running = false;
                    written = 0;
                } else if (written + o.period - playedNow > capacity) {
                    // No room yet: sleep until enough has played.
                    const int64_t need = written + o.period - capacity;
                    const uint64_t when = startedAt + (uint64_t)((double)need * 1e9 / kSampleRate);
                    now = waitForRoom(when);
                    if (p >= warmPeriods && now > when + lateNs) {
                        if (o.trace) noteStall(2, p + 1, when, now - when);
                        else lateWakes.fetch_add(1);
                    }
                    if (p >= warmPeriods && now > when) {
                        lateSum += now - when;
                        if (now - when > lateMax) lateMax = now - when;
                        ++wakes;
                    }
                }
            }
            written += o.period;
            if (!running && written >= capacity) {
                running = true;
                startedAt = now;
            }
        }
        (void)periodNs;
        cpuSeconds = processCpuSeconds() - cpuBegan;
        wallSeconds = (double)(nowNs() - wallBegan) * 1e-9;
#if defined(__linux__)
        if (o.deviceCpu >= 0) {
            deviceQuit.store(true);
            sem_post(&deviceArmed);
        }
#endif
        done.store(true);
    }
};

// ---- --trace: the report of one stall ----

const char* traceText(const PoolTraceEvent& e, char* buf, size_t size) {
    switch (e.what) {
    case PoolTraceEvent::CallbackBegin: std::snprintf(buf, size, "callback begins, %d workers woken", e.arg); break;
    case PoolTraceEvent::CallbackEnd: std::snprintf(buf, size, "callback ends"); break;
    case PoolTraceEvent::Block: std::snprintf(buf, size, "puts %d tracks on the board", e.arg); break;
    case PoolTraceEvent::WaitBegin: std::snprintf(buf, size, "its own tracks are done; waits for %d", e.arg); break;
    case PoolTraceEvent::Waiting: std::snprintf(buf, size, "still waiting for %d", e.arg); break;
    case PoolTraceEvent::WaitEnd: std::snprintf(buf, size, "the wait is over"); break;
    case PoolTraceEvent::TrackBegin: std::snprintf(buf, size, "takes track %d", e.arg + 1); break;
    case PoolTraceEvent::TrackEnd: std::snprintf(buf, size, "track %d done", e.arg + 1); break;
    case PoolTraceEvent::Woke: std::snprintf(buf, size, "awake, %d us after it was posted", e.arg); break;
    case PoolTraceEvent::Idle: std::snprintf(buf, size, "nothing to take; looking on"); break;
    case PoolTraceEvent::GaveUp: std::snprintf(buf, size, "has looked on long enough"); break;
    case PoolTraceEvent::Sleeping: std::snprintf(buf, size, e.arg ? "sleeps until the next block" : "sleeps (the callback is over)"); break;
    case PoolTraceEvent::Breath: std::snprintf(buf, size, "takes a short sleep after %d us of work", e.arg); break;
    default: std::snprintf(buf, size, "?"); break;
    }
    return buf;
}

// Prints one stall: what the witness saw, then what every render thread did from a period
// and a half before the stall to its end, in time order.
void printStall(const Run& run, const PoolTrace& trace, long number, double periodMs) {
    const bool callback = run.stallKind.load() == 1;
    std::printf("bench: stall %ld: %s %ld %s %.3f ms; it %s at %.6f s on the monotonic clock\n", number,
                callback ? "callback" : "the audio thread, due for callback", run.stallId, callback ? "took" : "woke late by",
                (double)run.stallTook * 1e-6, callback ? "began" : "was due", (double)run.stallBegan * 1e-9);
    if (run.watch) {
        if (run.watch->taken() && run.watch->takenId() == run.stallId) {
            std::printf("bench: stall %ld: the witness first looked %.2f ms into it (times below from the callback's start):\n", number,
                        ((double)run.watch->takenAtNs() - (double)run.stallBegan) * 1e-6);
            run.watch->print("bench:   ", run.stallBegan);
        } else {
            std::printf("bench: stall %ld: the witness did not look at it\n", number);
        }
    }
    struct Line {
        uint64_t ns;
        int thread;
        const PoolTraceEvent* e;
        double away;   // ms the thread was not running since its entry before; < 0: unknown
        double span;
    };
    std::vector<Line> lines;
    const uint64_t from = run.stallBegan - (uint64_t)(1.5 * periodMs * 1e6);
    const uint64_t to = run.stallBegan + run.stallTook + 2000000;
    for (int t = 0; t < trace.threads; ++t) {
        for (int i = 0; i < trace.count[t]; ++i) {
            const PoolTraceEvent& e = trace.events[t][i];
            if (e.ns < from || e.ns > to) continue;
            Line l{e.ns, t, &e, -1.0, 0.0};
            if (i > 0) {
                const PoolTraceEvent& b = trace.events[t][i - 1];
                l.span = (double)(e.ns - b.ns) * 1e-6;
                l.away = l.span - (double)(e.cpuNs - b.cpuNs) * 1e-6;
            }
            lines.push_back(l);
        }
    }
    std::sort(lines.begin(), lines.end(), [](const Line& a, const Line& b) { return a.ns < b.ns; });
    std::printf("bench: stall %ld: the render threads (ms from %s; thread ids:", number, callback ? "the callback's start" : "when it was due");
    for (int t = 0; t < trace.threads; ++t) std::printf(" %s %d", t == 0 ? "audio" : "worker", trace.tid[t]);
    std::printf("):\n");
    for (const Line& l : lines) {
        char what[96], who[16];
        if (l.thread == 0) std::snprintf(who, sizeof who, "audio");
        else std::snprintf(who, sizeof who, "worker %d", l.thread);
        const double at = ((double)l.ns - (double)run.stallBegan) * 1e-6;
        std::printf("bench:   %+9.3f  %-8s cpu %d  %s", at, who, (int)l.e->cpu, traceText(*l.e, what, sizeof what));
        const bool slept = l.e->what == PoolTraceEvent::Woke;
        if (l.away > 0.15 && !slept)
            std::printf("   [off the processor %.2f of the %.2f ms since its last entry]", l.away, l.span);
        else if (l.span > 2.0 && l.away >= 0.0 && !slept)
            std::printf("   [on a processor for %.2f of the %.2f ms since its last entry]", l.span - l.away, l.span);
        std::printf("\n");
    }
    std::fflush(stdout);
}

// A hash as sixteen hex digits, without the 64-bit printf formats some C libraries lack.
std::string hex64(uint64_t h) {
    char buf[20];
    std::snprintf(buf, sizeof buf, "%08lx%08lx", (unsigned long)(h >> 32), (unsigned long)(h & 0xffffffffu));
    return buf;
}

const char* shortId(const std::string& id) {
    if (id.empty()) return "-";
    const size_t dot = id.find('.');
    return id.c_str() + (dot == std::string::npos ? 0 : dot + 1);
}

// ---- --bench hashes ----

// A module's parameters for variant 0 (its defaults), 1, or 2: every continuous one somewhere
// else in its range, every selector on another position.
void variantParams(const ModuleInfo& info, int variant, ModuleState& m) {
    m.id = info.id;
    defaultParams(info, m.params.data());
    if (variant == 0) return;
    for (int i = 0; i < kParamsPerModule; ++i) {
        const ParamInfo* p = paramAt(info, i);
        if (!p) continue;
        if (p->curve == ParamCurve::Stepped) {
            const int steps = p->steps > 1 ? p->steps : 2;
            m.params[(size_t)i] = (float)((i + variant) % steps) / (float)(steps - 1);
        } else {
            const double v = 0.173 * (double)(i + 1) * (double)(2 * variant + 1) + 0.29 * (double)variant;
            m.params[(size_t)i] = (float)(v - std::floor(v));
        }
    }
}

Project phraseProject(const ModuleRegistry& registry, const char* instrumentId, bool drum) {
    Project p;
    auto arr = std::make_shared<Arrangement>();
    auto lane = std::make_shared<TrackLane>();
    auto clip = std::make_shared<Clip>();
    clip->id = p.nextId++;
    clip->start = 0;
    clip->length = 2 * 4 * kPPQ;
    auto add = [&](int start, int length, int pitch, int velocity) {
        Note n;
        n.start = start;
        n.length = length;
        n.pitch = (uint8_t)pitch;
        n.velocity = (uint8_t)velocity;
        clip->notes.push_back(n);
    };
    if (drum) {
        for (int i = 0; i < 32; ++i) add(i * (kPPQ / 4), kPPQ / 4, 36 + (i * 5) % 16, 70 + (i * 13) % 50);
    } else {
        static const int chord[4] = {48, 55, 60, 64};
        static const int seven[7] = {45, 52, 55, 60, 64, 67, 71};
        for (int k = 0; k < 4; ++k) add(0, 1800, chord[k], 90 + 5 * k);
        for (int i = 4; i < 8; ++i) add(i * (kPPQ / 2), kPPQ / 2 - 30, 60 + (i * 7) % 13, 100);
        for (int k = 0; k < 7; ++k) add(4 * kPPQ, 3 * kPPQ, seven[k], 80 + 4 * k);
        add(7 * kPPQ + kPPQ / 2, kPPQ / 2, 79, 110);
    }
    lane->clips.push_back(clip);
    for (int t = 0; t < kTracks; ++t) arr->tracks[(size_t)t] = t == 0 ? lane : std::make_shared<TrackLane>();
    p.arrangement = arr;
    if (const ModuleInfo* info = registry.find(instrumentId)) variantParams(*info, 0, p.sounds[0].instrument);
    return p;
}

int runHashes(const ModuleRegistry& registry) {
    const int64_t frames = 5 * kSampleRate;   // two bars at 120 bpm and a second of tail
    uint64_t all = 1469598103934665603ull;
    int count = 0;
    std::vector<float> out;
    TakeStore noTakes;
    auto render = [&](const char* kind, const char* id, int variant, const Project& p, const TakeStore& takes) {
        const uint64_t began = nowNs();
        renderMix(p, takes, registry, 0, frames, out);
        const uint64_t h = fnv(1469598103934665603ull, out.data(), out.size() * sizeof(float));
        float peak = 0.f;
        for (float v : out) peak = std::max(peak, std::fabs(v));
        all = fnv(all, &h, sizeof h);
        ++count;
        std::printf("hash: %-10s %-16s %d  %s  peak %.4f\n", kind, id, variant, hex64(h).c_str(), (double)peak);
        std::fflush(stdout);
        // Rest for as long again and half, so a run of these never looks like full load.
        std::this_thread::sleep_for(std::chrono::nanoseconds((nowNs() - began) * 3 / 2));
    };

    for (ModuleKind kind : {ModuleKind::Synth, ModuleKind::Drum}) {
        for (int i = 0; i < registry.count(kind); ++i) {
            const ModuleInfo& info = *registry.at(kind, i);
            for (int v = 0; v < 3; ++v) {
                Project p = phraseProject(registry, info.id, kind == ModuleKind::Drum);
                variantParams(info, v, p.sounds[0].instrument);
                render("instrument", info.id, v, p, noTakes);
            }
        }
    }
    for (int i = 0; i < registry.count(ModuleKind::Effect); ++i) {
        const ModuleInfo& info = *registry.at(ModuleKind::Effect, i);
        for (int v = 0; v < 3; ++v) {
            Project p = phraseProject(registry, "nami.tide", false);
            variantParams(info, v, p.sounds[0].fx[0]);
            render("effect", info.id, v, p, noTakes);
        }
    }
    for (int i = 0; i < registry.count(ModuleKind::Mod); ++i) {
        const ModuleInfo& info = *registry.at(ModuleKind::Mod, i);
        for (int v = 0; v < 3; ++v) {
            Project p = phraseProject(registry, "nami.tide", false);
            variantParams(info, v, p.sounds[0].mod);
            int given = 0;
            if (const ModuleInfo* tide = registry.find("nami.tide")) {
                for (int k = 0; k < kParamsPerModule && given < 3; ++k) {
                    const ParamInfo* pi = paramAt(*tide, k);
                    if (pi && pi->curve != ParamCurve::Stepped) p.sounds[0].instrument.depth[(size_t)k] = given++ % 2 ? -0.35f : 0.4f;
                }
            }
            render("source", info.id, v, p, noTakes);
        }
    }
    // The machines: a tape of notes and printed audio on each, and a print through its record stage.
    for (int i = 0; i < machineCount(); ++i) {
        const MachineSpec& spec = machineAt(i);
        TakeStore takes;
        Project p = phraseProject(registry, "nami.tide", false);
        {
            auto arr = std::make_shared<Arrangement>(*p.arrangement);
            arr->machine = spec.id;
            std::vector<int16_t> pcm((size_t)kSampleRate * 2 * 2);
            for (int64_t f = 0; f < 2 * kSampleRate; ++f) {
                const double t = (double)f / kSampleRate;
                const double env = 0.3 * std::exp(-std::fmod(t, 0.5) * 6.0);
                pcm[(size_t)f * 2] = (int16_t)std::lround(32767.0 * env * std::sin(6.283185307179586 * 330.0 * t));
                pcm[(size_t)f * 2 + 1] = (int16_t)std::lround(32767.0 * env * std::sin(6.283185307179586 * 441.0 * t + 0.4));
            }
            auto lane = std::make_shared<TrackLane>();
            Region r;
            r.id = p.nextId++;
            r.take = takes.add(std::move(pcm));
            r.start = 12000;
            r.length = 2 * kSampleRate;
            lane->regions.push_back(r);
            arr->tracks[1] = lane;
            p.arrangement = arr;
        }
        render("machine", spec.id, 0, p, takes);
        const uint64_t began = nowNs();
        TakeStore printed;
        const TakeId id = printRange(p, takes, registry, 0, 0, 2 * 4 * kPPQ, printed);
        const TakePtr take = printed.get(id);
        const uint64_t h = take ? fnv(1469598103934665603ull, take->pcm.data(), take->pcm.size() * sizeof(int16_t)) : 0;
        all = fnv(all, &h, sizeof h);
        ++count;
        std::printf("hash: %-10s %-16s %d  %s\n", "print", spec.id, 0, hex64(h).c_str());
        std::fflush(stdout);
        std::this_thread::sleep_for(std::chrono::nanoseconds((nowNs() - began) * 3 / 2));
    }
    std::printf("hash: all %d renders: %s\n", count, hex64(all).c_str());
    // Lines added since, after the sum so that it stays what it was.
    for (int v = 0; v < 3; ++v) {
        // The phrase following the chord lane, in both modes, and a pattern of it (wave 12).
        Project p = phraseProject(registry, "nami.tide", false);
        auto arr = std::make_shared<Arrangement>(*p.arrangement);
        auto lane = std::make_shared<TrackLane>(*arr->tracks[0]);
        auto clip = std::make_shared<Clip>(*lane->clips[0]);
        clip->follow = v == 1 ? FollowMode::Root : FollowMode::Close;
        if (v == 2) {
            clip->steps = 8;
            clip->loopLength = 2 * kPPQ;
            clip->notes.clear();
            for (int i = 0; i < 8; ++i) {
                Note n;
                n.start = i * (kPPQ / 4);
                n.pitch = uint8_t(48 + (i * 5) % 13);
                n.ratchet = uint8_t(i == 5 ? 3 : 1);
                n.chance = uint8_t(i == 3 ? 60 : 100);
                clip->notes.push_back(n);
            }
        }
        lane->clips[0] = clip;
        arr->tracks[0] = lane;
        static const int degrees[4] = {5, 3, 0, 1};
        for (int i = 0; i < 4; ++i) {
            ChordEvent e;
            e.start = int64_t(i) * 2 * kPPQ;
            e.length = 2 * kPPQ;
            e.chord.degree = int8_t(degrees[i]);
            if (i == 3) e.chord.quality = 1;   // D major, borrowed
            if (i == 2) e.chord.nudge[1] = 1;
            arr->chords.push_back(e);
        }
        p.arrangement = arr;
        render("follow", v == 1 ? "root" : (v == 2 ? "pattern" : "close"), 0, p, noTakes);
    }
    std::fflush(stdout);
    // Wave 12, after the total so that it stays the same: each toy over two chords on a synth, and on drums.
    for (int k = 0; k < kToyKinds; ++k) {
        for (int v = 0; v < 2; ++v) {
            Project p = phraseProject(registry, v == 0 ? "nami.tide" : "nami.shingle", v == 1);
            auto arr = std::make_shared<Arrangement>(*p.arrangement);
            ChordEvent e;
            e.length = 4 * kPPQ;
            arr->chords.push_back(e);
            e.start = e.length;
            e.chord.degree = 5;
            arr->chords.push_back(e);
            Clip c = *arr->tracks[0]->clips[0];
            c.notes.clear();
            c.loopLength = 4 * kPPQ;
            Toy t = newToy(ToyKind(k), 12);
            t.vary = true;
            c.toy = std::make_shared<const Toy>(t);
            auto lane = std::make_shared<TrackLane>();
            lane->clips.push_back(std::make_shared<const Clip>(c));
            arr->tracks[0] = lane;
            p.arrangement = arr;
            render("toy", toyKindId(ToyKind(k)), v, p, noTakes);
        }
    }
    return 0;
}

}  // namespace

int runBench(const AppConfig& config, const std::vector<std::string>& args) {
    BenchOptions o;
    std::string error;
    if (!parse(args, o, error)) {
        std::fprintf(stderr, "namireel: %s\n", error.c_str());
        return 2;
    }

    ModuleRegistry registry;
    registerBuiltinModules(registry);
    // The sampler's sounds, if they are beside the program. Nothing is ever written.
    if (!config.assetDir.empty()) sampleLibrary().loadFolder(fs::join(config.assetDir, "samples"));
    if (o.tape == "hashes") {
        enableFlushToZero();   // as the audio thread has it
        return runHashes(registry);
    }
    // A tape plays its sample kits from the shipped kit folders, as in the app, which loads
    // them after the loose samples (app_core.cpp, loadSamples). Without them a kit's pads were
    // silent here. Not before the hashes above, whose default kit stays as it always was.
    if (!config.assetDir.empty()) {
        sampleLibrary().loadUnslotted(fs::join(config.assetDir, "textures"), true);
        sampleLibrary().loadKits(fs::join(config.assetDir, "samples"), true);
    }

    Document doc;
    Project synthetic;
    TakeStore syntheticTakes;
    const bool isSynthetic = o.tape == "synthetic";
    if (isSynthetic) {
        synthetic = makeHeavyTape(registry, syntheticTakes);
    } else {
        std::string warnings;
        if (!loadProject(o.tape, doc, &error, &warnings)) {
            std::fprintf(stderr, "namireel: cannot open the tape %s: %s\n", o.tape.c_str(), error.c_str());
            return 1;
        }
        if (!warnings.empty()) std::fprintf(stderr, "namireel: %s", warnings.c_str());
    }
    const Project& project = isSynthetic ? synthetic : doc.project();
    const TakeStore& takes = isSynthetic ? syntheticTakes : doc.takes();
    const Arrangement& arr = *project.arrangement;

    AudioEngine engine(registry);
    const int threads = engine.setThreads(o.threads, o.always ? ThreadUse::Always : ThreadUse::Auto);
    // How the render threads share their processors: as the app has it on this kind of
    // machine, unless the command line says otherwise.
    const bool neighbourly = o.tuning == "neighbourly" || (o.tuning.empty() && config.deviceBuild);
    PoolTuning tuning = neighbourly ? PoolTuning::neighbourly(RenderPool::cpusAwayFromInterrupts(threads)) : PoolTuning();
    if (o.spinUs >= 0) tuning.spinNs = (uint32_t)o.spinUs * 1000u;
    if (o.stretchUs >= 0) tuning.stretchNs = (uint32_t)o.stretchUs * 1000u;
    if (o.easeUs >= 0) tuning.easeNs = (uint32_t)o.easeUs * 1000u;
    if (o.breathUs >= 0) tuning.breathNs = (uint32_t)o.breathUs * 1000u;
    if (!o.cpus.empty()) parseCpuList(o.cpus, tuning.cpus);
    engine.setPoolTuning(tuning);
    engine.setProfiling(o.profile);
    const SnapshotPtr snap = makeSnapshot(project, takes);
    engine.setSnapshot(snap);
    engine.setTapeRate(project.tapeRate);
    engine.locate(snap->loopValid ? snap->loopInFrame : 0);
    if (!o.stopped) engine.play();

    Run run(o, engine);
    run.cpus = tuning.cpus;
    run.breathNs = tuning.breathNs;
    run.barFrames = std::max<int64_t>(1, ticksToFrames(ticksPerBar(arr.sigNum, arr.sigDen), arr.bpm));
    run.ns.assign((size_t)std::max(1.0, std::ceil(o.seconds * kSampleRate / o.period)), 0);
    run.buffer.assign((size_t)o.period * 2, 0.f);

    {
        int clips = 0, regions = 0, sounds = 0;
        for (int t = 0; t < kTracks; ++t) {
            clips += (int)arr.tracks[(size_t)t]->clips.size();
            regions += (int)arr.tracks[(size_t)t]->regions.size();
            if (!project.sounds[(size_t)t].instrument.id.empty()) ++sounds;
        }
        std::printf("bench: tape %s: %d instruments, %d clips, %d regions, %.0f bpm, machine %s, loop %s\n",
                    isSynthetic ? "synthetic" : project.name.c_str(), sounds, clips, regions, arr.bpm, arr.machine.c_str(),
                    snap->loopValid ? "on" : "off");
    }

    // --trace: the render threads keep a trace and a witness waits for a stall.
    BenchWatch watch;
    std::unique_ptr<PoolTrace> trace;
    long reported = 0;
    int unclaimed = 0;
    run.stallNs = (uint64_t)(o.stallMs * 1e6);
    run.lateNs = (uint64_t)(o.lateMs * 1e6);
    if (o.trace) {
        trace.reset(new PoolTrace);
        engine.setPoolTrace(true);
        const int witnessPriority = o.paced && o.priority > 0 ? std::min(o.priority + 10, 98) : 0;
        int witnessCpu = o.witnessCpu;
        if (witnessCpu == -2) {
            // Out of the render threads' way: the witness runs above them, and on a processor
            // of theirs it would hold up the very thread it is watching for as long as it
            // looks (seen on the Brick Pro: a 3.6 ms callback became a 23.8 ms one).
            const int n = (int)std::thread::hardware_concurrency();
            witnessCpu = n - 1;
            for (int c = n - 1; c >= 0 && tuning.cpus != 0; --c) {
                if (!(tuning.cpus & (1ull << c))) {
                    witnessCpu = c;
                    break;
                }
            }
        }
        const uint64_t periodNs = (uint64_t)((double)o.period * 1e9 / kSampleRate);
        if (o.witness && watch.start(witnessPriority, witnessCpu, periodNs, o.witnessScan)) run.watch = &watch;
        std::printf("bench: trace on: a stall is a callback over %.2f ms or a wake-up over %.2f ms late; ", o.stallMs, o.lateMs);
        if (run.watch) std::printf("the witness keeps to processor %d\n", witnessCpu);
        else std::printf("no witness\n");
    }
    std::printf("bench: clock: the run starts at %.3f s on the monotonic clock\n", (double)nowNs() * 1e-9);
#if defined(__linux__)
    if (o.deviceCpu >= 0) {
        sem_init(&run.deviceRoom, 0, 0);
        sem_init(&run.deviceArmed, 0, 0);
        run.deviceThread = std::thread(&Run::deviceMain, &run);
    }
#endif

    // Measure on a thread of its own, set up like the device's audio thread; this one only
    // watches the CPU's clock meanwhile.
    std::thread audio(&Run::audioMain, &run);
    struct Seen {
        long khz;
        long count;
    };
    Seen seen[16];
    int seenCount = 0;
    long samples = 0;
    while (!run.done.load()) {
        if (run.measuring.load()) {
            const long khz = cpuKhz();
            if (khz > 0) {
                int i = 0;
                while (i < seenCount && seen[i].khz != khz) ++i;
                if (i == seenCount && seenCount < 16) seen[seenCount++] = Seen{khz, 0};
                if (i < seenCount) ++seen[i].count;
                ++samples;
            }
        }
        if (o.trace) {
            if (run.stallKind.load() != 0) {
                // Let a thread in the middle of an entry finish it, and the witness its last
                // look, then copy and print.
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
                for (int i = 0; i < 100 && watch.looking(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(2));
                if (reported < o.stallReports) {
                    engine.readPoolTrace(*trace);
                    printStall(run, *trace, ++reported, (double)o.period * 1000.0 / kSampleRate);
                }
                watch.release();
                engine.setPoolTrace(true);
                run.stallKind.store(0);
                unclaimed = 0;
            } else if (watch.taken() && ++unclaimed >= 3) {
                // It looked just as the callback ended in time: nothing to report.
                watch.release();
                unclaimed = 0;
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    audio.join();
    watch.stop();
    if (run.deviceThread.joinable()) run.deviceThread.join();
    engine.collectGarbage();

    // ---- the figures ----
    const double periodMs = (double)o.period * 1000.0 / kSampleRate;
    std::vector<uint32_t> sorted = run.ns;
    std::sort(sorted.begin(), sorted.end());
    const size_t n = sorted.size();
    double sum = 0.0;
    long over80 = 0, over100 = 0;
    for (uint32_t v : sorted) {
        sum += (double)v;
        const double ms = (double)v * 1e-6;
        if (ms > 0.8 * periodMs) ++over80;
        if (ms > periodMs) ++over100;
    }
    const double avgMs = sum / (double)n * 1e-6;
    const double p50Ms = (double)sorted[n / 2] * 1e-6;
    const double p99Ms = (double)sorted[std::min(n - 1, (size_t)((double)n * 0.99))] * 1e-6;
    const double worstMs = (double)sorted[n - 1] * 1e-6;

    PoolStats pool;
    engine.readPoolStats(pool);
    std::printf("bench: %d render thread%s%s; period %d frames (%.2f ms); %s; audio thread %s\n", threads, threads == 1 ? "" : "s",
                threads == 1 ? "" : (o.always ? " (always)" : " (only under load)"), o.period, periodMs,
                o.paced ? "paced like a sound device" : "flat out", run.threadInfo.c_str());
    if (o.chordTrack >= 0 || o.arpTrack >= 0 || o.stopped) {
        std::printf("bench: live:");
        if (o.chordTrack >= 0) std::printf(" seven-note chords on track %d", o.chordTrack + 1);
        if (o.arpTrack >= 0) std::printf("%s an arpeggio on track %d", o.chordTrack >= 0 ? " and" : "", o.arpTrack + 1);
        if (o.stopped) std::printf("%s the tape stopped", o.chordTrack >= 0 || o.arpTrack >= 0 ? ";" : "");
        std::printf("\n");
    }
    std::printf("bench: %lu callbacks (%.1f s of audio): average %.3f ms (%.1f%%), median %.3f ms, 99th percentile %.3f ms (%.1f%%), "
                "worst %.3f ms (%.1f%%)\n",
                (unsigned long)n, (double)n * periodMs / 1000.0, avgMs, avgMs / periodMs * 100.0, p50Ms, p99Ms, p99Ms / periodMs * 100.0, worstMs,
                worstMs / periodMs * 100.0);
    std::printf("bench: over 80%% of the period: %ld; over 100%%: %ld", over80, over100);
    if (o.paced) {
        std::printf("; underruns: %d; woke %.3f ms late on average, %.3f ms at worst", run.underruns,
                    run.wakes > 0 ? (double)run.lateSum / (double)run.wakes * 1e-6 : 0.0, (double)run.lateMax * 1e-6);
    }
    std::printf("\n");
    const double audioSeconds = (double)n * periodMs / 1000.0;
    const double cpuPct = run.cpuSeconds > 0.0 ? run.cpuSeconds / (o.paced ? run.wallSeconds : audioSeconds) * 100.0 : 0.0;
    if (run.cpuSeconds > 0.0)
        std::printf("bench: processor time, all threads: %.2f s for %.2f s of audio in %.2f s (%.1f%% of one core %s)\n", run.cpuSeconds,
                    audioSeconds, run.wallSeconds, cpuPct, o.paced ? "while it ran" : "at real time");
    long freqLo = 0, freqHi = 0;
    if (samples > 0) {
        std::printf("bench: CPU clock:");
        std::sort(seen, seen + seenCount, [](const Seen& a, const Seen& b) { return a.khz < b.khz; });
        for (int i = 0; i < seenCount; ++i)
            std::printf(" %ld MHz %.0f%%", seen[i].khz / 1000, 100.0 * (double)seen[i].count / (double)samples);
        std::printf("\n");
        freqLo = seen[0].khz;
        freqHi = seen[seenCount - 1].khz;
    }
    if (threads > 1) {
        const uint64_t blocks = pool.sharedBlocks + pool.aloneBlocks;
        std::printf("bench: threads: %d of %d usable; shared %.0f of %.0f blocks; tracks rendered by each:", pool.fit, pool.threads,
                    (double)pool.sharedBlocks, (double)blocks);
        for (int i = 0; i < pool.threads; ++i) std::printf(" %.0f", (double)pool.tracks[i]);
        std::printf("\nbench: threads: workers woken %.0f times, at work %.3f ms after the wake on average, %.3f ms at worst; "
                    "the audio thread waited for them %.3f ms per shared block on average, %.3f ms at worst\n",
                    (double)pool.wakes, pool.wakes ? (double)pool.wakeNsSum / (double)pool.wakes * 1e-6 : 0.0,
                    (double)pool.wakeNsMax * 1e-6, pool.sharedBlocks ? (double)pool.waitNsSum / (double)pool.sharedBlocks * 1e-6 : 0.0,
                    (double)pool.waitNsMax * 1e-6);
    }
    if (o.profile) {
        const RenderProfile& pr = engine.profile();
        const double blocks = pr.blocks > 0 ? (double)pr.blocks : 1.0;
        const double per = (double)o.period / kBlock / blocks * 1e-3;   // sum of ns -> microseconds per period
        std::printf("bench: where a period's time goes, in microseconds (warm-up included):\n");
        double tracksSum = 0.0;
        for (int t = 0; t < kTracks; ++t) {
            const Sound& s = project.sounds[(size_t)t];
            tracksSum += (double)pr.trackNs[t] * per;
            std::printf("bench:   track %d: %7.1f  (%s %.1f, %s %.1f, %s %.1f, tape %.1f, events %.1f; dearest block %.1f)\n",
                        t + 1, (double)pr.trackNs[t] * per, shortId(s.instrument.id), (double)pr.instNs[t] * per,
                        shortId(s.fx[0].id), (double)pr.fxNs[t][0] * per, shortId(s.fx[1].id), (double)pr.fxNs[t][1] * per,
                        (double)pr.tapeNs[t] * per, (double)pr.eventNs[t] * per, (double)pr.trackMaxNs[t] * 1e-3);
        }
        const double serial = (double)(pr.prepNs + pr.mixNs + pr.busNs[0] + pr.busNs[1] + pr.masterFxNs + pr.chainNs + pr.machineNs +
                                       pr.tailNs) * per;
        std::printf("bench:   all tracks: %.1f as work, %.1f as the audio thread saw it\n", tracksSum, (double)pr.tracksWallNs * per);
        std::printf("bench:   not shared: %.1f  (transport %.1f, mix %.1f, send A %.1f, send B %.1f, master effect %.1f, EQ and compressor "
                    "%.1f, machine and hiss %.1f, click, limiter and level %.1f)\n",
                    serial, (double)pr.prepNs * per, (double)pr.mixNs * per, (double)pr.busNs[0] * per, (double)pr.busNs[1] * per,
                    (double)pr.masterFxNs * per, (double)pr.chainNs * per, (double)pr.machineNs * per, (double)pr.tailNs * per);
    }
    {
        std::printf("bench: sharing: workers look on %.0f us; no stretch of work over %.0f us; idle time slept past %.0f us; a short "
                    "sleep is %.0f us asked, %.0f us taken; processors %s\n",
                    (double)tuning.spinNs * 1e-3, (double)tuning.stretchNs * 1e-3, (double)tuning.easeNs * 1e-3,
                    (double)tuning.breathNs * 1e-3, run.breathCostUs, cpuListText(tuning.cpus).c_str());
        std::printf("bench: sharing: short sleeps taken:");
        for (int i = 0; i < pool.threads; ++i) std::printf(" %.0f", (double)pool.breaths[i]);
        std::printf("; longest stretch of work, ms:");
        for (int i = 0; i < pool.threads; ++i) std::printf(" %.3f", (double)pool.stretchNsMax[i] * 1e-6);
        std::printf("; stretches (all, over 0.45, 0.6, 1.0 ms):");
        for (int i = 0; i < pool.threads; ++i)
            std::printf(" %.0f/%.0f/%.0f/%.0f", (double)pool.stretches[i], (double)pool.stretchesOver[0][i],
                        (double)pool.stretchesOver[1][i], (double)pool.stretchesOver[2][i]);
        std::printf("; last seen on processors:");
        for (int i = 0; i < pool.threads; ++i) std::printf(" %d", pool.cpu[i]);
        if (pool.cpusRefused > 0) std::printf("; %d workers could not be kept to their processors", pool.cpusRefused);
        std::printf("\n");
    }
    if (o.deviceCpu >= 0)
        std::printf("bench: device: its wake-ups come from a thread kept to processor %d; the audio thread's own clock woke it first "
                    "%ld times\n", o.deviceCpu, run.ownTimerWakes);
    if (o.trace)
        std::printf("bench: stalls: %ld callbacks over %.2f ms; %ld reported above\n", run.stalls.load(), o.stallMs, reported);
    std::printf("bench: late wake-ups: %ld over %.2f ms\n", run.lateWakes.load(), o.lateMs);
    std::printf("bench: clock: the run ends at %.3f s on the monotonic clock\n", (double)nowNs() * 1e-9);
    std::printf("bench: output: peak %.3f, hash %s\n", (double)run.peak, hex64(run.hash).c_str());
    std::printf("bench-result: tape=%s threads=%d use=%s paced=%d period=%d chord=%d arp=%d stopped=%d callbacks=%lu avg_ms=%.3f "
                "p50_ms=%.3f p99_ms=%.3f worst_ms=%.3f over80=%ld over100=%ld underruns=%d cpu_pct=%.1f khz_lo=%ld khz_hi=%ld "
                "late_wakes=%ld late_max_ms=%.3f stretch_us=%.0f cpus=%s hash=%s\n",
                isSynthetic ? "synthetic" : "file", threads, o.always ? "always" : "auto", o.paced ? 1 : 0, o.period, o.chordTrack + 1,
                o.arpTrack + 1, o.stopped ? 1 : 0, (unsigned long)n, avgMs, p50Ms, p99Ms, worstMs, over80, over100, run.underruns,
                cpuPct, freqLo, freqHi, run.lateWakes.load(), (double)run.lateMax * 1e-6, (double)tuning.stretchNs * 1e-3,
                cpuListText(tuning.cpus).c_str(), hex64(run.hash).c_str());
    std::fflush(stdout);
    return 0;
}

}  // namespace nr
