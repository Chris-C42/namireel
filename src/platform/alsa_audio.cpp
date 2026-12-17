// SPDX-License-Identifier: GPL-3.0-or-later
// The ALSA AudioDevice (Linux builds only; the default on the Brick Pro).
//
// The stock menu plays through dmix with about 85 ms of buffering, so this opens the codec
// itself: hw:audiocodec,0 behind a softvol stage bound to "Soft Volume Master", the control the
// volume keys move, so they keep working. The stage is defined in an in-memory configuration
// with the same control, range, and resolution as the system's own softvol; a mismatch would
// make alsa-lib replace the control and reset the volume. If that path cannot be opened, the
// fallbacks are plain hw:audiocodec,0 (the volume keys then do nothing), plughw:audiocodec,0,
// and "default". The log says which path was taken.
//
// One thread renders. Each period it calls the render callback for float frames, converts them
// to S16 with clipping, and writes them. The thread runs SCHED_FIFO at a moderate priority with
// flush-to-zero; the process's memory is locked once at the first start. Underruns are
// recovered and counted. A second thread at normal priority does the logging, so the audio
// thread never touches a file or a lock.
//
// Waiting for room (wave 7). The device wakes the thread from its period interrupt, and on the
// Brick Pro every device interrupt is handled by processor 0, which the stock firmware now and
// then stops for 15 ms (NOTES.md, 2026-12-10): three periods' wake-ups then arrive together,
// a moment after the buffer has run dry. So the thread does not wait for the device alone.
// The device announces room when a whole period is free, at its next period interrupt: at
// the latest one period after that much has played. The thread works out when that is and
// wakes by its own clock a millisecond later (AlsaSettings::ownClockMs), on a processor of
// its own, and tries the write again, which makes the kernel read the hardware's position
// for itself. While the device's wake-ups come on time its own clock never fires. Each time
// it does and finds room is counted as a late wake-up. Each underrun is logged with what led
// up to it: the callback before it, how long the thread then waited, and whether its own
// clock found room or not.
//
// Bluetooth headsets (0.8.3). The stock firmware names a headset in a file, and its own
// programs then play through that headset's "bluealsa" PCM (platform/bt_route.h). With
// AlsaSettings::bluetoothMarker set, this backend does the same, at the start and while it
// runs. Two things about the Brick Pro shape how:
//
//  - The file names the headset last used, connected or not. So the monitor thread, once a
//    second, asks bluealsa whether the headset is there: it opens the PCM without setting it up
//    and closes it again, which claims nothing and can be done as often as one likes.
//  - A bluealsa PCM must be opened, written to, and closed by one and the same thread. With the
//    handheld's alsa-lib (1.1.8), setting such a PCM up leaves its lock held by the thread that
//    did it; another thread that then writes to it waits for that lock for ever (0.8.2.1 did
//    exactly this: no sound, a tape that stood still, and an app that could not be left). So
//    the audio thread opens the headset's output itself when the monitor says the headset is
//    there, and closes it itself when it leaves it. While it opens it, the handheld's own
//    output plays out and falls silent for a moment.
//
// The handheld's own output is opened by the monitor and handed to the audio thread, which
// takes it between two blocks, so going back costs the headset's stream nothing it had not
// lost already. If the headset's output breaks while playing (it was switched off, or carried
// out of reach), or takes nothing for a second, the audio thread says so and holds still until
// the monitor hands it the handheld's own again, three seconds at the longest. What the app
// renders per callback stays the same whatever the output's own period is (bluealsa's is
// 10 ms). stop() waits five seconds for the audio thread and then leaves without it: whatever
// an output's own code may do, the app can always be left.
//
// Capture is not used yet. To add it: open a second Pcm with SND_PCM_STREAM_CAPTURE and the
// same period, snd_pcm_link() it to the output, read one period at the top of each loop, and
// pass it to the render callback as `in`.
#include "platform/audio_device.h"

#include <atomic>
#include <cerrno>
#include <cstdarg>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <pthread.h>
#include <sched.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <unistd.h>

#include <alsa/asoundlib.h>

#include "core/stream_clock.h"
#include "platform/bt_route.h"

#if defined(__x86_64__) || defined(__i386__)
#include <xmmintrin.h>
#endif

#ifndef MCL_ONFAULT
#define MCL_ONFAULT 4   // Linux 4.4 and later; older C libraries lack the name
#endif

namespace nr {
namespace plat {

namespace {

// The same definition as the system's softvol, so the control is shared, not replaced.
const char kSoftvolName[] = "namireel_out";
const char kSoftvolConfig[] =
    "pcm.namireel_out {\n"
    "    type softvol\n"
    "    slave.pcm { type hw card audiocodec device 0 }\n"
    "    control { name \"Soft Volume Master\" card audiocodec }\n"
    "    min_dB -51.0\n"
    "    max_dB 0.0\n"
    "    resolution 256\n"
    "}\n";

const int kWaitMs = 200;   // longest wait for room in the buffer, so stop() is never stuck

// What led up to one underrun or suspend, from the audio thread to the monitor's log.
struct XrunNote {
    double at = 0.0;           // seconds since start()
    bool suspend = false;
    float renderMs = 0.f;      // the callback before it: how long it took ...
    float sinceRenderMs = 0.f; // ... and how long before the underrun was found it began
    float waitMs = 0.f;        // the wait for room that ended in it; 0 when the write right after rendering found it
    int ownWakes = 0;          // times the thread's own clock woke it during that wait
    int cpu = -1;              // where the thread was
};

int cpuNow() { return sched_getcpu(); }

bool loadSoftvolConfig(snd_config_t** out, std::string& error) {
    snd_config_t* conf = nullptr;
    int rc = snd_config_top(&conf);
    if (rc < 0) {
        error = std::string("snd_config_top: ") + snd_strerror(rc);
        return false;
    }
    snd_input_t* in = nullptr;
    rc = snd_input_buffer_open(&in, kSoftvolConfig, ssize_t(std::strlen(kSoftvolConfig)));
    if (rc >= 0) {
        rc = snd_config_load(conf, in);
        snd_input_close(in);
    }
    if (rc < 0) {
        snd_config_delete(conf);
        error = std::string("the softvol definition does not load: ") + snd_strerror(rc);
        return false;
    }
    *out = conf;
    return true;
}

// One way of reaching an output.
struct PcmChoice {
    const char* label;   // for the log
    const char* name;    // ALSA PCM name
    bool softvol;        // name is defined by kSoftvolConfig
    bool resample;       // alsa-lib may convert the rate
};

// One opened and configured PCM, in one direction.
struct Pcm {
    snd_pcm_t* pcm = nullptr;
    snd_config_t* conf = nullptr;   // the in-memory definition, kept until the PCM is closed
    snd_pcm_uframes_t period = 0, buffer = 0;
    unsigned periods = 0;

