// SPDX-License-Identifier: GPL-3.0-or-later
// The benchmark's witness (namireel --bench ... --trace): a thread a little above the audio
// thread's priority, kept to a processor of its own choosing, that wakes once a period at
// the moment by which the callback under way ought to be over. If it is not, it writes down
// what the system is doing while the stall is still going on, again and again until it ends:
//
//   - every thread of this process: state, processor, processor time, page faults, and how
//     often it has been switched out (by its own doing, and against its will);
//   - the interrupt and soft-interrupt counts of every processor, so the report can say
//     which interrupts came on which processor in each millisecond or two of the stall, and
//     which processor took none at all;
//   - on request, every other task on the system that is running or waiting to run.
//
// It keeps its own time (the audio thread only publishes what it is doing, with no system
// call), so a processor that has stopped serving interrupts cannot hold it up unless it is
// the witness's own.
//
// It reads /proc and changes nothing. Linux only; elsewhere start() fails.
#pragma once

#include <atomic>
#include <cstdint>
#include <string>
#include <thread>
#include <vector>

namespace nr {

class BenchWatch {
public:
    BenchWatch();
    ~BenchWatch();

    // ---- main thread ----
    // `priority`: SCHED_FIFO priority of the witness (0: ordinary). `cpu`: the processor it
    // keeps to (-1: any). `periodNs`: how far apart callbacks start. `scan`: also list the
    // other tasks that are running or waiting to run (slow: tens of milliseconds).
    bool start(int priority, int cpu, uint64_t periodNs, bool scan);
    void stop();
    bool running() const { return running_; }

    // ---- audio thread: no system calls ----
    // Callback `id` is under way and ought to be over by `deadlineNs` (the steady clock).
    void arm(long id, uint64_t deadlineNs);
    void disarm();

    // ---- main thread ----
    // The witness has looked at a stall and finished: which, and when it first looked.
    bool taken() const { return full_.load(); }
    long takenId() const { return takenId_.load(); }
    uint64_t takenAtNs() const { return takenAt_.load(); }
    // It is looking right now (the stall has only just ended): ask again in a moment.
    bool looking() const { return looking_.load(); }
    // Prints what it saw, each line after `prefix`, with times counted from `zeroNs`.
    void print(const char* prefix, uint64_t zeroNs) const;
    // Ready for the next stall.
    void release();

private:
    struct Snap {
        uint64_t at = 0;
        int irqLen = 0, softLen = 0;
        std::vector<char> irq, soft;
    };

    void run();
    void lookThrough(long id);
    void snap(Snap& s);
    void lookOwnThreads(uint64_t now);
    void lookBusyTasks();
    void add(const char* fmt, ...);

    bool running_ = false;
    int priority_ = 60, cpu_ = -1;
    bool scan_ = false;
    uint64_t periodNs_ = 5333333;
    std::thread thread_;
    std::atomic<bool> quit_{false};
    std::atomic<long> id_{-1};              // the callback under way; -1 between callbacks
    std::atomic<uint64_t> deadline_{0};     // ... and when it ought to be over
    std::atomic<uint64_t> lastDeadline_{0};

    std::atomic<bool> full_{false}, looking_{false};
    std::atomic<long> takenId_{-1};
    std::atomic<uint64_t> takenAt_{0};

    std::vector<char> text_;
    int len_ = 0;
    uint64_t textZero_ = 0;
    std::vector<Snap> snaps_;               // [0] the look before the stall, then those during, then one after
    int snapCount_ = 0;
    Snap spare_;                            // the next look-before, swapped in when complete
    int selfPid_ = 0;
};

}  // namespace nr
