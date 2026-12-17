// SPDX-License-Identifier: GPL-3.0-or-later
// A sound output that pulls audio from a callback. SDL is the backend on the desktop; ALSA,
// opening the codec directly, is the backend on the handheld.
#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>

namespace nr {
namespace plat {

struct AudioFormat {
    int sampleRate = 48000;
    int channels = 2;
    int bufferFrames = 512;   // frames per callback (a request when opening)
};

// Called on the device's audio thread. `out` takes frames * channels interleaved floats.
// `in` is the input for the same frames, or nullptr when the device has none.
typedef void (*AudioRenderFn)(void* user, float* out, int frames, const float* in);

class AudioDevice {
public:
    virtual ~AudioDevice() {}

    // Opens the device paused. The sample rate and channel count are always as asked
    // (the backend converts if it has to); the buffer size may differ.
    virtual bool open(const AudioFormat& want, AudioRenderFn render, void* user, std::string& error) = 0;
    virtual void start() = 0;
    virtual void stop() = 0;    // returns once the callback is no longer running
    virtual void close() = 0;

    virtual AudioFormat format() const = 0;     // what open() obtained
    // The best figure the backend has for the delay from callback to output, in frames.
    virtual int latencyFrames() const = 0;
    virtual const char* backendName() const = 0;
    // Times the output ran dry since start(), where the backend can tell (ALSA can).
    virtual uint64_t underruns() const { return 0; }
    // Times since start() that the device had room but its wake-up had not come, so that the
    // audio thread's own clock had to wake it (ALSA; see alsa_audio.cpp).
    virtual uint64_t lateWakes() const { return 0; }
    // Where the output stream is in time (core/stream_clock.h), counted in the frames the
    // render callback has been asked for since start(). False when the backend cannot say.
    virtual bool outputTiming(double& framesAtZero, uint32_t& restarts) const {
        (void)framesAtZero;
        (void)restarts;
        return false;
    }
    // A backend that can move the sound while it plays (ALSA: to a Bluetooth headset and back)
    // counts the moves here; latencyFrames() and onBluetooth() are then worth asking again.
    virtual uint32_t routeChanges() const { return 0; }
    virtual bool onBluetooth() const { return false; }
};

std::unique_ptr<AudioDevice> makeSdlAudioDevice();

// The ALSA backend (Linux builds only; see alsa_audio.cpp). The period is the
// AudioFormat's bufferFrames; the device buffer holds `periods` of them, and that whole
// buffer is the latency it reports.
struct AlsaSettings {
    std::string device;   // an ALSA PCM name; "" = the Brick Pro's codec through softvol, then fallbacks
    int periods = 3;
    int priority = 50;    // SCHED_FIFO priority of the audio thread; 0 = normal scheduling
    int cpu = -1;         // pin the audio thread to this CPU; -1 = any
    uint64_t cpus = 0;    // without `cpu`: the processors it keeps to, one bit each; 0 = any
    // After the device has had no room, the thread waits for its wake-up no longer than the
    // room should take to appear plus this many milliseconds, then looks for itself. -1: wait
    // for the device however long it takes (as before wave 7).
    int ownClockMs = 1;
    // Bluetooth headsets (platform/bt_route.h). The file in which the system names the headset
    // (/tmp/btdev_addr on the Brick Pro); "" = never look. While it names one and that one is
    // connected, the sound goes to it instead of `device` or the codec: from just after the
    // start, and when the headset comes or goes while the app runs. If its output cannot be
    // opened or breaks, the sound stays on or returns to the other, and the headset is looked
    // for again.
    std::string bluetoothMarker;
    // The headset's PCM; "" = the bluealsa PCM for the address in the marker. (The tests name
    // one that needs no headset.)
    std::string bluetoothPcm;
    // The headset's buffer, in periods of its own (10 ms each with bluealsa). Larger than the
    // codec's: Bluetooth is late by far more than this anyway, and a dropout there is long.
    int bluetoothPeriods = 4;
};
std::unique_ptr<AudioDevice> makeAlsaAudioDevice(const AlsaSettings& settings);

// Checks that alsa-lib accepts the in-memory softvol definition (for --self-test-audio).
bool alsaCheckConfig(std::string& error);

// Float samples to signed 16-bit, clipped to full scale. NaN becomes silence.
inline void floatToS16(const float* in, int16_t* out, size_t count) {
    for (size_t i = 0; i < count; ++i) {
        float v = in[i];
        if (!(v == v)) v = 0.f;
        v = v < -1.f ? -1.f : (v > 1.f ? 1.f : v);
        out[i] = int16_t(std::lrintf(v * 32767.f));
    }
}

}  // namespace plat
}  // namespace nr
