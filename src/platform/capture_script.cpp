// SPDX-License-Identifier: GPL-3.0-or-later
// The scripted run's microphone (platform/capture_device.h): a soft hum with a little breath in
// it, generated a screen frame at a time in virtual time, so a run that records gives the same
// sample every time. No thread: the runner feeds it on the UI thread before each frame.
#include <cmath>
#include <cstdint>

#include "core/types.h"
#include "platform/capture_device.h"

namespace nr {
namespace plat {

namespace {

class Hum : public ScriptCapture {
public:
    bool open(std::string&) override {
        open_ = true;
        ring_.drain();
        stats_ = CaptureStats();
        stats_.channels = 1;
        return true;
    }
    void close() override { open_ = false; }
    bool isOpen() const override { return open_; }
    uint32_t read(float* out, uint32_t count) override { return ring_.read(out, count); }
    uint32_t dropped() const override { return ring_.dropped(); }
    std::string describe() const override { return "script: a soft hum"; }
    CaptureStats stats() const override { return stats_; }

    void hear(int frames) override {
        if (!open_) return;
        float buf[1024];
        while (frames > 0) {
            const int n = frames < 1024 ? frames : 1024;
            for (int i = 0; i < n; ++i, ++t_) {
                const double t = double(t_) / double(kSampleRate);
                // 196 Hz (G3) with two overtones, swelling a little, and a whisper of noise.
                const double swell = 0.6 + 0.4 * std::sin(6.283185307179586 * 0.5 * t);
                double x = std::sin(6.283185307179586 * 196.0 * t) + 0.3 * std::sin(6.283185307179586 * 392.0 * t) +
                           0.1 * std::sin(6.283185307179586 * 588.0 * t);
                noise_ = noise_ * 1664525u + 1013904223u;
                x = 0.04 * swell * x + 0.002 * (double(noise_ >> 8) / 8388608.0 - 1.0);
                buf[i] = float(x);
                stats_.peak[0] = std::fmax(stats_.peak[0], std::fabs(buf[i]));
                stats_.sumSquares[0] += x * x;
            }
            ring_.write(buf, (uint32_t)n);
            stats_.frames += n;
            frames -= n;
        }
    }

private:
    bool open_ = false;
    CaptureRing ring_{1u << 16};
    CaptureStats stats_;
    long t_ = 0;
    uint32_t noise_ = 12345u;
};

}  // namespace

std::unique_ptr<ScriptCapture> makeScriptCapture() { return std::unique_ptr<ScriptCapture>(new Hum()); }

}  // namespace plat
}  // namespace nr