    ~Pcm() { close(); }

    void close() {
        if (pcm) {
            snd_pcm_drop(pcm);
            snd_pcm_close(pcm);
        }
        if (conf) snd_config_delete(conf);
        pcm = nullptr;
        conf = nullptr;
        period = buffer = 0;
        periods = 0;
    }

    bool open(const PcmChoice& c, snd_pcm_stream_t dir, unsigned rate, unsigned channels,
              snd_pcm_uframes_t wantPeriod, unsigned wantPeriods, std::string& error) {
        close();
        int rc;
        if (c.softvol) {
            if (!loadSoftvolConfig(&conf, error)) return false;
            rc = snd_pcm_open_lconf(&pcm, c.name, dir, SND_PCM_NONBLOCK, conf);
        } else {
            rc = snd_pcm_open(&pcm, c.name, dir, SND_PCM_NONBLOCK);
        }
        if (rc < 0) {
            pcm = nullptr;
            error = std::string("cannot open: ") + snd_strerror(rc);
            close();
            return false;
        }
        if (!configure(c, rate, channels, wantPeriod, wantPeriods, error)) {
            close();
            return false;
        }
        return true;
    }

private:
    bool fail(const char* what, int rc, std::string& error) {
        error = std::string(what) + ": " + snd_strerror(rc);
        return false;
    }

    bool configure(const PcmChoice& c, unsigned rate, unsigned channels, snd_pcm_uframes_t wantPeriod,
                   unsigned wantPeriods, std::string& error) {
        snd_pcm_hw_params_t* hw;
        snd_pcm_hw_params_alloca(&hw);
        int rc;
        if ((rc = snd_pcm_hw_params_any(pcm, hw)) < 0) return fail("no configuration", rc, error);
        if ((rc = snd_pcm_hw_params_set_rate_resample(pcm, hw, c.resample ? 1 : 0)) < 0)
            return fail("resampling", rc, error);
        if ((rc = snd_pcm_hw_params_set_access(pcm, hw, SND_PCM_ACCESS_RW_INTERLEAVED)) < 0)
            return fail("interleaved access", rc, error);
        if ((rc = snd_pcm_hw_params_set_format(pcm, hw, SND_PCM_FORMAT_S16_LE)) < 0)
            return fail("format S16_LE", rc, error);
        if ((rc = snd_pcm_hw_params_set_channels(pcm, hw, channels)) < 0) return fail("channel count", rc, error);
        unsigned r = rate;
        if ((rc = snd_pcm_hw_params_set_rate_near(pcm, hw, &r, nullptr)) < 0) return fail("sample rate", rc, error);
        if (r != rate) {
            char b[96];
            std::snprintf(b, sizeof(b), "offers %u Hz, not %u Hz", r, rate);
            error = b;
            return false;
        }
        snd_pcm_uframes_t p = wantPeriod;
        if ((rc = snd_pcm_hw_params_set_period_size_near(pcm, hw, &p, nullptr)) < 0)
            return fail("period size", rc, error);
        unsigned n = wantPeriods;
        if ((rc = snd_pcm_hw_params_set_periods_near(pcm, hw, &n, nullptr)) < 0)
            return fail("period count", rc, error);
        if ((rc = snd_pcm_hw_params(pcm, hw)) < 0) return fail("hardware parameters", rc, error);
        snd_pcm_hw_params_get_period_size(hw, &period, nullptr);
        snd_pcm_hw_params_get_buffer_size(hw, &buffer);
        snd_pcm_hw_params_get_periods(hw, &periods, nullptr);

        // Start once the buffer is full, and wake the writer whenever a period is free.
        snd_pcm_sw_params_t* sw;
        snd_pcm_sw_params_alloca(&sw);
        if ((rc = snd_pcm_sw_params_current(pcm, sw)) < 0) return fail("software parameters", rc, error);
        if ((rc = snd_pcm_sw_params_set_start_threshold(pcm, sw, buffer)) < 0) return fail("start threshold", rc, error);
        if ((rc = snd_pcm_sw_params_set_avail_min(pcm, sw, period)) < 0) return fail("wake-up size", rc, error);
        if ((rc = snd_pcm_sw_params(pcm, sw)) < 0) return fail("software parameters", rc, error);
        if ((rc = snd_pcm_prepare(pcm)) < 0) return fail("prepare", rc, error);
        return true;
    }
};

// Flush-to-zero (and denormals-are-zero on x86) for the calling thread.
bool enableFlushToZeroHere() {
#if defined(__aarch64__)
    uint64_t fpcr;
    __asm__ __volatile__("mrs %0, fpcr" : "=r"(fpcr));
    fpcr |= uint64_t(1) << 24;   // FZ
    __asm__ __volatile__("msr fpcr, %0" : : "r"(fpcr));
    return true;
#elif defined(__x86_64__) || defined(__i386__)
    _mm_setcsr(_mm_getcsr() | 0x8040);   // FTZ | DAZ
    return true;
#else
    return false;
#endif
}

// Touches a stretch of the calling thread's stack so its pages are present (and locked).
__attribute__((noinline)) void prefaultStack() {
    volatile char block[64 * 1024];
    for (size_t i = 0; i < sizeof(block); i += 4096) block[i] = 0;
}

// Locks the process's memory once, so the audio path never waits for a page to come back.
// Root (or an unlimited lock limit) locks current and future pages as they are touched; a
// limited user only tries the current ones, since locking future pages there could make later
// allocations fail.
std::string lockMemoryOnce() {
    static bool done = false;
    if (done) return "memory already locked";
    done = true;

    bool unlimited = geteuid() == 0;
    rlimit rl;
    if (getrlimit(RLIMIT_MEMLOCK, &rl) == 0 && rl.rlim_cur == RLIM_INFINITY) unlimited = true;

    if (unlimited) {
        if (mlockall(MCL_CURRENT | MCL_FUTURE | MCL_ONFAULT) == 0) return "memory locked (current and future pages)";
        if (errno == EINVAL && mlockall(MCL_CURRENT | MCL_FUTURE) == 0) return "memory locked (current and future pages)";
    }
    if (mlockall(MCL_CURRENT | MCL_ONFAULT) == 0 || (errno == EINVAL && mlockall(MCL_CURRENT) == 0))
        return "memory locked (current pages)";
    return std::string("memory not locked (") + std::strerror(errno) + ")";
}

// One open output, and which it is.
struct Output {
    Pcm pcm;
    OutputRouter::Route route = OutputRouter::Codec;
    std::string label;   // for the log
};

// alsa-lib prints its own complaints to stderr. Looking whether a headset is there fails every
// few seconds while it is switched off, and would fill the log; a thread that expects a
// failure says so, and its complaints are dropped.
thread_local bool tlsQuietAlsa = false;

void alsaErrors(const char* file, int line, const char* function, int err, const char* fmt, ...) {
    if (tlsQuietAlsa) return;
    va_list ap;
    va_start(ap, fmt);
    std::fprintf(stderr, "ALSA lib %s:%i:(%s) ", file, line, function);
    std::vfprintf(stderr, fmt, ap);
    if (err) std::fprintf(stderr, ": %s", snd_strerror(err));
    std::fputc('\n', stderr);
    va_end(ap);
}

// Whether bluealsa has a PCM of that name now, that is, whether the headset is connected.
// Opens it and closes it again without setting it up, which claims nothing and plays nothing.
bool headsetIsThere(const std::string& name, std::string& why) {
    snd_pcm_t* pcm = nullptr;
    tlsQuietAlsa = true;
    const int rc = snd_pcm_open(&pcm, name.c_str(), SND_PCM_STREAM_PLAYBACK, SND_PCM_NONBLOCK);
    tlsQuietAlsa = false;
    if (rc < 0) {
        why = snd_strerror(rc);
        return false;
    }
    snd_pcm_close(pcm);
    return true;
}

class AlsaAudioDevice : public AudioDevice {
public:
    explicit AlsaAudioDevice(const AlsaSettings& s) : settings_(s) {}
    ~AlsaAudioDevice() override { close(); }

