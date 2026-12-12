// SPDX-License-Identifier: GPL-3.0-or-later
// Extra threads for the renderer's tracks: the TrackRunner behind AudioEngine::setThreads().
//
// The audio thread stays in charge. Each engine block it lists the tracks worth sharing,
// dearest first, on a small board of flags; it and the workers each take a track at a time by
// flipping its flag, render it into the track's own buffers, and the audio thread carries on
// when every flag is done. The mix is made afterwards in track order (audio/renderer.h), so
// the output is the same bit for bit whichever thread rendered what, and whether any worker
// turned up at all: a worker that is late only costs time, because the audio thread takes the
// tracks nobody else has.
//
// Real-time rules.
//   - Nothing here allocates, locks, or logs after setThreads() returns. The system calls on
//     the audio thread are a sem_post per sleeping worker when a block's tracks go on the
//     board, asking for its own scheduling once, and the short sleeps described below.
//   - Workers take the audio thread's scheduling policy and priority (SCHED_FIFO 50 on the
//     Brick Pro) and its floating-point mode, so the audio thread never waits on a thread the
//     system may hold back, and a track rounds and flushes the same on every thread. A worker
//     that is refused the priority takes no tracks.
//   - With Auto use the workers are only woken while the tape's tracks cost enough to matter
//     (kEngageShare of real time on one thread); a light tape renders on the audio thread
//     alone, exactly as before, and the other cores stay asleep.
//
// Being a good neighbour (wave 7; NOTES.md has the measurements). On the Brick Pro the stock
// LED driver's thread must finish loading a frame within 0.6 ms, or the driver's interrupt
// handler prints an error to the serial console with interrupts off, which stops processor 0
// dead for 15 ms. Wave 6's render threads ran where the system put them (processors 0, 1,
// and 2), at real-time priority, and each kept its processor for a millisecond 190 times a
// second, spinning between blocks. Every two or three minutes one of them held up the LED
// thread for too long, and whichever render thread sat on processor 0 then lost 15 ms. So
// now (PoolTuning):
//   - the workers keep to the processors in `cpus` (the caller keeps the audio thread there
//     too): on the Brick Pro every processor but 0, where all the device's interrupts are
//     handled. Measured on the device, this alone ended the LED driver's errors (presumably
//     its thread, woken by its interrupt on processor 0, now stays there undisturbed), and
//     a stopped processor 0 would no longer hold a render thread;
//   - no render thread works for longer than `stretchNs` without really sleeping for a
//     moment (`breathNs`), which lets whatever it pushed aside run: the other threads on
//     processors 1 to 3 have no fewer rights than the LED thread had. It sleeps before
//     taking a track that would carry it past the limit, and past `easeNs` it sleeps rather
//     than spins whenever it has nothing to do;
//   - a worker with nothing to take looks on for `spinNs` at most and then sleeps until the
//     next block's tracks go on the board (which also saves a tenth of a core).
// None of it changes a sample of the output.
#pragma once

#include <atomic>
#include <cstdint>
#include <memory>

#include "audio/renderer.h"

