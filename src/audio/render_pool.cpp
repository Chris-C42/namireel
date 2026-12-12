// SPDX-License-Identifier: GPL-3.0-or-later
// See render_pool.h for what this does and the rules it keeps.
//
// How a worker sleeps and wakes. Each worker has a semaphore and a flag, `asleep`. A worker
// about to sleep sets the flag and then looks once more at whether it is wanted (it takes
// part in the callback under way and a track is on the board); the audio thread puts tracks
// on the board and then takes the flag, posting the semaphore if it got it. Whichever order
// the two run in, either the worker sees the tracks and takes its flag back, or the audio
// thread sees the flag and posts: a wake is never lost, and each post is waited for exactly
// once. (Both sides use the strongest memory ordering for these steps; that is what makes
// "whichever order" true.)
//
// How a track is taken. The board has one flag per listed track: armed, then taken. The audio
// thread writes the list, arms the flags, and takes tracks like any worker; a thread owns a
// track once it has changed its flag from armed to taken. The audio thread moves on only when
// every listed track is done, so the list a thread reads after taking a flag is always the
// one that flag belongs to.
#include "audio/render_pool.h"

#include <algorithm>
#include <thread>

#include <pthread.h>
#include <semaphore.h>

#if defined(__linux__)
#include <sched.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>
#elif defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include "dsp/denormal.h"

namespace nr {

constexpr uint64_t PoolStats::kStretchMarksNs[PoolStats::kStretchMarks];

namespace {

const uint64_t kYieldAfterNs = 50000;      // the audio thread, waiting this long for a worker, starts yielding
const uint64_t kFreshNs = 60000;           // a thread that slept this recently is not sent to sleep again
const int kCalmCallbacks = 256;            // Auto: callbacks without a shared block before the workers go
const float kBlockNs = 1e9f * (float)kBlock / (float)kSampleRate;

inline void cpuRelax() {
#if defined(__x86_64__) || defined(__i386__)
    __builtin_ia32_pause();
#elif defined(__aarch64__)
    __asm__ __volatile__("yield");
#endif
}

// Raises a statistic to `v` if it is below it.
inline void raiseTo(std::atomic<uint64_t>& a, uint64_t v) {
    uint64_t cur = a.load(std::memory_order_relaxed);
    while (v > cur && !a.compare_exchange_weak(cur, v, std::memory_order_relaxed)) {}
}

// A thread's scheduling, as far as another thread can copy it.
struct Sched {
    int policy = 0;
    int priority = 0;
};

Sched schedOfThisThread() {
    Sched s;
#if defined(__linux__)
    sched_param sp;
    int policy = 0;
    if (pthread_getschedparam(pthread_self(), &policy, &sp) == 0) {
        s.policy = policy;
        s.priority = sp.sched_priority;
    }
#elif defined(_WIN32)
    s.priority = GetThreadPriority(GetCurrentThread());
#endif
    return s;
}

// Whether the system keeps such a thread ahead of ordinary ones: a thread that cannot have
// the same must not hold a track the audio thread will wait for.
bool isRealtime(const Sched& s) {
#if defined(__linux__)
    return s.policy == SCHED_FIFO || s.policy == SCHED_RR;
#else
    (void)s;
    return false;
#endif
}

bool applyToThisThread(const Sched& s) {
#if defined(__linux__)
    sched_param sp;
    sp.sched_priority = s.priority;
    return pthread_setschedparam(pthread_self(), s.policy, &sp) == 0;
#elif defined(_WIN32)
    return SetThreadPriority(GetCurrentThread(), s.priority) != 0;
#else
    (void)s;
    return true;
#endif
}

// Touches a stretch of the calling thread's stack so its pages are present (and stay locked
// where the process locks its memory).
#if defined(__GNUC__)
__attribute__((noinline))
#endif
void prefaultStack() {
    volatile char block[48 * 1024];
    for (size_t i = 0; i < sizeof(block); i += 1024) block[i] = 0;
}

// The calling thread's own processor time, the processor it is on, and the system's number
// for it.
inline uint64_t threadCpuNs() {
#if defined(__linux__)
    timespec ts;
    if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts) == 0) return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
#endif
    return 0;
}

inline int currentCpu() {
#if defined(__linux__)
    return sched_getcpu();
#else
    return -1;
#endif
}