    bool open(const AudioFormat& want, AudioRenderFn render, void* user, std::string& error) override {
        close();
        static bool handlerSet = false;
        if (!handlerSet) {
            snd_lib_error_set_handler(alsaErrors);
            handlerSet = true;
        }
        render_ = render;
        user_ = user;
        rate_ = unsigned(want.sampleRate);
        channels_ = unsigned(want.channels);
        block_ = snd_pcm_uframes_t(want.bufferFrames > 0 ? want.bufferFrames : 256);
        router_ = OutputRouter();
        if (!settings_.bluetoothMarker.empty()) {
            // A headset named at the start has been named long enough: the monitor looks for
            // it in its first round, and the audio thread opens it (see the top of this file).
            const std::string address = readBtAddress(settings_.bluetoothMarker);
            if (!address.empty()) router_.want(steadySeconds() - OutputRouter::kSettleSeconds, address, OutputRouter::Codec);
        }

        std::string why;
        Output* o = openCodec(why, true);
        std::fflush(stderr);
        if (!o) {
            error = "no ALSA output could be opened (" + why + ")";
            return false;
        }
        cur_ = o;
        route_.store(int(o->route));
        latency_.store(int(o->pcm.buffer));
        routeChanges_.store(0);

        format_.sampleRate = int(rate_);
        format_.channels = int(channels_);
        format_.bufferFrames = int(block_);
        name_ = "alsa " + o->label;
        floatBuf_.assign(size_t(block_) * channels_, 0.f);
        s16Buf_.assign(size_t(block_) * channels_, 0);
        return true;
    }

    void start() override {
        if (thread_.joinable() || abandoned_) return;
        if (!cur_) {
            // The last run ended on a headset, whose output the audio thread closed itself.
            std::string why;
            cur_ = openCodec(why, false);
            if (!cur_) return;
            route_.store(int(cur_->route));
            latency_.store(int(cur_->pcm.buffer));
        }
        const std::string memory = lockMemoryOnce();

        xruns_.store(0);
        lateWakes_.store(0);
        ownWakes_.store(0);
        noteHead_.store(0);
        noteTail_.store(0);
        suspends_.store(0);
        periodsDone_.store(0);
        renderNsSum_.store(0);
        renderNsMax_.store(0);
        deviceError_.store(0);
        broken_.store(false);
        headsetResult_.store(0);
        headsetDelay_.store(-1);
        brokenHandled_ = false;
        delayShown_ = false;
        requestPending_ = false;
        absentSaid_ = false;
        done_.store(false);
        ready_ = false;
        running_.store(true);
        startedAt_ = std::chrono::steady_clock::now();
        thread_ = std::thread(&AlsaAudioDevice::audioMain, this);
        {
            std::unique_lock<std::mutex> lk(mutex_);
            cv_.wait(lk, [this] { return ready_; });
        }
        // startLine_ was written by the audio thread before it said it was ready.
        std::printf("namireel: audio: %s; thread %s, flush-to-zero %s, %s\n", startLine_.c_str(), threadInfo_.c_str(),
                    ftz_ ? "on" : "unavailable", memory.c_str());
        if (!settings_.bluetoothMarker.empty())
            std::printf("namireel: audio: the Bluetooth headset named in %s takes the sound over while it is connected\n",
                        settings_.bluetoothMarker.c_str());
        std::fflush(stdout);

        monitorStop_ = false;
        monitor_ = std::thread(&AlsaAudioDevice::monitorMain, this);
    }

