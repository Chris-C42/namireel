// SPDX-License-Identifier: GPL-3.0-or-later
// Where a sound stream is in time (wave 7, for recording the microphone in time with the
// tape). A stream's frames go by at the sample rate, so "which frame is at the converter
// right now" is a straight line against the steady clock:
//
//     frame(t) = framesAtZero + t * rate        (t in seconds on the steady clock)
//
// and one number, framesAtZero, places the stream. The playback stream and the capture stream
// of one sound card run from the same sample clock, so the difference of their two numbers
// is how many frames apart they are, for as long as neither stops and starts again.
//
// A device's thread feeds a StreamClock with what the card reports each period: a frame count
// and the time it was read. The card reports its position in steps (32 frames on the Brick
// Pro) and always the lower edge, and a thread may be held up between asking and looking at
// the clock; both make a reading come out too low, never too high. So the clock keeps the
// highest of the last readings, which is the one that caught a step just as it happened.
//
// One thread writes (add, reset); any thread reads (known, framesAtZero).
#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>

namespace nr {

// Seconds on the steady clock, as the stream clocks count them.
inline double steadySeconds() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

class StreamClock {
public:
    static constexpr int kReadings = 48;   // about a quarter of a second of 5 ms periods; a second of 21 ms ones

    // ---- the device's thread ----
    // The stream's frame `frames` was at the converter at steady time `seconds`.
    void add(double frames, double seconds, double rate) {
        ring_[at_] = frames - seconds * rate;
        at_ = (at_ + 1) % kReadings;
        if (count_ < kReadings) ++count_;
        double best = ring_[0];
        for (int i = 1; i < count_; ++i) best = ring_[i] > best ? ring_[i] : best;
        store(best);
        if (count_ >= kMinReadings) known_.store(true, std::memory_order_release);
    }
    // The stream stopped and started again (an underrun, an overrun): what was known is void.
    void reset() {
        known_.store(false, std::memory_order_release);
        count_ = at_ = 0;
        restarts_.fetch_add(1, std::memory_order_relaxed);
    }

    // ---- any thread ----
    bool known() const { return known_.load(std::memory_order_acquire); }
    double framesAtZero() const {
        const uint64_t bits = bits_.load(std::memory_order_relaxed);
        double v;
        std::memcpy(&v, &bits, sizeof v);
        return v;
    }
    // Times the stream has stopped and started again: a change means frames went missing.
    uint32_t restarts() const { return restarts_.load(std::memory_order_relaxed); }

private:
    static constexpr int kMinReadings = 8;
    void store(double v) {
        uint64_t bits;
        std::memcpy(&bits, &v, sizeof bits);
        bits_.store(bits, std::memory_order_relaxed);
    }
    double ring_[kReadings] = {};
    int at_ = 0, count_ = 0;
    std::atomic<uint64_t> bits_{0};
    std::atomic<bool> known_{false};
    std::atomic<uint32_t> restarts_{0};
};

}  // namespace nr