inline int threadId() {
#if defined(__linux__)
    return (int)syscall(SYS_gettid);
#else
    return 0;
#endif
}

// A real sleep of about `ns`: the processor goes to whoever this thread pushed aside. Where
// the system cannot sleep so briefly, the thread only offers its processor.
inline void sleepBriefly(uint32_t ns) {
#if defined(__linux__)
    timespec ts;
    ts.tv_sec = 0;
    ts.tv_nsec = (long)ns;
    clock_nanosleep(CLOCK_MONOTONIC, 0, &ts, nullptr);
#else
    (void)ns;
    std::this_thread::yield();
#endif
}

int onlineCpus() {
#if defined(__linux__)
    const long n = sysconf(_SC_NPROCESSORS_ONLN);
    return n > 0 ? (int)n : 1;
#else
    const unsigned n = std::thread::hardware_concurrency();
    return n > 0 ? (int)n : 1;
#endif
}

}  // namespace

bool RenderPool::keepThisThreadTo(uint64_t cpus) {
#if defined(__linux__)
    cpu_set_t set;
    CPU_ZERO(&set);
    if (cpus == 0) {
        // Any: every processor the system has.
        const int n = onlineCpus();
        for (int c = 0; c < n && c < CPU_SETSIZE; ++c) CPU_SET(c, &set);
    } else {
        for (int c = 0; c < 64; ++c)
            if (cpus & (1ull << c)) CPU_SET(c, &set);
    }
    return pthread_setaffinity_np(pthread_self(), sizeof set, &set) == 0;
#else
    return cpus == 0;
#endif
}

uint64_t RenderPool::cpusAwayFromInterrupts(int threads) {
    const int n = onlineCpus();
    if (n < 3 || n > 64 || threads > n - 1) return 0;
    uint64_t mask = 0;
    for (int c = 1; c < n; ++c) mask |= 1ull << c;
    return mask;
}

struct RenderPool::Impl {
    enum : uint8_t { kIdle = 0, kArmed = 1, kTaken = 2 };

    // ---- the trace ----
    struct Ring {
        std::atomic<uint32_t> n{0};
        uint64_t lastNs = 0;               // the writing thread's own
        PoolTraceEvent ev[PoolTrace::kEvents];
    };
    std::atomic<bool> tracing{false};
    std::atomic<Ring*> rings{nullptr};     // one per thread, made by the first setTrace(true)
    std::atomic<int> tid[kMaxWorkers + 1];

    // `thread`: 0 the audio thread, i + 1 worker i.
    void note(int thread, uint8_t what, int arg) {
        if (!tracing.load(std::memory_order_relaxed)) return;
        Ring* all = rings.load(std::memory_order_acquire);
        if (!all) return;
        Ring& r = all[thread];
        const uint32_t i = r.n.load(std::memory_order_relaxed);
        PoolTraceEvent& e = r.ev[i % PoolTrace::kEvents];
        e.ns = nowNs();
        e.cpuNs = threadCpuNs();
        e.cpu = (int8_t)currentCpu();
        e.what = what;
        e.arg = (int16_t)clamp(arg, -32768, 32767);
        r.lastNs = e.ns;
        r.n.store(i + 1, std::memory_order_release);
    }

    // The same, at most about once a millisecond: for a thread that is waiting.
    void noteWaiting(int thread, uint8_t what, int arg, uint64_t now) {
        if (!tracing.load(std::memory_order_relaxed)) return;
        Ring* all = rings.load(std::memory_order_acquire);
        if (all && now - all[thread].lastNs >= 1000000) note(thread, what, arg);
    }

    struct Worker {
        Impl* pool = nullptr;
        int index = 0;
        pthread_t thread;
        sem_t wake;
        std::atomic<bool> up{false};       // takes part in the callback under way
        std::atomic<bool> asleep{false};   // waiting on `wake`, or about to
        std::atomic<bool> unfit{false};    // refused the audio thread's priority
        std::atomic<bool> loose{false};    // refused the processors it was told to keep to
        std::atomic<uint64_t> postedNs{0}; // when it was last woken
        uint32_t schedSeen = 0;            // the worker's own
        uint64_t cpusKept = 0;             // ... the processors it last asked to be kept to
        std::atomic<uint64_t> tracks{0};
        char pad[64];                      // keep neighbours off each other's cache lines
    };