    void stop() override {
        if (!thread_.joinable()) return;
        running_.store(false);
        // The audio thread never waits longer than a fifth of a second for its output, and
        // closes a headset's output itself on its way out. Should it not come back all the
        // same (an output's own code holding it), the app must still be able to leave: the
        // thread is left behind, and so is what it holds.
        for (int i = 0; i < 2500 && !done_.load(std::memory_order_acquire); ++i)
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        if (!done_.load(std::memory_order_acquire)) {
            std::fprintf(stderr, "namireel: audio: the audio thread has not answered for five seconds; leaving it behind\n");
            std::fflush(stderr);
            thread_.detach();
            abandoned_ = true;
        } else {
            thread_.join();
        }
        {
            std::lock_guard<std::mutex> lk(mutex_);
            monitorStop_ = true;
        }
        cv_.notify_all();
        if (monitor_.joinable()) monitor_.join();
        if (abandoned_) return;
        // Both threads are gone: what was on its way, or put aside, is this thread's to close.
        delete next_.exchange(nullptr);
        delete retired_.exchange(nullptr);
        delete headsetRequest_.exchange(nullptr);
        if (cur_) {
            snd_pcm_drop(cur_->pcm.pcm);
            snd_pcm_prepare(cur_->pcm.pcm);   // ready for another start()
        }

        const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - startedAt_).count();
        const uint64_t n = periodsDone_.load();
        const double periodMs = double(block_) * 1000.0 / double(format_.sampleRate);
        std::printf("namireel: audio: stopped after %.1f s: %llu underruns, %llu suspends; render time per period "
                    "average %.3f ms, longest %.3f ms, of %.2f ms\n",
                    secs, (unsigned long long)xruns_.load(), (unsigned long long)suspends_.load(),
                    n ? double(renderNsSum_.load()) / double(n) * 1e-6 : 0.0, double(renderNsMax_.load()) * 1e-6,
                    periodMs);
        std::printf("namireel: audio: waiting for room: its own clock woke the thread %llu times; %llu of them found room the "
                    "device had not announced\n",
                    (unsigned long long)ownWakes_.load(), (unsigned long long)lateWakes_.load());
        if (routeChanges_.load() > 0)
            std::printf("namireel: audio: the sound moved between the handheld's own output and a Bluetooth headset %u times\n",
                        unsigned(routeChanges_.load()));
        std::fflush(stdout);
    }

    void close() override {
        stop();
        if (abandoned_) return;   // the thread left behind may still be using it
        delete cur_;
        cur_ = nullptr;
    }

    AudioFormat format() const override { return format_; }
    int latencyFrames() const override { return latency_.load(std::memory_order_relaxed); }
    const char* backendName() const override { return name_.c_str(); }
    uint64_t underruns() const override { return xruns_.load(std::memory_order_relaxed); }
    uint64_t lateWakes() const override { return lateWakes_.load(std::memory_order_relaxed); }
    bool outputTiming(double& framesAtZero, uint32_t& restarts) const override {
        restarts = clock_.restarts();
        if (!clock_.known()) return false;
        framesAtZero = clock_.framesAtZero();
        return true;
    }
    uint32_t routeChanges() const override { return routeChanges_.load(std::memory_order_relaxed); }
    bool onBluetooth() const override { return route_.load(std::memory_order_relaxed) == int(OutputRouter::Bluetooth); }

private:
    // --- the handheld's own output: opened by open() before the threads run, and by the
    //     monitor thread after ---

    // The codec through softvol and its fallbacks, or the one PCM the command line named.
    Output* openCodec(std::string& why, bool logTries) {
        static const PcmChoice kChain[] = {
            {"hw:audiocodec,0 via softvol", kSoftvolName, true, false},
            {"hw:audiocodec,0", "hw:audiocodec,0", false, false},
            {"plughw:audiocodec,0", "plughw:audiocodec,0", false, true},
            {"default", "default", false, true},
        };
        PcmChoice own = {settings_.device.c_str(), settings_.device.c_str(), false, true};
        const PcmChoice* choices = settings_.device.empty() ? kChain : &own;
        const int count = settings_.device.empty() ? int(sizeof(kChain) / sizeof(kChain[0])) : 1;
        const unsigned periods = unsigned(settings_.periods >= 2 ? settings_.periods : 2);

        std::unique_ptr<Output> o(new Output);
        for (int i = 0; i < count; ++i) {
            if (o->pcm.open(choices[i], SND_PCM_STREAM_PLAYBACK, rate_, channels_, block_, periods, why)) {
                o->route = OutputRouter::Codec;
                o->label = choices[i].label;
                return o.release();
            }
            if (logTries)
                std::fprintf(stderr, "namireel: alsa: %s: %s%s\n", choices[i].label, why.c_str(),
                             i + 1 < count ? "; trying the next way" : "");
        }
        return nullptr;
    }

    // --- the audio thread ---

    // Changes over to `next`. The handheld's own output is put aside for the monitor to
    // close; a headset's is closed here, by the thread that opened it.
    void take(Output*& out, Output* next) {
        Output* old = out;
        out = cur_ = next;
        route_.store(int(next->route), std::memory_order_relaxed);
        latency_.store(int(next->pcm.buffer), std::memory_order_relaxed);
        routeChanges_.fetch_add(1, std::memory_order_relaxed);
        delaySum_ = 0.0;
        delayCount_ = 0;
        clock_.reset();   // another stream: its place in time is its own
        if (old->route == OutputRouter::Bluetooth) delete old;
        // Nothing is waiting there as a rule: the monitor hands over one at a time, after it
        // has closed the last.
        else delete retired_.exchange(old, std::memory_order_acq_rel);
    }

