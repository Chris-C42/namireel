// SPDX-License-Identifier: GPL-3.0-or-later
// Sound in: the microphone, as the platform layer offers it to the app (wave 6).
//
// A CaptureDevice is opened only while it is wanted (the record panel is up), on a stream and a
// thread of its own beside the playback device, which it never touches: it neither changes the
// mixer nor takes part in the output's timing. Its thread writes what it hears into a
// CaptureRing; the app reads from the ring on the UI thread, once a frame. Everything is mono
// float at kSampleRate: the device picks or mixes its channels (on the Brick Pro, the left
// capture channel, MIC1, where the microphone is).
//
// Header only and free of SDL and ALSA, so the app (which must not see the platform) and the
// platform (which must not see the app) can share it.
#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>

namespace nr {

// A ring of mono float samples for one writer thread (the device) and one reader thread (the
// app). Neither side waits, allocates, or locks. When the reader falls behind by the whole
// ring, the writer drops what does not fit and counts it.
class CaptureRing {
public:
    // The capacity is rounded up to a power of two.
    explicit CaptureRing(uint32_t capacity = 1u << 17) {
        uint32_t n = 2;
        while (n < capacity) n <<= 1;
        mask_ = n - 1;
        buf_.reset(new float[n]);
    }

    // ---- writer ----
    // Adds up to `count` samples; returns how many fitted (the rest are counted as dropped).
    uint32_t write(const float* in, uint32_t count) {
        const uint32_t h = head_.load(std::memory_order_relaxed);
        const uint32_t free = mask_ + 1 - (h - tail_.load(std::memory_order_acquire));
        const uint32_t n = count < free ? count : free;
        for (uint32_t i = 0; i < n; ++i) buf_[(h + i) & mask_] = in[i];
        head_.store(h + n, std::memory_order_release);
        if (n < count) dropped_.fetch_add(count - n, std::memory_order_relaxed);
        return n;
    }

    // ---- reader ----
    // Takes up to `count` of the oldest samples; returns how many.
    uint32_t read(float* out, uint32_t count) {
        const uint32_t t = tail_.load(std::memory_order_relaxed);
        const uint32_t have = head_.load(std::memory_order_acquire) - t;
        const uint32_t n = count < have ? count : have;
        for (uint32_t i = 0; i < n; ++i) out[i] = buf_[(t + i) & mask_];
        tail_.store(t + n, std::memory_order_release);
        return n;
    }
    // Throws away whatever is waiting.
    void drain() { tail_.store(head_.load(std::memory_order_acquire), std::memory_order_release); }
    uint32_t available() const { return head_.load(std::memory_order_acquire) - tail_.load(std::memory_order_relaxed); }

    // Either side.
    uint32_t capacity() const { return mask_ + 1; }
    uint32_t dropped() const { return dropped_.load(std::memory_order_relaxed); }

private:
    std::atomic<uint32_t> head_{0};   // next slot to write; only the writer stores it
    char pad_[60];                    // keep the two counters on separate cache lines
    std::atomic<uint32_t> tail_{0};   // next slot to read; only the reader stores it
    std::atomic<uint32_t> dropped_{0};
    uint32_t mask_ = 0;
    std::unique_ptr<float[]> buf_;
};

// Where what read() hands out sits in the device's stream, and where that stream is in time
// (wave 7: a recording from the microphone has to land on the tape where it was performed;
// core/stream_clock.h has the arithmetic). The stream's frames are counted from when the
// device started: `nextFrame` is the count of the sample the next read() will hand out first,
// and every sample after it is the next frame, unless dropped() has moved.
struct CaptureTiming {
    bool known = false;          // false: the device cannot say; the app falls back on a guess
    int64_t nextFrame = 0;
    double framesAtZero = 0.0;   // the frame being heard at steady time t is framesAtZero + t * kSampleRate
    uint32_t restarts = 0;       // times the stream has lost frames (an overrun) since it started
};

// The microphone. open() and close() are for the UI thread, as is read(); the device's own
// thread fills the ring in between.
class CaptureDevice {
public:
    virtual ~CaptureDevice() {}
    // See CaptureTiming. UI thread, while open.
    virtual CaptureTiming timing() const { return CaptureTiming(); }
    // Starts capturing (mono, kSampleRate) into a fresh ring. False, with the reason in `error`,
    // when there is no such device or it will not open.
    virtual bool open(std::string& error) = 0;
    // Stops and closes it; returns once its thread has finished. Harmless when not open.
    virtual void close() = 0;
    virtual bool isOpen() const = 0;
    // Takes up to `count` samples that have arrived; returns how many.
    virtual uint32_t read(float* out, uint32_t count) = 0;
    // Samples lost because they were not read in time, since open().
    virtual uint32_t dropped() const = 0;
    // For the log: "alsa hw:audiocodec,0 (left channel)", "sdl: <device name>".
    virtual std::string describe() const = 0;
};

}  // namespace nr
