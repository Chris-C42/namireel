// SPDX-License-Identifier: GPL-3.0-or-later
// The ALSA capture device (wave 6; platform/capture_device.h). A PCM of its own in the capture
// direction, read by a thread of its own at normal priority (the playback thread keeps its
// real-time priority to itself). Each period is converted from S16 to float, the wanted channel
// is written to the ring, and the statistics are kept. An overrun (the thread was late) is
// recovered and counted; nothing is ever written to the mixer.
//
// Standing by (wave 7). Opening the stream disturbs playback on the same sound card, so the
// app opens it once at start-up (standBy) and it then runs for as long as the app does: the
// thread keeps reading, and throws away what it reads until open() says it is wanted. open()
// and close() are then two flags and never reach the sound card. Without standBy(), or if
// the standing stream has failed, open() opens the device on demand as wave 6 did.
#include "platform/capture_device.h"

#include <atomic>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <thread>
#include <vector>

#include <alsa/asoundlib.h>

#include "core/stream_clock.h"
#include "core/types.h"

namespace nr {
namespace plat {

namespace {

constexpr unsigned kPeriod = 1024;   // frames per read: about 21 ms
constexpr unsigned kPeriods = 4;
constexpr int kWaitMs = 100;         // longest wait for a period, so close() is never stuck

class AlsaCapture : public PlatformCapture {
public:
    explicit AlsaCapture(const std::string& device) : device_(device), ring_(1u << 17) {
        const char* env = std::getenv("NR_CAPTURE_DEVICE");
        if (device_.empty() && env && *env) device_ = env;
        const char* ch = std::getenv("NR_CAPTURE_CHANNEL");
        if (ch && std::strcmp(ch, "mix") == 0) channel_ = -1;
        else if (ch && *ch) channel_ = std::atoi(ch) == 1 ? 1 : 0;
    }
    ~AlsaCapture() override { shut(); }

    bool standBy(std::string& error) override {
        if (standing_ && pcm_ && !failed_.load()) return true;
        shut();
        wanted_.store(false);
        if (!openDevice(error)) return false;
        standing_ = true;
        return true;
    }

    bool standingBy() const override { return standing_ && pcm_ != nullptr && !failed_.load(); }

    bool open(std::string& error) override {
        if (standingBy()) {
            // The stream is running already: from here on, keep what it hears.
            ring_.drain();
            {
                std::lock_guard<std::mutex> lock(statsMutex_);
                stats_ = CaptureStats();
                stats_.channels = channels_;
            }
            wanted_.store(true);
            return true;
        }
        // On demand, as before (and after a standing stream has failed: once more from scratch).
        shut();
        wanted_.store(true);
        if (openDevice(error)) return true;
        wanted_.store(false);
        return false;
    }

    void close() override {
        if (standingBy()) {
            wanted_.store(false);   // the stream stays; what it hears is thrown away again
            return;
        }
        shut();
    }

    bool isOpen() const override { return pcm_ != nullptr && !failed_.load() && wanted_.load(); }
    uint32_t read(float* out, uint32_t count) override { return ring_.read(out, count); }
    uint32_t dropped() const override { return ring_.dropped(); }

    std::string describe() const override {
        char buf[200];
        const char* which = channel_ < 0 ? "both channels mixed" : (channel_ == 0 ? "the left channel" : "the right channel");
        std::snprintf(buf, sizeof buf, "alsa %s, %u Hz, %d channel%s, %s%s", opened_.c_str(), rate_, channels_,
                      channels_ == 1 ? "" : "s", channels_ == 1 ? "mono" : which, standing_ ? ", standing by since start-up" : "");
        return buf;
    }

    CaptureStats stats() const override {
        std::lock_guard<std::mutex> lock(statsMutex_);
        return stats_;
    }

    CaptureTiming timing() const override {
        CaptureTiming t;
        t.framesAtZero = clock_.framesAtZero();
        t.restarts = clock_.restarts();
        // The ring's newest sample is frame ringEnd_ - 1, so its oldest is that many back as
        // the ring holds. The reading thread changes both between two bumps of ringSeq_.
        for (int tries = 0; tries < 16; ++tries) {
            const uint32_t before = ringSeq_.load(std::memory_order_acquire);
            if (before & 1u) continue;
            const int64_t end = ringEnd_.load(std::memory_order_relaxed);
            const uint32_t have = ring_.available();
            if (ringSeq_.load(std::memory_order_acquire) != before) continue;
            t.nextFrame = end - int64_t(have);
            t.known = clock_.known() && end > 0;
            break;
        }
        return t;
    }

private:
    // Opens the first PCM of the chain that works and starts the reading thread.
    bool openDevice(std::string& error) {
        std::vector<std::string> names;
        if (!device_.empty()) names.push_back(device_);
        names.push_back("hw:audiocodec,0");
        names.push_back("plughw:audiocodec,0");
        names.push_back("default");
        std::string why;
        for (const std::string& name : names) {
            if (openOne(name, why)) {
                opened_ = name;
                break;
            }
            error += name + ": " + why + "; ";
        }
        if (!pcm_) return false;
        error.clear();
        ring_.drain();
        {
            std::lock_guard<std::mutex> lock(statsMutex_);
            stats_ = CaptureStats();
            stats_.channels = channels_;
        }
        quit_.store(false);
        thread_ = std::thread([this] { run(); });
        return true;
    }