    // The monitor has found the headset connected: opens its output here, on the thread that
    // will write to it and close it, and changes over. While this takes, the handheld's own
    // output plays out what it holds and falls silent; if the headset's does not open, it
    // carries on after that gap.
    void openHeadset(Output*& out, const std::string& name) {
        const PcmChoice c = {"a Bluetooth headset", name.c_str(), false, true};
        const unsigned periods = unsigned(settings_.bluetoothPeriods >= 2 ? settings_.bluetoothPeriods : 2);
        std::unique_ptr<Output> o(new Output);
        std::string why;
        if (!o->pcm.open(c, SND_PCM_STREAM_PLAYBACK, rate_, channels_, block_, periods, why)) {
            std::snprintf(headsetWhy_, sizeof(headsetWhy_), "%s", why.c_str());
            headsetResult_.store(2, std::memory_order_release);
            return;
        }
        o->route = OutputRouter::Bluetooth;
        o->label = "a Bluetooth headset (bluealsa)";
        headsetPeriod_.store(unsigned(o->pcm.period), std::memory_order_relaxed);
        headsetPeriods_.store(o->pcm.periods, std::memory_order_relaxed);
        take(out, o.release());
        headsetResult_.store(1, std::memory_order_release);
    }

    // The headset's output is beyond recovering: says so, and waits for the monitor to hand
    // over the handheld's own. False (and the thread ends) if none comes within three seconds,
    // or if it was the handheld's own output that failed.
    bool replaceBroken(Output*& out, int err) {
        if (out->route != OutputRouter::Bluetooth) {
            deviceError_.store(err);
            running_.store(false);
            return false;
        }
        brokenError_.store(err);
        broken_.store(true, std::memory_order_release);
        cv_.notify_all();
        for (int i = 0; i < 1500 && running_.load(std::memory_order_relaxed); ++i) {
            if (Output* n = next_.exchange(nullptr, std::memory_order_acq_rel)) {
                take(out, n);
                broken_.store(false, std::memory_order_release);
                return true;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        deviceError_.store(err);
        running_.store(false);
        return false;
    }

    void audioMain() {
        pthread_setname_np(pthread_self(), "nr-audio");
        ftz_ = enableFlushToZeroHere();

        char info[160];
        if (settings_.priority > 0) {
            sched_param sp;
            std::memset(&sp, 0, sizeof(sp));
            const int lo = sched_get_priority_min(SCHED_FIFO), hi = sched_get_priority_max(SCHED_FIFO);
            sp.sched_priority = settings_.priority < lo ? lo : (settings_.priority > hi ? hi : settings_.priority);
            const int rc = pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp);
            if (rc == 0) std::snprintf(info, sizeof(info), "SCHED_FIFO priority %d", sp.sched_priority);
            else std::snprintf(info, sizeof(info), "normal priority (SCHED_FIFO %d refused: %s)", sp.sched_priority,
                               std::strerror(rc));
        } else {
            std::snprintf(info, sizeof(info), "normal priority (asked for)");
        }
        std::string text = info;
        if (settings_.cpu >= 0) {
            cpu_set_t set;
            CPU_ZERO(&set);
            CPU_SET(settings_.cpu, &set);
            const int rc = pthread_setaffinity_np(pthread_self(), sizeof(set), &set);
            char b[96];
            if (rc == 0) std::snprintf(b, sizeof(b), " on CPU %d", settings_.cpu);
            else std::snprintf(b, sizeof(b), " (CPU %d refused: %s)", settings_.cpu, std::strerror(rc));
            text += b;
        } else if (settings_.cpus != 0) {
            cpu_set_t set;
            CPU_ZERO(&set);
            std::string list;
            for (int c = 0; c < 64 && c < CPU_SETSIZE; ++c) {
                if (!(settings_.cpus & (uint64_t(1) << c))) continue;
                CPU_SET(c, &set);
                list += (list.empty() ? "" : ",") + std::to_string(c);
            }
            const int rc = pthread_setaffinity_np(pthread_self(), sizeof(set), &set);
            text += rc == 0 ? " kept to processors " + list : " (processors " + list + " refused: " + std::strerror(rc) + ")";
        }
        prefaultStack();

        Output* out = cur_;
        {
            char line[200];
            std::snprintf(line, sizeof(line), "%s, %u frames per period x %u = %lu frames (%.1f ms)", out->label.c_str(),
                          unsigned(out->pcm.period), out->pcm.periods, (unsigned long)out->pcm.buffer,
                          double(out->pcm.buffer) * 1000.0 / double(format_.sampleRate));
            std::lock_guard<std::mutex> lk(mutex_);
            startLine_ = line;
            threadInfo_ = text;
            ready_ = true;
        }
        cv_.notify_all();

        audioLoop(out);

        // A headset's output is closed by the thread that opened it; no other may touch it.
        if (out->route == OutputRouter::Bluetooth) {
            delete out;
            cur_ = nullptr;
        }
        done_.store(true, std::memory_order_release);
    }

    void audioLoop(Output*& out) {
        const int channels = format_.channels;
        const snd_pcm_uframes_t block = block_;
        const unsigned rate = unsigned(format_.sampleRate);
        while (running_.load(std::memory_order_relaxed)) {
            // From the monitor, taken here between two blocks: the handheld's own output to go
            // back to, or word that the headset is there.
            if (next_.load(std::memory_order_relaxed)) {
                if (Output* n = next_.exchange(nullptr, std::memory_order_acq_rel)) take(out, n);
            } else if (headsetRequest_.load(std::memory_order_relaxed)) {
                if (std::string* name = headsetRequest_.exchange(nullptr, std::memory_order_acq_rel)) {
                    openHeadset(out, *name);
                    delete name;
                }
            }
            const auto t0 = std::chrono::steady_clock::now();
            render_(user_, floatBuf_.data(), int(block), nullptr);
            floatToS16(floatBuf_.data(), s16Buf_.data(), floatBuf_.size());
            const uint64_t ns = uint64_t(
                std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0).count());
            renderNsSum_.store(renderNsSum_.load(std::memory_order_relaxed) + ns, std::memory_order_relaxed);
            if (ns > renderNsMax_.load(std::memory_order_relaxed)) renderNsMax_.store(ns, std::memory_order_relaxed);
            periodsDone_.store(periodsDone_.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed);

            const int16_t* p = s16Buf_.data();
            snd_pcm_uframes_t left = block;
            framesWritten_ += int64_t(block);   // once the loop below is through; counted in rendered frames
            bool waited = false;     // the write found no room, and the thread has waited since
            bool byOwnClock = false; // ... and what ended the wait was its own clock, not the device
            bool saidRoom = false;   // the device said there was room, and nothing has been written since
            int ownWakes = 0;
            std::chrono::steady_clock::time_point waitBegan = t0;
            while (left > 0 && running_.load(std::memory_order_relaxed)) {
                snd_pcm_sframes_t n = snd_pcm_writei(out->pcm.pcm, p, left);
                if (n >= 0) {
                    // Room the device had not announced: its wake-up is late.
                    if (n > 0 && byOwnClock) lateWakes_.store(lateWakes_.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed);
                    byOwnClock = false;
                    if (n > 0) saidRoom = false;
                    p += size_t(n) * size_t(channels);
                    left -= snd_pcm_uframes_t(n);
                    continue;
                }
                if (n == -EAGAIN) {
                    if (!waited) {
                        waited = true;
                        waitBegan = std::chrono::steady_clock::now();
                    }
                    if (out->route == OutputRouter::Bluetooth &&
                        std::chrono::steady_clock::now() - waitBegan > std::chrono::seconds(1)) {
                        // A headset that takes nothing for a whole second is gone, whatever its
                        // output says: treated as broken, below.
                        n = -ETIMEDOUT;
                    } else {
                        const int w = snd_pcm_wait(out->pcm.pcm, waitMs(out->pcm, rate, byOwnClock));
                        if (w > 0) {
                            // A headset's output may say so for less room than it then takes; if
                            // it said so and took nothing, the thread must not spin on it.
                            if (saidRoom && out->route == OutputRouter::Bluetooth)
                                std::this_thread::sleep_for(std::chrono::milliseconds(1));
                            saidRoom = true;
                            byOwnClock = false;
                            continue;   // the device says there is room
                        }
                        if (w == 0) {
                            // Its own clock: try the write again, which reads the hardware's position.
                            byOwnClock = true;
                            ++ownWakes;
                            ownWakes_.store(ownWakes_.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed);
                            continue;
                        }
                        n = w;
                    }
                }
                noteXrun(int(n), t0, ns, waited, waitBegan, ownWakes);
                if (!recover(out, int(n))) {
                    if (!replaceBroken(out, int(n))) return;
                    left = 0;   // what was left of this block is not played: the output is another
                }
                clock_.reset();   // the stream starts again: its place in time is not what it was
                waited = byOwnClock = saidRoom = false;
                ownWakes = 0;
            }
            // Where the stream is now: the frames written less those still waiting in the
            // device is the frame at the converter (for recording the microphone in time).
            snd_pcm_sframes_t delay = 0;
            if (left == 0 && snd_pcm_delay(out->pcm.pcm, &delay) == 0 && delay >= 0 &&
                snd_pcm_state(out->pcm.pcm) == SND_PCM_STATE_RUNNING) {
                clock_.add(double(framesWritten_ - int64_t(delay)), steadySeconds(), double(rate));
                if (out->route == OutputRouter::Bluetooth) noteHeadsetDelay(out, double(delay), rate);
            }
        }
    }

