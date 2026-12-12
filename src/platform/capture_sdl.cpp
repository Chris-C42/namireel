// SPDX-License-Identifier: GPL-3.0-or-later
// SDL's default recording device (wave 6; platform/capture_device.h): the desktop's microphone.
// A capture device of its own, opened beside the playback device and only while the app
// records. SDL's callback (its own thread) mixes the channels to mono and writes the ring.
#include "platform/capture_device.h"

#include <cmath>
#include <cstdio>
#include <mutex>

#include <SDL.h>

#include "core/types.h"

namespace nr {
namespace plat {

namespace {

class SdlCapture : public PlatformCapture {
public:
    SdlCapture() : ring_(1u << 17) {}
    ~SdlCapture() override { close(); }

    bool open(std::string& error) override {
        close();
        if (!SDL_WasInit(SDL_INIT_AUDIO) && SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) {
            error = SDL_GetError();
            return false;
        }
        if (SDL_GetNumAudioDevices(1) <= 0) {
            error = "no recording device";
            return false;
        }
        SDL_AudioSpec want, have;
        SDL_zero(want);
        SDL_zero(have);
        want.freq = kSampleRate;
        want.format = AUDIO_F32SYS;
        want.channels = 2;
        want.samples = 1024;
        want.callback = &SdlCapture::callback;
        want.userdata = this;
        id_ = SDL_OpenAudioDevice(nullptr, 1, &want, &have, SDL_AUDIO_ALLOW_CHANNELS_CHANGE);
        if (id_ == 0) {
            error = SDL_GetError();
            return false;
        }
        channels_ = have.channels > 2 ? 2 : (have.channels < 1 ? 1 : have.channels);
        deviceChannels_ = have.channels;
        ring_.drain();
        {
            std::lock_guard<std::mutex> lock(statsMutex_);
            stats_ = CaptureStats();
            stats_.channels = channels_;
        }
        SDL_PauseAudioDevice(id_, 0);
        return true;
    }

    void close() override {
        if (id_) SDL_CloseAudioDevice(id_);   // waits for a callback in flight
        id_ = 0;
    }

    bool isOpen() const override { return id_ != 0; }
    uint32_t read(float* out, uint32_t count) override { return ring_.read(out, count); }
    uint32_t dropped() const override { return ring_.dropped(); }

    std::string describe() const override {
        char buf[96];
        std::snprintf(buf, sizeof buf, "sdl recording device, %d channel%s mixed to mono", deviceChannels_,
                      deviceChannels_ == 1 ? "" : "s");
        return buf;
    }

    CaptureStats stats() const override {
        std::lock_guard<std::mutex> lock(statsMutex_);
        return stats_;
    }

private:
    static void SDLCALL callback(void* user, Uint8* stream, int len) {
        SdlCapture* self = static_cast<SdlCapture*>(user);
        const int dch = self->deviceChannels_ > 0 ? self->deviceChannels_ : 1;
        const int frames = len / int(sizeof(float) * size_t(dch));
        const float* in = reinterpret_cast<const float*>(stream);
        float mono[1024];
        float peak[2] = {0.f, 0.f};
        double sq[2] = {0.0, 0.0};
        int done = 0;
        while (done < frames) {
            const int n = frames - done < 1024 ? frames - done : 1024;
            for (int i = 0; i < n; ++i) {
                const float* f = in + size_t(done + i) * size_t(dch);
                float sum = 0.f;
                for (int c = 0; c < dch; ++c) {
                    sum += f[c];
                    if (c < 2) {
                        peak[c] = std::fmax(peak[c], std::fabs(f[c]));
                        sq[c] += double(f[c]) * double(f[c]);
                    }
                }
                mono[i] = sum / float(dch);
            }
            self->ring_.write(mono, (uint32_t)n);
            done += n;
        }
        std::lock_guard<std::mutex> lock(self->statsMutex_);
        self->stats_.frames += frames;
        for (int c = 0; c < self->channels_; ++c) {
            self->stats_.peak[c] = std::fmax(self->stats_.peak[c], peak[c]);
            self->stats_.sumSquares[c] += sq[c];
        }
    }

    SDL_AudioDeviceID id_ = 0;
    int channels_ = 1, deviceChannels_ = 1;
    CaptureRing ring_;
    mutable std::mutex statsMutex_;
    CaptureStats stats_;
};

}  // namespace

std::unique_ptr<PlatformCapture> makeSdlCapture() { return std::unique_ptr<PlatformCapture>(new SdlCapture()); }

std::unique_ptr<PlatformCapture> makeCapture(bool alsa) {
#if defined(NR_HAVE_ALSA) && NR_HAVE_ALSA
    if (alsa) return makeAlsaCapture("");
#else
    (void)alsa;
#endif
    return makeSdlCapture();
}

}  // namespace plat
}  // namespace nr