    // Really stops and closes the stream.
    void shut() {
        if (thread_.joinable()) {
            quit_.store(true);
            thread_.join();
        }
        if (pcm_) {
            snd_pcm_drop(pcm_);
            snd_pcm_close(pcm_);
            pcm_ = nullptr;
        }
        standing_ = false;
    }

    bool openOne(const std::string& name, std::string& why) {
        snd_pcm_t* pcm = nullptr;
        int rc = snd_pcm_open(&pcm, name.c_str(), SND_PCM_STREAM_CAPTURE, 0);
        if (rc < 0) {
            why = snd_strerror(rc);
            return false;
        }
        snd_pcm_hw_params_t* hw;
        snd_pcm_hw_params_alloca(&hw);
        unsigned rate = kSampleRate;
        snd_pcm_uframes_t period = kPeriod;
        unsigned periods = kPeriods;
        int channels = 2;
        const bool ok =
            snd_pcm_hw_params_any(pcm, hw) >= 0 &&
            snd_pcm_hw_params_set_access(pcm, hw, SND_PCM_ACCESS_RW_INTERLEAVED) >= 0 &&
            snd_pcm_hw_params_set_format(pcm, hw, SND_PCM_FORMAT_S16_LE) >= 0 &&
            (snd_pcm_hw_params_set_channels(pcm, hw, 2) >= 0 ||
             (channels = 1, snd_pcm_hw_params_set_channels(pcm, hw, 1) >= 0)) &&
            snd_pcm_hw_params_set_rate_near(pcm, hw, &rate, nullptr) >= 0 && rate == (unsigned)kSampleRate &&
            snd_pcm_hw_params_set_period_size_near(pcm, hw, &period, nullptr) >= 0 &&
            snd_pcm_hw_params_set_periods_near(pcm, hw, &periods, nullptr) >= 0 && snd_pcm_hw_params(pcm, hw) >= 0;
        if (!ok) {
            why = rate != (unsigned)kSampleRate ? "not 48 kHz" : "no format it can record in";
            snd_pcm_close(pcm);
            return false;
        }
        snd_pcm_hw_params_get_period_size(hw, &period, nullptr);
        if ((rc = snd_pcm_prepare(pcm)) < 0 || (rc = snd_pcm_start(pcm)) < 0) {
            why = snd_strerror(rc);
            snd_pcm_close(pcm);
            return false;
        }
        pcm_ = pcm;
        channels_ = channels;
        rate_ = rate;
        period_ = period;
        failed_.store(false);
        return true;
    }

    void run() {
        std::vector<int16_t> in((size_t)period_ * (size_t)channels_);
        std::vector<float> mono((size_t)period_);
        int64_t framesRead = 0;    // every frame read from the stream since it was opened
        while (!quit_.load()) {
            const int ready = snd_pcm_wait(pcm_, kWaitMs);
            if (ready == 0) continue;   // nothing yet: look at quit_ again
            snd_pcm_sframes_t got = snd_pcm_readi(pcm_, in.data(), period_);
            if (got == -EAGAIN) continue;
            if (got < 0) {
                // An overrun (or a suspend): recover and go on; count it.
                if (snd_pcm_recover(pcm_, (int)got, 1) < 0) {
                    failed_.store(true);
                    return;
                }
                snd_pcm_start(pcm_);
                clock_.reset();   // frames were lost: the stream's place in time is not what it was
                std::lock_guard<std::mutex> lock(statsMutex_);
                ++stats_.overruns;
                continue;
            }
            // Where the stream is now: what has been read plus what still waits in the device
            // is the frame at the converter (for recording in time with the tape).
            framesRead += got;
            const snd_pcm_sframes_t waiting = snd_pcm_avail(pcm_);
            if (waiting >= 0) clock_.add(double(framesRead + int64_t(waiting)), steadySeconds(), double(rate_));
            if (!wanted_.load(std::memory_order_relaxed)) continue;   // standing by: nobody is listening
            const int n = (int)got, ch = channels_;
            float peak[2] = {0.f, 0.f};
            double sq[2] = {0.0, 0.0};
            for (int i = 0; i < n; ++i) {
                float v[2] = {0.f, 0.f};
                for (int c = 0; c < ch; ++c) {
                    v[c] = float(in[(size_t)i * (size_t)ch + (size_t)c]) * (1.f / 32768.f);
                    peak[c] = std::fmax(peak[c], std::fabs(v[c]));
                    sq[c] += double(v[c]) * double(v[c]);
                }
                mono[(size_t)i] = ch == 1 ? v[0] : (channel_ < 0 ? 0.5f * (v[0] + v[1]) : v[channel_]);
            }
            // The samples and the stream frame they end at change together, as timing() sees it.
            ringSeq_.fetch_add(1, std::memory_order_acq_rel);
            const uint32_t fitted = ring_.write(mono.data(), (uint32_t)n);
            ringEnd_.store(framesRead - int64_t(n) + int64_t(fitted), std::memory_order_relaxed);
            ringSeq_.fetch_add(1, std::memory_order_acq_rel);
            std::lock_guard<std::mutex> lock(statsMutex_);
            stats_.frames += n;
            for (int c = 0; c < ch; ++c) {
                stats_.peak[c] = std::fmax(stats_.peak[c], peak[c]);
                stats_.sumSquares[c] += sq[c];
            }
        }
    }