    // ---- the board ----
    Renderer* renderer = nullptr;
    int item[kTracks] = {};
    // What each listed track took last time. A worker reads it before it claims the track, so
    // it may read while the audio thread lists the next block: atomic, and only ever a hint.
    std::atomic<uint32_t> cost[kTracks];
    char pad0[64];
    std::atomic<uint8_t> state[kTracks];
    std::atomic<int> left{0};
    std::atomic<int> stride{1};            // threads taking part in the callback under way
    std::atomic<int> lastDone{-1};         // the thread that finished a track most lately
    char pad1[64];

    Worker workers[kMaxWorkers];
    std::atomic<int> started{0};           // worker threads that exist: workers[0 .. started)
    std::atomic<int> want{0};              // ... of which the audio thread uses the first `want`
    std::atomic<bool> quit{false};
    std::atomic<uint8_t> use{(uint8_t)ThreadUse::Auto};

    // The audio thread's scheduling and floating-point mode, for the workers to copy, and
    // how they are to behave (PoolTuning). A change of any raises schedGen.
    std::atomic<uint32_t> schedGen{0};
    std::atomic<int> schedPolicy{0}, schedPriority{0};
    std::atomic<bool> schedRealtime{false}, schedKnown{false};
    std::atomic<uint32_t> floatMode{0};
    std::atomic<uint32_t> spinNs, stretchNs, easeNs, breathNs;
    std::atomic<uint64_t> cpus{0};

    // ---- the audio thread's own ----
    bool haveThread = false;
    pthread_t audioThread;
    bool inCallback = false;
    bool up = false;                       // workers were woken for this callback
    bool engaged = false;                  // ... and will be for the next
    bool sharedThisCallback = false;
    int calmBlocks = 0, calmCallbacks = 0;
    uint64_t ownTracks = 0;
    uint64_t stretchBegan = 0;             // when the audio thread last came back from a sleep
    uint64_t blockBegan = 0;               // when the block under way began, and what the one before took
    uint64_t lastBlockNs = 0;
    uint32_t cbWaitNs = 0;                 // this callback's longest wait for others, and who ended it
    int cbWaitedFor = -1;
    int cbThreads = 1;

    // ---- counts for readStats() ----
    std::atomic<bool> engagedNow{false};
    std::atomic<int> threadsNow{1};
    std::atomic<uint64_t> sharedBlocks{0}, aloneBlocks{0}, wakes{0}, wakeNsSum{0}, wakeNsMax{0};
    std::atomic<uint64_t> waitNsSum{0}, waitNsMax{0}, audioTracks{0};
    std::atomic<uint64_t> breaths[kMaxWorkers + 1], stretchMax[kMaxWorkers + 1];
    std::atomic<uint64_t> stretches[kMaxWorkers + 1], stretchesOver[PoolStats::kStretchMarks][kMaxWorkers + 1];

    // A stretch of work has ended in a sleep: counts it.
    void stretchEnded(int self, uint64_t ran) {
        raiseTo(stretchMax[self], ran);
        stretches[self].fetch_add(1, std::memory_order_relaxed);
        for (int k = 0; k < PoolStats::kStretchMarks; ++k)
            if (ran > PoolStats::kStretchMarksNs[k]) stretchesOver[k][self].fetch_add(1, std::memory_order_relaxed);
    }
    std::atomic<int> cpuOf[kMaxWorkers + 1];

    Impl() {
        for (std::atomic<uint8_t>& s : state) s.store(kIdle, std::memory_order_relaxed);
        for (std::atomic<uint32_t>& c : cost) c.store(0, std::memory_order_relaxed);
        for (int i = 0; i <= kMaxWorkers; ++i) {
            tid[i].store(0, std::memory_order_relaxed);
            breaths[i].store(0, std::memory_order_relaxed);
            stretchMax[i].store(0, std::memory_order_relaxed);
            stretches[i].store(0, std::memory_order_relaxed);
            for (int k = 0; k < PoolStats::kStretchMarks; ++k) stretchesOver[k][i].store(0, std::memory_order_relaxed);
            cpuOf[i].store(-1, std::memory_order_relaxed);
        }
        const PoolTuning t;
        spinNs.store(t.spinNs);
        stretchNs.store(t.stretchNs);
        easeNs.store(t.easeNs);
        breathNs.store(t.breathNs);
        cpus.store(t.cpus);
    }

