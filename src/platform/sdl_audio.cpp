// SPDX-License-Identifier: GPL-3.0-or-later
#include "platform/audio_device.h"

#include <SDL.h>

namespace nr {
namespace plat {

namespace {

class SdlAudioDevice : public AudioDevice {
public:
    ~SdlAudioDevice() override { close(); }

    bool open(const AudioFormat& want, AudioRenderFn render, void* user, std::string& error) override {
        close();
        if (!SDL_WasInit(SDL_INIT_AUDIO) && SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) {
            error = SDL_GetError();
            return false;
        }
        render_ = render;
        user_ = user;

        SDL_AudioSpec ask;
        SDL_zero(ask);
        ask.freq = want.sampleRate;
        ask.format = AUDIO_F32SYS;
        ask.channels = Uint8(want.channels);
        ask.samples = Uint16(want.bufferFrames);
        ask.callback = &SdlAudioDevice::callback;
        ask.userdata = this;

        // Rate, format, and channels are fixed (SDL converts when the hardware differs).
        // The buffer size may change, so `have.samples` is the real size of each callback.
        SDL_AudioSpec have;
        SDL_zero(have);
        id_ = SDL_OpenAudioDevice(nullptr, 0, &ask, &have, SDL_AUDIO_ALLOW_SAMPLES_CHANGE);
        if (id_ == 0) {
            error = SDL_GetError();
            return false;
        }
        format_.sampleRate = have.freq;
        format_.channels = have.channels;
        format_.bufferFrames = have.samples;
        return true;
    }

    void start() override {
        if (id_) SDL_PauseAudioDevice(id_, 0);
    }
    void stop() override {
        if (id_) SDL_PauseAudioDevice(id_, 1);   // takes the device lock: no callback is mid-flight after this
    }
    void close() override {
        if (id_) SDL_CloseAudioDevice(id_);
        id_ = 0;
    }

    AudioFormat format() const override { return format_; }

    // SDL does not report the driver's own queue. One buffer is what it promises: the
    // callback fills a buffer that starts playing when the one before it ends.
    int latencyFrames() const override { return format_.bufferFrames; }

    const char* backendName() const override {
        const char* name = SDL_GetCurrentAudioDriver();
        return name ? name : "sdl";
    }

private:
    static void SDLCALL callback(void* userdata, Uint8* stream, int len) {
        SdlAudioDevice* self = static_cast<SdlAudioDevice*>(userdata);
        const int frames = len / int(sizeof(float) * size_t(self->format_.channels));
        self->render_(self->user_, reinterpret_cast<float*>(stream), frames, nullptr);
    }

    SDL_AudioDeviceID id_ = 0;
    AudioRenderFn render_ = nullptr;
    void* user_ = nullptr;
    AudioFormat format_;
};

}  // namespace

std::unique_ptr<AudioDevice> makeSdlAudioDevice() {
    return std::unique_ptr<AudioDevice>(new SdlAudioDevice());
}

}  // namespace plat
}  // namespace nr