    // A headset is later than its buffer says. What its output reports from the write to the
    // ear, averaged over about half a second, becomes the latency the app is told (never less
    // than the buffer), in whole milliseconds so that it does not flutter.
    void noteHeadsetDelay(const Output* out, double delay, unsigned rate) {
        delaySum_ += delay;
        if (++delayCount_ < int(rate / (2 * unsigned(block_))) + 1) return;
        const double mean = delaySum_ / double(delayCount_);
        delaySum_ = 0.0;
        delayCount_ = 0;
        const int step = int(rate / 1000) > 0 ? int(rate / 1000) : 1;
        int frames = int(mean / double(step) + 0.5) * step;
        if (frames < int(out->pcm.buffer)) frames = int(out->pcm.buffer);
        latency_.store(frames, std::memory_order_relaxed);
        headsetDelay_.store(frames, std::memory_order_relaxed);
    }

    // How long to wait for the device's wake-up before looking for room by the thread's own
    // clock: until a whole period should be free, one period more (the device says so only
    // at a period interrupt), and a little. After its own clock has already woken it once
    // without finding room, a millisecond at a time.
    int waitMs(const Pcm& pcm, unsigned rate, bool again) const {
        if (settings_.ownClockMs < 0) return kWaitMs;
        if (again) return 1;
        const snd_pcm_uframes_t period = pcm.period;
        const snd_pcm_sframes_t avail = snd_pcm_avail_update(pcm.pcm);
        const long need = (avail >= 0 && snd_pcm_uframes_t(avail) < period ? long(period) - long(avail) : long(period)) + long(period);
        const long ms = (need * 1000 + long(rate) - 1) / long(rate) + settings_.ownClockMs;
        return int(ms < 1 ? 1 : (ms > kWaitMs ? kWaitMs : ms));
    }