    ~Impl() { delete[] rings.load(); }

    // A short real sleep in the middle of a callback, so that whatever this thread pushed
    // off its processor gets to run. `began` is when the thread's stretch of work started;
    // it starts afresh.
    void breathe(int self, uint64_t& began, uint64_t now) {
        const uint64_t ran = now - began;
        stretchEnded(self, ran);
        note(self, PoolTraceEvent::Breath, (int)(ran / 1000));
        sleepBriefly(breathNs.load(std::memory_order_relaxed));
        breaths[self].fetch_add(1, std::memory_order_relaxed);
        began = nowNs();
    }

    // Takes one listed track if its flag is still armed, and renders it. A thread that has
    // worked long enough for the track to carry it past the limit sleeps a moment first.
    bool tryTrack(int self, int j, uint64_t& began) {
        if (state[j].load(std::memory_order_relaxed) != kArmed) return false;
        const uint32_t limit = stretchNs.load(std::memory_order_relaxed);
        if (limit != 0) {
            const uint64_t now = nowNs();
            const uint64_t ran = now - began;
            if (ran > kFreshNs && ran + cost[j].load(std::memory_order_relaxed) > limit) {
                breathe(self, began, now);
                if (state[j].load(std::memory_order_relaxed) != kArmed) return false;
            }
        }
        uint8_t expected = kArmed;
        if (!state[j].compare_exchange_strong(expected, kTaken)) return false;
        note(self, PoolTraceEvent::TrackBegin, item[j]);
        renderer->runTrack(item[j]);
        note(self, PoolTraceEvent::TrackEnd, item[j]);
        lastDone.store(self, std::memory_order_relaxed);
        left.fetch_sub(1, std::memory_order_release);
        return true;
    }

    // Takes tracks until none is armed: first every stride-th one from its own place, so that
    // a track tends to stay with one thread, then whatever is left. Returns how many it rendered.
    int takeTracks(int self, int step, uint64_t& began) {
        int n = 0;
        if (step < 1) step = 1;
        for (int j = self; j < kTracks; j += step)
            if (tryTrack(self, j, began)) ++n;
        for (int j = 0; j < kTracks; ++j)
            if (tryTrack(self, j, began)) ++n;
        return n;
    }

    bool anyArmed() const {
        for (int j = 0; j < kTracks; ++j)
            if (state[j].load() == kArmed) return true;
        return false;
    }

    // Audio thread: wakes the workers of this callback that are asleep.
    void postSleepers() {
        const int n = want.load(std::memory_order_relaxed);
        for (int i = 0; i < n; ++i) {
            Worker& w = workers[i];
            if (!w.up.load(std::memory_order_relaxed)) continue;
            if (w.asleep.exchange(false)) {
                w.postedNs.store(nowNs(), std::memory_order_relaxed);
                sem_post(&w.wake);
                wakes.fetch_add(1, std::memory_order_relaxed);
            }
        }
    }

    // Audio thread: brings the usable workers into the callback under way.
    void wakeWorkers() {
        const int n = want.load(std::memory_order_relaxed);
        int fit = 0;
        for (int i = 0; i < n; ++i)
            if (!workers[i].unfit.load(std::memory_order_relaxed)) ++fit;
        stride.store(fit + 1, std::memory_order_relaxed);
        for (int i = 0; i < n; ++i) {
            Worker& w = workers[i];
            if (w.unfit.load(std::memory_order_relaxed)) continue;
            w.up.store(true);
        }
        postSleepers();
        up = fit > 0;
        threadsNow.store(fit + 1, std::memory_order_relaxed);
    }

