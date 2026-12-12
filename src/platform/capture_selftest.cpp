// SPDX-License-Identifier: GPL-3.0-or-later
// --self-test-capture (wave 6): open the microphone, record one second, say what it heard.
//
//   namireel --self-test-capture
//
// Prints the device, then for each of its channels the peak and the RMS in dBFS, then the same
// for the mono stream the app records from, the overruns, and the samples dropped; how long
// opening and closing the device took, and how long they take once it stands by (wave 7: the
// UI thread pays for them). No window and no sound out; the mixer is not touched. Returns 0
// when about a second was recorded, whatever it held (a quiet room is a pass), 1 when the
// device would not open or gave too little.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <thread>
#include <vector>

#include "core/types.h"
#include "platform/capture_device.h"

namespace nr {
namespace plat {

namespace {

double dbfs(double v) { return v > 1e-9 ? 20.0 * std::log10(v) : -180.0; }

}  // namespace

int runCaptureSelfTest(bool alsa) {
    std::unique_ptr<PlatformCapture> dev = makeCapture(alsa);
    std::string error;
    const auto msSince = [](std::chrono::steady_clock::time_point t) {
        return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count();
    };
    const auto opening = std::chrono::steady_clock::now();
    const bool opened = dev->open(error);
    const double openMs = msSince(opening);
    if (!opened) {
        std::printf("namireel: capture self-test: no microphone (%s)\n", error.c_str());
        std::fflush(stdout);
        return 1;
    }
    std::printf("namireel: capture: %s\n", dev->describe().c_str());
    const size_t want = size_t(kSampleRate);   // one second
    std::vector<float> got;
    got.reserve(want + 4096);
    std::vector<float> buf(4096);
    const auto start = std::chrono::steady_clock::now();
    while (got.size() < want) {
        const uint32_t n = dev->read(buf.data(), (uint32_t)buf.size());
        got.insert(got.end(), buf.begin(), buf.begin() + n);
        if (n == 0) std::this_thread::sleep_for(std::chrono::milliseconds(10));
        if (std::chrono::steady_clock::now() - start > std::chrono::seconds(3)) break;
    }
    const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    const CaptureStats st = dev->stats();
    const uint32_t dropped = dev->dropped();
    const auto closing = std::chrono::steady_clock::now();
    dev->close();
    const double closeMs = msSince(closing);
    if (got.size() > want) got.resize(want);

    std::printf("namireel: capture: %ld frames from the device in %.2f s\n", st.frames, took);
    for (int c = 0; c < st.channels && c < 2; ++c) {
        const double rms = st.frames > 0 ? std::sqrt(st.sumSquares[c] / double(st.frames)) : 0.0;
        std::printf("namireel: capture: channel %d: peak %.1f dBFS, rms %.1f dBFS\n", c, dbfs(st.peak[c]), dbfs(rms));
    }
    double peak = 0.0, sq = 0.0;
    for (float x : got) {
        peak = std::fmax(peak, std::fabs(double(x)));
        sq += double(x) * double(x);
    }
    const double rms = got.empty() ? 0.0 : std::sqrt(sq / double(got.size()));
    std::printf("namireel: capture: what the app records (mono): %zu frames, peak %.1f dBFS, rms %.1f dBFS\n",
                got.size(), dbfs(peak), dbfs(rms));
    std::printf("namireel: capture: %u overruns, %u samples dropped\n", st.overruns, dropped);
    std::printf("namireel: capture: opening the device took %.1f ms and closing it %.1f ms, on the thread that asked\n", openMs, closeMs);
    const bool ok = got.size() >= want * 9 / 10;
#if defined(NR_HAVE_ALSA) && NR_HAVE_ALSA
    // How the sound card reports its position between interrupts (platform/alsa_audio.cpp
    // waits for room by its own clock, which only helps if the position is live).
    if (alsa) std::printf("namireel: capture: %s\n", alsaPointerProbe("").c_str());
#endif
    {
        // The same once the stream stands by, as the app keeps it: two flags.
        std::string why;
        if (dev->standBy(why)) {
            const auto a = std::chrono::steady_clock::now();
            const bool again = dev->open(why);
            const double openStanding = msSince(a);
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            float some[512];
            const uint32_t n = dev->read(some, 512);
            const auto b = std::chrono::steady_clock::now();
            dev->close();
            const double closeStanding = msSince(b);
            std::printf("namireel: capture: standing by, opening took %.3f ms and closing %.3f ms (%s; %u frames in the first 100 ms)\n",
                        openStanding, closeStanding, again ? "opened" : "did not open", n);
        } else {
            std::printf("namireel: capture: this device does not stand by (%s)\n", why.empty() ? "not supported" : why.c_str());
        }
    }
    std::printf("namireel: capture self-test: %s\n", ok ? "recorded" : "FAILED: too little arrived");
    std::fflush(stdout);
    return ok ? 0 : 1;
}

}  // namespace plat
}  // namespace nr