    // Leaves the monitor a note of what led up to an underrun or a suspend.
    void noteXrun(int err, std::chrono::steady_clock::time_point renderBegan, uint64_t renderNs, bool waited,
                  std::chrono::steady_clock::time_point waitBegan, int ownWakes) {
        if (err != -EPIPE && err != -ESTRPIPE) return;
        const uint32_t head = noteHead_.load(std::memory_order_relaxed);
        if (head - noteTail_.load(std::memory_order_acquire) >= kNotes) return;   // the monitor is behind: drop it
        const auto now = std::chrono::steady_clock::now();
        XrunNote& x = notes_[head % kNotes];
        x.at = std::chrono::duration<double>(now - startedAt_).count();
        x.suspend = err == -ESTRPIPE;
        x.renderMs = float(double(renderNs) * 1e-6);
        x.sinceRenderMs = float(std::chrono::duration<double>(now - renderBegan).count() * 1000.0);
        x.waitMs = waited ? float(std::chrono::duration<double>(now - waitBegan).count() * 1000.0) : 0.f;
        x.ownWakes = ownWakes;
        x.cpu = cpuNow();
        noteHead_.store(head + 1, std::memory_order_release);
    }

    // After an underrun (-EPIPE) or a suspend (-ESTRPIPE) the stream is prepared again and
    // starts once the buffer is full. Anything else is beyond recovering: see replaceBroken().
    bool recover(Output* out, int err) {
        if (err == -EPIPE) xruns_.store(xruns_.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed);
        else if (err == -ESTRPIPE) suspends_.store(suspends_.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed);
        return snd_pcm_recover(out->pcm.pcm, err, 1) >= 0;
    }

    // --- the monitor thread: logs each underrun with what led up to it, and once a minute
    //     how many there were; and sees to it that the sound moves when a headset comes or goes ---

    void monitorMain() {
        std::unique_lock<std::mutex> lk(mutex_);
        uint64_t lastXruns = 0;
        auto lastLog = std::chrono::steady_clock::now();
        bool errorShown = false;
        bool first = true;
        while (!monitorStop_) {
            // Woken early when the audio thread has lost the headset's output. The first round
            // comes at once, for a headset that is there at the start.
            if (!first)
                cv_.wait_for(lk, std::chrono::seconds(1),
                             [this] { return monitorStop_ || (broken_.load() && !brokenHandled_); });
            first = false;
            if (monitorStop_) break;
            if (!settings_.bluetoothMarker.empty()) {
                lk.unlock();   // opening an output can take a while: stop() must not wait behind it for the lock
                routeTick();
                lk.lock();
                if (monitorStop_) break;
            }
            for (;;) {
                const uint32_t tail = noteTail_.load(std::memory_order_relaxed);
                if (tail == noteHead_.load(std::memory_order_acquire)) break;
                const XrunNote x = notes_[tail % kNotes];
                noteTail_.store(tail + 1, std::memory_order_release);
                const double periodMs = double(block_) * 1000.0 / double(format_.sampleRate);
                std::printf("namireel: audio: %s at %.2f s, the audio thread on processor %d: the callback before it took %.2f ms "
                            "(a period is %.2f ms) and began %.2f ms earlier; ",
                            x.suspend ? "suspend" : "underrun", x.at, x.cpu, double(x.renderMs), periodMs, double(x.sinceRenderMs));
                if (x.waitMs > 0.f)
                    std::printf("the thread then waited %.2f ms for room, woken %d times by its own clock without finding any\n",
                                double(x.waitMs), x.ownWakes);
                else
                    std::printf("the write straight after it found the device dry\n");
                std::fflush(stdout);
            }
            const int err = deviceError_.load();
            if (err != 0 && !errorShown) {
                std::fprintf(stderr, "namireel: audio: the output stopped: %s\n", snd_strerror(err));
                std::fflush(stderr);
                errorShown = true;
            }
            const auto now = std::chrono::steady_clock::now();
            if (now - lastLog < std::chrono::seconds(60)) continue;
            const uint64_t x = xruns_.load();
            if (x != lastXruns) {
                std::printf("namireel: audio: %llu underruns in the last minute (%llu in all)\n",
                            (unsigned long long)(x - lastXruns), (unsigned long long)x);
                std::fflush(stdout);
            }
            lastXruns = x;
            lastLog = now;
        }
    }