    void adoptScheduling(Worker& w) {
        setFloatMode(floatMode.load(std::memory_order_relaxed));
        const uint32_t gen = schedGen.load(std::memory_order_acquire);
        if (gen == w.schedSeen) return;
        w.schedSeen = gen;
        const uint64_t keep = cpus.load(std::memory_order_relaxed);
        if (keep != w.cpusKept) {
            w.loose.store(!keepThisThreadTo(keep), std::memory_order_relaxed);
            w.cpusKept = keep;
        }
        if (!schedKnown.load(std::memory_order_relaxed)) return;
        Sched s;
        s.policy = schedPolicy.load(std::memory_order_relaxed);
        s.priority = schedPriority.load(std::memory_order_relaxed);
        const bool ok = applyToThisThread(s);
        // Refused an ordinary priority, a worker is still as good as the audio thread.
        w.unfit.store(!ok && schedRealtime.load(std::memory_order_relaxed));
    }

    void workerMain(Worker& w) {
#if defined(__linux__)
        char name[16] = "nr-render-0";
        name[10] = (char)('1' + w.index);
        pthread_setname_np(pthread_self(), name);
#endif
        prefaultStack();
        const int self = w.index + 1;
        tid[self].store(threadId(), std::memory_order_relaxed);
        bool sitOut = false;    // it may take no tracks: sleep whatever is on the board
        bool gaveUp = false;
        uint64_t began = nowNs();   // when this stretch of work started: the end of its last sleep
        bool worked = false;        // it has been in a callback since that sleep
        for (;;) {
            // Sleep until posted, unless there is work already: then take the flag back and
            // carry on; if the audio thread has taken it meanwhile, its post is on the way
            // and must be waited for.
            w.asleep.store(true);
            const bool wanted = quit.load() || (!sitOut && w.up.load() && anyArmed());
            if (!wanted || !w.asleep.exchange(false)) {
                note(self, PoolTraceEvent::Sleeping, gaveUp ? 1 : 0);
                if (worked) stretchEnded(self, nowNs() - began);
                worked = false;
                while (sem_wait(&w.wake) != 0) {}   // again after a signal
                if (!quit.load(std::memory_order_relaxed)) {
                    const uint64_t took = nowNs() - w.postedNs.load(std::memory_order_relaxed);
                    wakeNsSum.fetch_add(took, std::memory_order_relaxed);
                    raiseTo(wakeNsMax, took);
                    note(self, PoolTraceEvent::Woke, (int)std::min<uint64_t>(took / 1000, 32767));
                }
                began = nowNs();
                cpuOf[self].store(currentCpu(), std::memory_order_relaxed);
            }
            sitOut = gaveUp = false;
            if (quit.load()) return;
            adoptScheduling(w);
            if (w.unfit.load(std::memory_order_relaxed)) {
                sitOut = true;
                continue;
            }

            // Work until the callback is over, or there has been nothing to take for a while,
            // or enough has been done that a pause is better slept through than spun.
            worked = true;
            uint64_t lastWork = nowNs();
            const uint64_t spin = spinNs.load(std::memory_order_relaxed);
            const uint64_t ease = easeNs.load(std::memory_order_relaxed);
            int idle = 0;
            while (w.up.load(std::memory_order_acquire) && !quit.load(std::memory_order_relaxed)) {
                const int n = takeTracks(self, stride.load(std::memory_order_relaxed), began);
                if (n > 0) {
                    w.tracks.fetch_add((uint64_t)n, std::memory_order_relaxed);
                    lastWork = nowNs();
                    idle = 0;
                    continue;
                }
                cpuRelax();
                if (++idle >= 16) {
                    idle = 0;
                    const uint64_t now = nowNs();
                    noteWaiting(self, PoolTraceEvent::Idle, 1, now);
                    if (now - lastWork > spin || (ease != 0 && now - began > ease)) {
                        note(self, PoolTraceEvent::GaveUp, 0);
                        gaveUp = true;
                        break;
                    }
                }
            }
        }
    }

    static void* entry(void* arg) {
        Worker* w = static_cast<Worker*>(arg);
        w->pool->workerMain(*w);
        return nullptr;
    }
};

RenderPool::RenderPool() : impl_(new Impl) {}

RenderPool::~RenderPool() {
    Impl& d = *impl_;
    d.quit.store(true);
    const int n = d.started.load();
    for (int i = 0; i < n; ++i) sem_post(&d.workers[i].wake);
    for (int i = 0; i < n; ++i) {
        pthread_join(d.workers[i].thread, nullptr);
        sem_destroy(&d.workers[i].wake);
    }
}

