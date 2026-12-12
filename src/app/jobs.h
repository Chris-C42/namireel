// SPDX-License-Identifier: GPL-3.0-or-later
// Slow work kept off the UI thread: printing a clip and writing a tape to storage.
//
// One worker thread runs jobs in the order they were started. A job has two halves:
// `work` runs on the worker and must only touch what it was given (copies, and objects that
// say they are thread-safe); `done` runs later on the UI thread, from poll(), and applies
// the result. So a frame never waits for the render or for the SD card, and nothing the
// rooms read changes under them.
//
// With `inlineNow`, start() runs both halves before it returns. Scripted runs and tests use
// that so their results never depend on how fast the worker happened to be.
#pragma once

#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>

namespace nr {

class Jobs {
public:
    using Fn = std::function<void()>;

    Jobs();
    ~Jobs();   // finishes every job first, `done` included

    Jobs(const Jobs&) = delete;
    Jobs& operator=(const Jobs&) = delete;

    // All three are for the UI thread.
    void start(Fn work, Fn done, bool inlineNow);
    // Runs `done` for each job whose work has finished. Call once per frame.
    void poll();
    // Waits for every job that was started and runs its `done`.
    void finish();
    // True while a started job has not had its `done` run.
    bool busy() const { return outstanding_ > 0; }

private:
    struct Job {
        Fn work, done;
    };

    void run();

    std::thread thread_;
    std::mutex mutex_;
    std::condition_variable wake_, finished_;
    std::deque<Job> waiting_;   // work not yet run
    std::deque<Fn> ready_;      // `done` halves whose work has run
    int working_ = 0;           // jobs waiting or being worked on
    bool quit_ = false;
    int outstanding_ = 0;       // UI thread only
};

}  // namespace nr