    // Once a second, and at once when the headset's output has broken. Closes what the audio
    // thread put aside; when the sound should go back to the handheld's own output, opens it
    // and hands it over; when a headset is named, looks whether it is connected and, if so,
    // tells the audio thread to open it.
    void routeTick() {
        delete retired_.exchange(nullptr, std::memory_order_acq_rel);
        const double now = steadySeconds();
        const double at = std::chrono::duration<double>(std::chrono::steady_clock::now() - startedAt_).count();
        std::string why;

        // What became of the last word to the audio thread.
        const int result = headsetResult_.exchange(0, std::memory_order_acq_rel);
        if (result == 1) {
            requestPending_ = false;
            const unsigned period = headsetPeriod_.load(), periods = headsetPeriods_.load();
            std::printf("namireel: audio: at %.1f s the sound is on the Bluetooth headset, %u frames per period x %u = %u frames "
                        "(%.1f ms) before the headset's own delay\n", at, period, periods, period * periods,
                        double(period * periods) * 1000.0 / double(rate_));
            headsetDelay_.store(-1, std::memory_order_relaxed);
            delayShown_ = false;
        } else if (result == 2) {
            requestPending_ = false;
            router_.bluetoothFailed(now);
            std::printf("namireel: audio: at %.1f s the Bluetooth headset is connected, but its output does not open (%s); the sound "
                        "stays where it is, and it is tried again in %.0f s\n", at, headsetWhy_, router_.retryIn(now));
        }
        std::fflush(stdout);
        if (requestPending_ || next_.load(std::memory_order_acquire)) return;   // the audio thread has not got to it yet

        if (broken_.load(std::memory_order_acquire)) {
            if (brokenHandled_) return;
            brokenHandled_ = true;
            router_.bluetoothFailed(now);
            Output* o = openCodec(why, false);
            if (o) {
                std::printf("namireel: audio: at %.1f s the Bluetooth headset's output stopped (%s): the sound is back on %s\n", at,
                            snd_strerror(brokenError_.load()), o->label.c_str());
                next_.store(o, std::memory_order_release);
            } else {
                std::fprintf(stderr, "namireel: audio: at %.1f s the Bluetooth headset's output stopped (%s), and the handheld's "
                             "own does not open (%s)\n", at, snd_strerror(brokenError_.load()), why.c_str());
            }
            std::fflush(stdout);
            std::fflush(stderr);
            return;
        }
        brokenHandled_ = false;

        const OutputRouter::Route current = OutputRouter::Route(route_.load(std::memory_order_relaxed));
        if (current == OutputRouter::Bluetooth && !delayShown_) {
            const int d = headsetDelay_.load(std::memory_order_relaxed);
            if (d >= 0) {
                std::printf("namireel: audio: the headset's output says it is %.0f ms from here to the ear\n",
                            double(d) * 1000.0 / double(rate_));
                std::fflush(stdout);
                delayShown_ = true;
            }
        }
        const std::string address = readBtAddress(settings_.bluetoothMarker);
        const OutputRouter::Route want = router_.want(now, address, current);
        if (want == current) return;

        if (want == OutputRouter::Bluetooth) {
            // The file names the headset last used, connected or not: ask bluealsa.
            const std::string name = settings_.bluetoothPcm.empty() ? btPcmName(address) : settings_.bluetoothPcm;
            if (!headsetIsThere(name, why)) {
                router_.headsetAbsent(now);
                if (!absentSaid_) {
                    std::printf("namireel: audio: at %.1f s the Bluetooth headset the system names is not connected (%s); looking "
                                "again every few seconds\n", at, why.c_str());
                    absentSaid_ = true;
                }
            } else {
                absentSaid_ = false;
                headsetRequest_.store(new std::string(name), std::memory_order_release);
                requestPending_ = true;
            }
        } else {
            Output* o = openCodec(why, false);
            if (!o) {
                std::fprintf(stderr, "namireel: audio: at %.1f s the Bluetooth headset is gone, but the handheld's own output does "
                             "not open (%s)\n", at, why.c_str());
            } else {
                std::printf("namireel: audio: at %.1f s the Bluetooth headset is gone: the sound is back on %s\n", at,
                            o->label.c_str());
                next_.store(o, std::memory_order_release);
            }
        }
        std::fflush(stdout);
        std::fflush(stderr);
    }

    AlsaSettings settings_;
    AudioRenderFn render_ = nullptr;
    void* user_ = nullptr;
    unsigned rate_ = 48000, channels_ = 2;
    snd_pcm_uframes_t block_ = 256;    // frames per render callback, whatever the output's period
    // The output in use. open(), start(), stop(), and close() have it while no thread runs;
    // while they run it is the audio thread's alone. Null after a run that ended on a headset.
    Output* cur_ = nullptr;
    std::atomic<Output*> next_{nullptr};      // the handheld's own output, from the monitor to the audio thread
    std::atomic<Output*> retired_{nullptr};   // ... and from the audio thread to the monitor, to be closed
    std::atomic<std::string*> headsetRequest_{nullptr};   // from the monitor: the headset is there, open this PCM
    std::atomic<int> headsetResult_{0};       // from the audio thread: 1 it plays there now, 2 it did not open
    char headsetWhy_[160] = "";               // ... and why not (written before the result, read after it)
    std::atomic<unsigned> headsetPeriod_{0}, headsetPeriods_{0};
    std::atomic<bool> broken_{false};         // the audio thread has lost the headset's output and waits
    std::atomic<int> brokenError_{0};
    std::atomic<int> route_{0}, latency_{0}, headsetDelay_{-1};
    std::atomic<uint32_t> routeChanges_{0};
    std::atomic<bool> done_{true};     // the audio thread has left its loop and closed what was its to close
    bool abandoned_ = false;           // stop() gave up waiting for it: nothing it may hold is touched again
    OutputRouter router_;              // open(), then the monitor thread
    bool brokenHandled_ = false;       // the monitor's, like the next three
    bool delayShown_ = false;
    bool requestPending_ = false;
    bool absentSaid_ = false;
    double delaySum_ = 0.0;            // the audio thread's
    int delayCount_ = 0;
    std::string name_ = "alsa";
    AudioFormat format_;
    std::vector<float> floatBuf_;
    std::vector<int16_t> s16Buf_;

    std::thread thread_, monitor_;
    std::atomic<bool> running_{false};
    std::mutex mutex_;                 // the start hand-shake and the monitor's sleep, never the audio loop
    std::condition_variable cv_;
    bool ready_ = false;
    bool monitorStop_ = false;
    std::string threadInfo_, startLine_;
    bool ftz_ = false;
    std::chrono::steady_clock::time_point startedAt_;

    // Written by the audio thread only; read by the others.
    std::atomic<uint64_t> xruns_{0}, suspends_{0}, periodsDone_{0}, renderNsSum_{0}, renderNsMax_{0};
    std::atomic<uint64_t> lateWakes_{0}, ownWakes_{0};
    int64_t framesWritten_ = 0;        // the audio thread's own: frames rendered and handed to the device
    StreamClock clock_;
    // Notes about underruns, from the audio thread to the monitor.
    enum : uint32_t { kNotes = 16 };
    XrunNote notes_[kNotes];
    std::atomic<uint32_t> noteHead_{0}, noteTail_{0};
    std::atomic<int> deviceError_{0};
};

}  // namespace

std::unique_ptr<AudioDevice> makeAlsaAudioDevice(const AlsaSettings& settings) {
    return std::unique_ptr<AudioDevice>(new AlsaAudioDevice(settings));
}

bool alsaCheckConfig(std::string& error) {
    snd_config_t* conf = nullptr;
    if (!loadSoftvolConfig(&conf, error)) return false;
    snd_config_t* node = nullptr;
    const bool found = snd_config_search(conf, (std::string("pcm.") + kSoftvolName).c_str(), &node) >= 0;
    snd_config_delete(conf);
    if (!found) error = std::string("pcm.") + kSoftvolName + " is missing from the definition";
    return found;
}

}  // namespace plat
}  // namespace nr