int RenderPool::defaultThreads() {
    const int cores = (int)std::thread::hardware_concurrency();
    return clamp(cores - 1, 1, 4);
}

int RenderPool::setThreads(int threads) {
    Impl& d = *impl_;
    const int workers = clamp(threads, 1, kMaxWorkers + 1) - 1;
    int started = d.started.load();
    while (started < workers) {
        Impl::Worker& w = d.workers[started];
        w.pool = &d;
        w.index = started;
        if (sem_init(&w.wake, 0, 0) != 0) break;
        if (pthread_create(&w.thread, nullptr, &Impl::entry, &w) != 0) {
            sem_destroy(&w.wake);
            break;
        }
        d.started.store(++started);
    }
    const int use = workers < started ? workers : started;
    d.want.store(use);
    if (use == 0) d.threadsNow.store(1, std::memory_order_relaxed);
    return use + 1;
}

void RenderPool::setUse(ThreadUse use) { impl_->use.store((uint8_t)use); }

void RenderPool::setTuning(const PoolTuning& t) {
    Impl& d = *impl_;
    d.spinNs.store(t.spinNs);
    d.stretchNs.store(t.stretchNs);
    d.easeNs.store(t.easeNs);
    d.breathNs.store(t.breathNs);
    d.cpus.store(t.cpus);
    d.schedGen.fetch_add(1, std::memory_order_release);
}

PoolTuning RenderPool::tuning() const {
    const Impl& d = *impl_;
    PoolTuning t;
    t.spinNs = d.spinNs.load();
    t.stretchNs = d.stretchNs.load();
    t.easeNs = d.easeNs.load();
    t.breathNs = d.breathNs.load();
    t.cpus = d.cpus.load();
    return t;
}

int RenderPool::threads() const { return impl_->want.load(std::memory_order_relaxed) + 1; }

int RenderPool::threadsNow() const { return impl_->up ? impl_->threadsNow.load(std::memory_order_relaxed) : 1; }

void RenderPool::setTrace(bool on) {
    Impl& d = *impl_;
    if (on && !d.rings.load()) d.rings.store(new Impl::Ring[kMaxWorkers + 1]);
    d.tracing.store(on);
}

void RenderPool::readTrace(PoolTrace& out) const {
    const Impl& d = *impl_;
    out.threads = 0;
    const Impl::Ring* all = d.rings.load();
    if (!all) return;
    out.threads = d.started.load() + 1;
    for (int t = 0; t < out.threads; ++t) {
        const Impl::Ring& r = all[t];
        const uint32_t n = r.n.load(std::memory_order_acquire);
        const uint32_t have = n < (uint32_t)PoolTrace::kEvents ? n : (uint32_t)PoolTrace::kEvents;
        for (uint32_t i = 0; i < have; ++i) out.events[t][i] = r.ev[(n - have + i) % PoolTrace::kEvents];
        out.count[t] = (int)have;
        out.tid[t] = d.tid[t].load(std::memory_order_relaxed);
    }
}

void RenderPool::readStats(PoolStats& out) const {
    const Impl& d = *impl_;
    const int want = d.want.load();
    const int started = d.started.load();
    out.threads = want + 1;
    out.fit = 1;
    out.cpusRefused = 0;
    for (int i = 0; i < want; ++i) {
        if (!d.workers[i].unfit.load()) ++out.fit;
        if (d.workers[i].loose.load()) ++out.cpusRefused;
    }
    out.engaged = d.engagedNow.load();
    out.sharedBlocks = d.sharedBlocks.load();
    out.aloneBlocks = d.aloneBlocks.load();
    out.wakes = d.wakes.load();
    out.wakeNsSum = d.wakeNsSum.load();
    out.wakeNsMax = d.wakeNsMax.load();
    out.waitNsSum = d.waitNsSum.load();
    out.waitNsMax = d.waitNsMax.load();
    out.tracks[0] = d.audioTracks.load();
    for (int i = 0; i < kMaxWorkers; ++i) out.tracks[i + 1] = i < started ? d.workers[i].tracks.load() : 0;
    for (int i = 0; i <= kMaxWorkers; ++i) {
        out.breaths[i] = d.breaths[i].load();
        out.stretchNsMax[i] = d.stretchMax[i].load();
        out.stretches[i] = d.stretches[i].load();
        for (int k = 0; k < PoolStats::kStretchMarks; ++k) out.stretchesOver[k][i] = d.stretchesOver[k][i].load();
        out.cpu[i] = d.cpuOf[i].load();
    }
}