namespace nr {

// How the worker threads are used.
enum class ThreadUse : uint8_t {
    Auto = 0,     // only while the tracks cost enough to be worth it
    Always = 1    // in every callback (for measuring)
};

// How the render threads share their processors with everything else. See the top of this file.
// A pool starts out as wave 6 behaved: workers look on until the callback ends, nobody sleeps
// inside it, and the system puts the threads where it likes. That is right wherever sound is
// rendered faster than real time (tests, scripted runs) and harmless on a desktop.
struct PoolTuning {
    uint32_t spinNs = 20000000;    // a worker with nothing to take looks on this long, then sleeps until the next block
    uint32_t stretchNs = 0;        // the longest a render thread works without a real sleep; 0: no limit
    uint32_t easeNs = 0;           // past this much of a stretch, idle time is slept, not spun; 0: never
    uint32_t breathNs = 50000;     // how long such a sleep is asked to last
    uint64_t cpus = 0;             // the processors workers may use, one bit each; 0: any
    // For a handheld whose other threads need their turn (the Brick Pro): `cpus` as given.
    static PoolTuning neighbourly(uint64_t cpus) {
        PoolTuning t;
        t.spinNs = 100000;
        t.stretchNs = 500000;
        t.easeNs = 250000;
        t.breathNs = 25000;
        t.cpus = cpus;
        return t;
    }
};

// What the pool has done so far. Counts since it was made; safe to read from any thread.
struct PoolStats {
    static constexpr int kMaxThreads = 8;
    int threads = 1;                  // render threads asked for, the audio thread included
    int fit = 1;                      // ... of which can take tracks (see "Real-time rules")
    bool engaged = false;             // the workers are being woken now
    uint64_t sharedBlocks = 0;        // blocks whose tracks were shared between threads
    uint64_t aloneBlocks = 0;         // blocks the audio thread was handed and did alone
    uint64_t wakes = 0;               // times a sleeping worker was woken
    uint64_t wakeNsSum = 0;           // from the wake to the worker looking for tracks
    uint64_t wakeNsMax = 0;
    uint64_t waitNsSum = 0;           // the audio thread's time waiting for workers to finish
    uint64_t waitNsMax = 0;
    uint64_t tracks[kMaxThreads] = {};   // tracks rendered by the audio thread [0] and each worker
    uint64_t breaths[kMaxThreads] = {};  // sleeps each took inside a callback to let others run
    uint64_t stretchNsMax[kMaxThreads] = {};   // the longest each worked without sleeping
    // Every stretch of work between two sleeps, counted: all of them, and those longer than
    // each of kStretchMarksNs.
    static constexpr int kStretchMarks = 3;
    static constexpr uint64_t kStretchMarksNs[kStretchMarks] = {450000, 600000, 1000000};
    uint64_t stretches[kMaxThreads] = {};
    uint64_t stretchesOver[kStretchMarks][kMaxThreads] = {};
    int cpu[kMaxThreads] = {};        // the processor each was last seen on; -1 unknown
    int cpusRefused = 0;              // workers the system would not keep to PoolTuning::cpus
};

// What the pool knows about the callback that has just ended, for a log line when it ran
// late: read by the audio thread between endCallback() and the next beginCallback().
struct PoolCallback {
    uint32_t waitNs = 0;              // the longest the audio thread waited for others' tracks
    int waitedFor = -1;               // the thread that ended that wait (1: the first worker); -1 none
    int threads = 1;                  // render threads that took part
    int cpu[PoolStats::kMaxThreads];  // where each was last seen; -1 unknown
};

// One thing a render thread did, kept while a trace is on (RenderPool::setTrace). The trace is
// for the benchmark, to explain a stall after the fact: with it on, every entry costs the
// thread two system calls (which processor, and its own processor time so far).
struct PoolTraceEvent {
    enum What : uint8_t {
        None = 0,
        CallbackBegin,   // audio thread; arg: workers woken (0: it renders alone)
        CallbackEnd,
        Block,           // audio thread: a block's tracks are on the board; arg: how many
        WaitBegin,       // audio thread: its own tracks are done, others are not; arg: tracks not done
        Waiting,         // ... still, about once a millisecond; arg: tracks not done
        WaitEnd,
        TrackBegin,      // any thread; arg: the track
        TrackEnd,
        Woke,            // worker: back from its sleep; arg: microseconds since it was posted (held to 32767)
        Idle,            // worker: nothing to take, about once a millisecond
        GaveUp,          // worker: nothing to take for PoolTuning::spinNs; it sleeps until it is posted
        Sleeping,        // worker: about to sleep; arg: 1 after GaveUp, 0 when the callback is over
        Breath           // any thread: a short sleep to let others run; arg: microseconds it had worked
    };
    uint64_t ns = 0;       // nowNs()
    uint64_t cpuNs = 0;    // the thread's own processor time so far
    uint8_t what = None;
    int8_t cpu = -1;       // the processor it was on; -1 where the system does not say
    int16_t arg = 0;
};

// A copy of the trace: each thread's latest entries, oldest first.
struct PoolTrace {
    static constexpr int kEvents = 512;
    int threads = 0;                               // rings in use: [0] the audio thread, then the workers
    int tid[PoolStats::kMaxThreads] = {};          // the system's thread ids; 0 where unknown
    int count[PoolStats::kMaxThreads] = {};
    PoolTraceEvent events[PoolStats::kMaxThreads][kEvents];
};

class RenderPool : public TrackRunner {
public:
    static constexpr int kMaxWorkers = PoolStats::kMaxThreads - 1;
    // Auto: the workers come in when a block's tracks take this share of the block on one
    // thread, and go when they have taken less than kReleaseShare for kCalmBlocks blocks.
    static constexpr float kEngageShare = 0.20f;
    static constexpr float kReleaseShare = 0.13f;
    static constexpr int kCalmBlocks = 1500;      // 2 s

    RenderPool();
    ~RenderPool() override;   // control thread; no callback may be under way

    // ---- control thread ----
    // How many threads render, the audio thread included: 1 (the start) is the audio thread
    // alone. Starts worker threads as needed; they are kept until the pool is destroyed.
    // Returns the number now in use, which is less than asked if a thread could not start.
    // May be called while callbacks run.
    int setThreads(int threads);
    void setUse(ThreadUse use);
    // May be called while callbacks run; takes effect from the workers' next wake.
    void setTuning(const PoolTuning& tuning);
    PoolTuning tuning() const;
    int threads() const;
    void readStats(PoolStats& out) const;

    // ---- the trace (any thread) ----
    // Starts or stops keeping PoolTraceEvents. Stopping is how a caller freezes the trace
    // after something worth explaining; readTrace() then copies it (a moment later, so that
    // a thread in the middle of an entry has finished it).
    void setTrace(bool on);
    void readTrace(PoolTrace& out) const;

    // ---- audio thread ----
    // Around each device callback (or any run of blocks rendered back to back).
    void beginCallback();
    // Before each block of the callback, the first included.
    void beforeBlock();
    void endCallback();
    void runTracks(Renderer& r, const int* tracks, int count) override;
    // Render threads working in the current callback, the audio thread included.
    int threadsNow() const;
    // About the callback that has just ended.
    void readCallback(PoolCallback& out) const;

    // A sensible number of render threads for this machine: one core is left for the screen
    // and the system, and more than four threads gain nothing on eight tracks.
    static int defaultThreads();
    // The processors render threads should keep to on this machine, as PoolTuning::cpus: all
    // but processor 0 where there are at least three (the Brick Pro hands every device
    // interrupt to processor 0), any (0) on a smaller machine. `threads` render threads must
    // each find a processor of their own in it, or it is 0 too.
    static uint64_t cpusAwayFromInterrupts(int threads);
    // Keeps the calling thread to these processors (0: any). False when the system refuses.
    static bool keepThisThreadTo(uint64_t cpus);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace nr