    std::string device_, opened_;
    snd_pcm_t* pcm_ = nullptr;
    int channels_ = 2, channel_ = 0;
    unsigned rate_ = kSampleRate;
    snd_pcm_uframes_t period_ = kPeriod;
    CaptureRing ring_;
    std::thread thread_;
    std::atomic<bool> quit_{false}, failed_{false};
    std::atomic<bool> wanted_{false};   // what the stream hears is kept (open() ... close())
    StreamClock clock_;                 // where the stream is in time (the reading thread feeds it)
    std::atomic<int64_t> ringEnd_{0};   // the stream frame just past the newest sample in the ring
    std::atomic<uint32_t> ringSeq_{0};  // odd while the reading thread changes the ring and ringEnd_
    bool standing_ = false;             // the stream was opened by standBy() and stays open
    mutable std::mutex statsMutex_;
    CaptureStats stats_;
};

}  // namespace

std::string alsaPointerProbe(const std::string& device) {
    const std::string name = device.empty() ? "hw:audiocodec,0" : device;
    snd_pcm_t* pcm = nullptr;
    int rc = snd_pcm_open(&pcm, name.c_str(), SND_PCM_STREAM_CAPTURE, 0);
    if (rc < 0) return "the position probe could not open " + name + ": " + snd_strerror(rc);
    snd_pcm_hw_params_t* hw;
    snd_pcm_hw_params_alloca(&hw);
    unsigned rate = kSampleRate;
    snd_pcm_uframes_t period = kPeriod;
    unsigned periods = 8;
    const bool ok = snd_pcm_hw_params_any(pcm, hw) >= 0 &&
                    snd_pcm_hw_params_set_access(pcm, hw, SND_PCM_ACCESS_RW_INTERLEAVED) >= 0 &&
                    snd_pcm_hw_params_set_format(pcm, hw, SND_PCM_FORMAT_S16_LE) >= 0 &&
                    (snd_pcm_hw_params_set_channels(pcm, hw, 2) >= 0 || snd_pcm_hw_params_set_channels(pcm, hw, 1) >= 0) &&
                    snd_pcm_hw_params_set_rate_near(pcm, hw, &rate, nullptr) >= 0 &&
                    snd_pcm_hw_params_set_period_size_near(pcm, hw, &period, nullptr) >= 0 &&
                    snd_pcm_hw_params_set_periods_near(pcm, hw, &periods, nullptr) >= 0 && snd_pcm_hw_params(pcm, hw) >= 0;
    if (!ok || snd_pcm_prepare(pcm) < 0 || snd_pcm_start(pcm) < 0) {
        snd_pcm_close(pcm);
        return "the position probe could not set up " + name;
    }
    snd_pcm_hw_params_get_period_size(hw, &period, nullptr);
    // Ask about four times a millisecond for 80 ms: nothing is read, so the count only grows.
    long steps = 0, smallest = 0, largest = 0, last = -1, asked = 0;
    for (int i = 0; i < 320; ++i) {
        const snd_pcm_sframes_t avail = snd_pcm_avail(pcm);
        if (avail < 0) break;
        ++asked;
        if (last >= 0 && avail != last) {
            const long step = long(avail) - last;
            if (steps == 0 || step < smallest) smallest = step;
            if (step > largest) largest = step;
            ++steps;
        }
        last = long(avail);
        std::this_thread::sleep_for(std::chrono::microseconds(250));
    }
    snd_pcm_drop(pcm);
    snd_pcm_close(pcm);
    char buf[320];
    if (steps == 0) {
        std::snprintf(buf, sizeof buf, "position probe: asked %ld times and the position never moved", asked);
    } else {
        const bool live = largest < long(period) / 2;
        std::snprintf(buf, sizeof buf,
                      "position probe: %s, %ld frames a period: asked %ld times in 80 ms, the position moved %ld times, by %ld to "
                      "%ld frames: %s",
                      name.c_str(), long(period), asked, steps, smallest, largest,
                      live ? "it is read from the hardware whenever it is asked for" : "it only moves when a period interrupt is handled");
    }
    return buf;
}

std::unique_ptr<PlatformCapture> makeAlsaCapture(const std::string& device) {
    return std::unique_ptr<PlatformCapture>(new AlsaCapture(device));
}

}  // namespace plat
}  // namespace nr
