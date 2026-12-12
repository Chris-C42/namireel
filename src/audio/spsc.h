// SPDX-License-Identifier: GPL-3.0-or-later
// A fixed-size queue for exactly one writer thread and one reader thread. Neither side ever
// waits, allocates, or takes a lock, so either end may be the audio thread.
#pragma once

#include <atomic>
#include <cstdint>
#include <memory>

namespace nr {

template <typename T>
class SpscQueue {
public:
    // The capacity is rounded up to a power of two. T must be cheap to copy.
    explicit SpscQueue(uint32_t capacity) {
        uint32_t n = 2;
        while (n < capacity) n <<= 1;
        mask_ = n - 1;
        buf_.reset(new T[n]);
    }

    // ---- writer side ----
    bool full() const {
        return head_.load(std::memory_order_relaxed) - tail_.load(std::memory_order_acquire) > mask_;
    }
    bool push(const T& v) {
        const uint32_t h = head_.load(std::memory_order_relaxed);
        if (h - tail_.load(std::memory_order_acquire) > mask_) return false;
        buf_[h & mask_] = v;
        head_.store(h + 1, std::memory_order_release);
        return true;
    }

    // ---- reader side ----
    // The oldest item without removing it, or nullptr when the queue is empty.
    const T* front() const {
        const uint32_t t = tail_.load(std::memory_order_relaxed);
        if (t == head_.load(std::memory_order_acquire)) return nullptr;
        return &buf_[t & mask_];
    }
    void pop() { tail_.store(tail_.load(std::memory_order_relaxed) + 1, std::memory_order_release); }
    bool pop(T& out) {
        const T* f = front();
        if (!f) return false;
        out = *f;
        pop();
        return true;
    }

    uint32_t capacity() const { return mask_ + 1; }

private:
    std::atomic<uint32_t> head_{0};   // next slot to write; only the writer stores it
    char pad_[60];                    // keep the two counters on separate cache lines
    std::atomic<uint32_t> tail_{0};   // next slot to read; only the reader stores it
    uint32_t mask_ = 0;
    std::unique_ptr<T[]> buf_;
};

}  // namespace nr
