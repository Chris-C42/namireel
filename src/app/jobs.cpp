// SPDX-License-Identifier: GPL-3.0-or-later
#include "app/jobs.h"

#include <utility>

namespace nr {

Jobs::Jobs() {}

Jobs::~Jobs() {
    finish();
    {
        std::lock_guard<std::mutex> lock(mutex_);
        quit_ = true;
    }
    wake_.notify_all();
    if (thread_.joinable()) thread_.join();
}

void Jobs::start(Fn work, Fn done, bool inlineNow) {
    if (inlineNow) {
        finish();   // keep the order: anything already started lands first
        if (work) work();
        if (done) done();
        return;
    }
    ++outstanding_;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        Job job;
        job.work = std::move(work);
        job.done = std::move(done);
        waiting_.push_back(std::move(job));
        ++working_;
    }
    if (!thread_.joinable()) thread_ = std::thread([this] { run(); });
    wake_.notify_one();
}

void Jobs::run() {
    for (;;) {
        Job job;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            while (waiting_.empty() && !quit_) wake_.wait(lock);
            if (waiting_.empty()) return;
            job = std::move(waiting_.front());
            waiting_.pop_front();
        }
        if (job.work) job.work();
        {
            std::lock_guard<std::mutex> lock(mutex_);
            ready_.push_back(std::move(job.done));
            --working_;
        }
        finished_.notify_all();
    }
}

void Jobs::poll() {
    if (outstanding_ == 0) return;
    for (;;) {
        Fn done;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (ready_.empty()) return;
            done = std::move(ready_.front());
            ready_.pop_front();
        }
        --outstanding_;
        if (done) done();
    }
}

void Jobs::finish() {
    while (outstanding_ > 0) {
        {
            std::unique_lock<std::mutex> lock(mutex_);
            while (ready_.empty() && working_ > 0) finished_.wait(lock);
        }
        poll();
    }
}

}  // namespace nr