void RenderPool::readCallback(PoolCallback& out) const {
    const Impl& d = *impl_;
    out.waitNs = d.cbWaitNs;
    out.waitedFor = d.cbWaitedFor;
    out.threads = d.cbThreads;
    for (int i = 0; i <= kMaxWorkers; ++i) out.cpu[i] = d.cpuOf[i].load(std::memory_order_relaxed);
}

// ---- audio thread ----

void RenderPool::beginCallback() {
    Impl& d = *impl_;
    d.inCallback = true;
    d.up = false;
    d.sharedThisCallback = false;
    d.stretchBegan = nowNs();
    d.blockBegan = 0;
    d.cbWaitNs = 0;
    d.cbWaitedFor = -1;
    d.cbThreads = 1;
    if (d.want.load(std::memory_order_relaxed) <= 0) {
        d.engaged = false;
        return;
    }
    // The workers copy this thread's scheduling: asked for once, and again if another thread
    // turns out to be the audio thread.
    const pthread_t self = pthread_self();
    if (!d.haveThread || !pthread_equal(self, d.audioThread)) {
        d.audioThread = self;
        d.haveThread = true;
        d.tid[0].store(threadId(), std::memory_order_relaxed);
        const Sched s = schedOfThisThread();
        d.schedPolicy.store(s.policy, std::memory_order_relaxed);
        d.schedPriority.store(s.priority, std::memory_order_relaxed);
        d.schedRealtime.store(isRealtime(s), std::memory_order_relaxed);
        d.schedKnown.store(true, std::memory_order_relaxed);
        const int n = d.started.load(std::memory_order_relaxed);
        for (int i = 0; i < n; ++i) d.workers[i].unfit.store(false, std::memory_order_relaxed);
        d.schedGen.fetch_add(1, std::memory_order_release);
    }
    d.floatMode.store(floatMode(), std::memory_order_relaxed);
    if (d.use.load(std::memory_order_relaxed) == (uint8_t)ThreadUse::Always) d.engaged = true;
    if (d.engaged) {
        d.wakeWorkers();
        d.cpuOf[0].store(currentCpu(), std::memory_order_relaxed);
    }
    d.note(0, PoolTraceEvent::CallbackBegin, d.up ? d.threadsNow.load(std::memory_order_relaxed) - 1 : 0);
}

void RenderPool::beforeBlock() {
    Impl& d = *impl_;
    if (!d.inCallback) return;
    const uint64_t now = nowNs();
    if (d.blockBegan != 0) d.lastBlockNs = now - d.blockBegan;
    d.blockBegan = now;
    // With workers in the callback the tracks' own rule does this, at a moment when the
    // workers are busy; alone, between two blocks is the only moment there is.
    const uint32_t limit = d.stretchNs.load(std::memory_order_relaxed);
    if (d.up || limit == 0) return;
    const uint64_t ran = now - d.stretchBegan;
    if (ran > kFreshNs && ran + d.lastBlockNs > limit) {
        d.breathe(0, d.stretchBegan, now);
        d.blockBegan = d.stretchBegan;
    }
}

void RenderPool::endCallback() {
    Impl& d = *impl_;
    const int n = d.started.load(std::memory_order_relaxed);
    for (int i = 0; i < n; ++i) d.workers[i].up.store(false);
    if (d.engaged && d.use.load(std::memory_order_relaxed) == (uint8_t)ThreadUse::Auto) {
        // A tape that has stopped needing the workers stops waking them.
        if (d.sharedThisCallback) {
            d.calmCallbacks = 0;
        } else if (++d.calmCallbacks >= kCalmCallbacks) {
            d.engaged = false;
            d.calmCallbacks = 0;
        }
    }
    d.engagedNow.store(d.engaged, std::memory_order_relaxed);
    d.audioTracks.store(d.ownTracks, std::memory_order_relaxed);
    d.cbThreads = d.up ? d.threadsNow.load(std::memory_order_relaxed) : 1;
    d.stretchEnded(0, nowNs() - d.stretchBegan);
    d.inCallback = false;
    d.up = false;
    d.note(0, PoolTraceEvent::CallbackEnd, 0);
}

void RenderPool::runTracks(Renderer& r, const int* tracks, int count) {
    Impl& d = *impl_;
    if (count > kTracks) count = kTracks;
    const bool always = d.use.load(std::memory_order_relaxed) == (uint8_t)ThreadUse::Always;

    if (!d.up) {
        // Alone: the workers are asleep. If this block's tracks cost enough, wake them for
        // the blocks that follow.
        const uint32_t limit = d.stretchNs.load(std::memory_order_relaxed);
        for (int i = 0; i < count; ++i) {
            if (limit != 0 && d.inCallback) {
                // The same rule as with company: no long stretch without a real sleep.
                const uint64_t now = nowNs();
                const uint64_t ran = now - d.stretchBegan;
                if (ran > kFreshNs && ran + r.trackNs(tracks[i]) > limit) d.breathe(0, d.stretchBegan, now);
            }
            r.runTrack(tracks[i]);
        }
        d.ownTracks += (uint64_t)count;
        d.aloneBlocks.fetch_add(1, std::memory_order_relaxed);
        if (d.inCallback && d.want.load(std::memory_order_relaxed) > 0) {
            uint32_t sum = 0;
            for (int i = 0; i < count; ++i) sum += r.trackNs(tracks[i]);
            if (always || (float)sum >= kEngageShare * kBlockNs) {
                d.engaged = true;
                d.calmBlocks = 0;
                d.calmCallbacks = 0;
                d.wakeWorkers();
            }
        }
        return;
    }

    d.renderer = &r;
    for (int i = 0; i < count; ++i) {
        d.item[i] = tracks[i];
        d.cost[i].store(r.trackNs(tracks[i]), std::memory_order_relaxed);
    }
    d.left.store(count, std::memory_order_relaxed);
    d.note(0, PoolTraceEvent::Block, count);
    for (int i = 0; i < count; ++i) d.state[i].store(Impl::kArmed);
    d.postSleepers();

    d.ownTracks += (uint64_t)d.takeTracks(0, d.stride.load(std::memory_order_relaxed), d.stretchBegan);

    if (d.left.load(std::memory_order_acquire) != 0) {
        // Workers hold the rest; they run at this thread's priority on other processors.
        // Past the ease point the wait is slept through in short sleeps, which also lets in a
        // worker that sits behind this thread on the same processor; before it, yielding does.
        const uint64_t began = nowNs();
        const uint64_t ease = d.easeNs.load(std::memory_order_relaxed);
        d.note(0, PoolTraceEvent::WaitBegin, d.left.load(std::memory_order_relaxed));
        int spins = 0;
        while (d.left.load(std::memory_order_acquire) != 0) {
            cpuRelax();
            if (++spins >= 32) {
                spins = 0;
                const uint64_t now = nowNs();
                d.noteWaiting(0, PoolTraceEvent::Waiting, d.left.load(std::memory_order_relaxed), now);
                if (ease != 0 && now - d.stretchBegan > ease) d.breathe(0, d.stretchBegan, now);
                else if (now - began > kYieldAfterNs) std::this_thread::yield();
            }
        }
        d.note(0, PoolTraceEvent::WaitEnd, 0);
        const uint64_t waited = nowNs() - began;
        d.waitNsSum.fetch_add(waited, std::memory_order_relaxed);
        raiseTo(d.waitNsMax, waited);
        if (waited > d.cbWaitNs) {
            d.cbWaitNs = (uint32_t)std::min<uint64_t>(waited, 0xffffffffu);
            d.cbWaitedFor = d.lastDone.load(std::memory_order_relaxed);
        }
    }
    d.sharedThisCallback = true;
    d.sharedBlocks.fetch_add(1, std::memory_order_relaxed);

    if (!always) {
        uint32_t sum = 0;
        for (int i = 0; i < count; ++i) sum += r.trackNs(tracks[i]);
        if ((float)sum >= kReleaseShare * kBlockNs) {
            d.calmBlocks = 0;
        } else if (++d.calmBlocks >= kCalmBlocks) {
            d.engaged = false;   // from the next callback on
            d.calmBlocks = 0;
        }
    }
}

}  // namespace nr
