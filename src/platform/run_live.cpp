// SPDX-License-Identifier: GPL-3.0-or-later
// The interactive application. Each screen frame, on the UI thread:
//
//   InputSource::poll -> App::input -> App::update(dt) -> GlCanvas::beginFrame
//     -> App::draw -> GlCanvas::endFrame -> swap
//
// Sound runs on the device's own thread: AudioDevice calls App::renderAudio whenever it
// wants another buffer.
//
// Which input and sound backends run is the command line's choice (finishOptions() fills in
// the build's defaults: SDL on the desktop, evdev and ALSA on the Brick Pro). The log gets one
// line per backend, and frame-rate and canvas lines every minute and at the end
// (platform/frame_stats.h).
#include <cstdio>
#include <memory>

#include <SDL.h>

#include "core/types.h"
#include "platform/audio_device.h"
#include "platform/capture_device.h"
#include "platform/files.h"
#include "platform/frame_stats.h"
#include "platform/gl_canvas.h"
#include "platform/input_source.h"
#include "platform/window.h"

namespace nr {
namespace plat {

namespace {

double secondsSince(Uint64 start) {
    return double(SDL_GetPerformanceCounter() - start) / double(SDL_GetPerformanceFrequency());
}

void renderAudio(void* user, float* out, int frames, const float* in) {
    static_cast<App*>(user)->renderAudio(out, frames, in);
}

std::unique_ptr<InputSource> makeInput(const Options& options) {
#if defined(NR_HAVE_EVDEV) && NR_HAVE_EVDEV
    if (options.input == "evdev") {
        EvdevSettings s;
        s.devicePath = options.inputDevice;
        s.sliderPlayValue = options.sliderPlayValue;
        return makeEvdevInput(s);
    }
#endif
    std::printf("namireel: input: SDL keyboard and game controllers\n");
    return makeSdlInput();
}

// `cpus`: the processors the app's render threads keep to (0: any); the audio thread joins them.
std::unique_ptr<AudioDevice> makeAudio(const Options& options, uint64_t cpus) {
#if defined(NR_HAVE_ALSA) && NR_HAVE_ALSA
    if (options.audio == "alsa") {
        AlsaSettings s;
        s.device = options.audioDevice;
        s.periods = options.audioPeriods;
        s.priority = options.audioPriority;
        s.cpu = options.audioCpu;
        s.cpus = cpus;
        s.ownClockMs = options.audioOwnClockMs;
        if (options.audioBluetooth != "off") s.bluetoothMarker = options.audioBluetooth;
        return makeAlsaAudioDevice(s);
    }
#endif
    (void)cpus;
    return makeSdlAudioDevice();
}

}  // namespace

int runLive(const Options& options, const AppConfig& config) {
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS) != 0) {
        reportError(std::string("SDL could not start: ") + SDL_GetError());
        return 1;
    }

    std::string error;
    GlWindow win;
    Uint32 flags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI;
    if (options.fullscreen) flags |= SDL_WINDOW_FULLSCREEN_DESKTOP;
    if (!win.create("NamiReel", int(kCanvasW), int(kCanvasH), flags, !options.forceFbo, error)) {
        reportError(error);
        SDL_Quit();
        return 1;
    }
    SDL_SetWindowMinimumSize(win.window, 320, 240);
    if (options.fullscreen) SDL_ShowCursor(SDL_DISABLE);
    const bool vsync = SDL_GL_SetSwapInterval(1) == 0;

    {
        SDL_version built, linked;
        SDL_VERSION(&built);
        SDL_GetVersion(&linked);
        int dw = 0, dh = 0;
        SDL_GL_GetDrawableSize(win.window, &dw, &dh);
        const char* driver = SDL_GetCurrentVideoDriver();
        std::printf("namireel: %s build; SDL %d.%d.%d (built with %d.%d.%d), video driver %s, drawable %dx%d, vsync %s\n",
                    config.deviceBuild ? "Brick Pro" : "desktop", linked.major, linked.minor, linked.patch, built.major,
                    built.minor, built.patch, driver ? driver : "?", dw, dh, vsync ? "on" : "off");
    }

    CanvasOptions canvasOptions;
    canvasOptions.forceFbo = options.forceFbo;
    canvasOptions.antialias = !options.noAntialias;
    canvasOptions.stencilStrokes = !options.noStencilStrokes;
    canvasOptions.plainDraws = options.plainDraws;
    canvasOptions.timeCalls = options.timeCanvas;
    std::unique_ptr<GlCanvas> canvas = GlCanvas::create(joinPath(config.assetDir, "fonts"), canvasOptions, error);
    if (!canvas) {
        reportError(error);
        win.destroy();
        SDL_Quit();
        return 1;
    }
    std::printf("namireel: %s\n", canvas->description().c_str());

    FrameStats total;   // frame lengths, from one frame's start to the next
    long drawn = 0;
    int exitCode = 0;   // the app's: 75 asks the launcher to update and start it again
    double seconds = 0.0;
    // The microphone (wave 6): made here, used by the app only while it records. It outlives
    // the App, which is told to let go of it before it goes. On the Brick Pro it is opened once,
    // below, as soon as the output runs, and stands by from then on (wave 7): opening it later
    // would cost the output an underrun each time.
    std::unique_ptr<PlatformCapture> mic = makeCapture(options.audio == "alsa");
    uint64_t micUnderrunsBefore = 0;
    double micOpenedAt = -1.0;
    int latencyTold = -1;   // the output's latency as the app was last told it
    {
        App app(config);
        app.setCapture(mic.get());
        std::unique_ptr<InputSource> input = makeInput(options);

        // No sound device is not fatal: the app still runs, silently.
        std::unique_ptr<AudioDevice> audio = makeAudio(options, app.audioCpus());
        AudioFormat want;
        want.sampleRate = kSampleRate;
        want.channels = 2;
        want.bufferFrames = options.audioPeriod > 0 ? options.audioPeriod : 512;
        if (audio->open(want, renderAudio, &app, error)) {
            const AudioFormat got = audio->format();
            latencyTold = audio->latencyFrames();
            app.setOutputLatency(latencyTold);
            std::printf("namireel: sound through %s: %d Hz, %d channels, %d frames per buffer, latency %d frames (%.1f ms)\n",
                        audio->backendName(), got.sampleRate, got.channels, got.bufferFrames, audio->latencyFrames(),
                        double(audio->latencyFrames()) * 1000.0 / double(got.sampleRate));
            audio->start();
            if (options.micStandby == 1) {
                // After the output has started, so that the order the sound card sees is the
                // one it has always seen; the tape stands still, so an underrun now is silent.
                micUnderrunsBefore = audio->underruns();
                std::string why;
                if (mic->standBy(why)) {
                    micOpenedAt = 0.0;
                    std::printf("namireel: microphone: opened at start-up and kept open (%s); the record panel and recording "
                                "to tape use it without opening the sound card again\n", mic->describe().c_str());
                } else {
                    std::printf("namireel: microphone: not opened at start-up (%s); it will be opened when it is wanted, as before\n",
                                why.c_str());
                }
            }
        } else {
            std::fprintf(stderr, "namireel: no sound: %s\n", error.c_str());
            audio.reset();
        }
        std::fflush(stdout);
        std::fflush(stderr);

        const Uint64 start = SDL_GetPerformanceCounter();
        double prev = 0.0;
        FrameStats minute;
        double minuteStart = 0.0;
        InputFrame frame;
        for (;;) {
            const double now = secondsSince(start);
            double dt = now - prev;
            prev = now;
            if (drawn > 0) {
                total.addLength(dt);
                minute.addLength(dt);
            }
            if (now - minuteStart >= 60.0) {
                minute.print("last minute", now - minuteStart, options.timeCanvas);
                minute = FrameStats();
                minuteStart = now;
            }
            if (dt > 0.1) dt = 0.1;   // a stall (dragging the window, a debugger) is not a time jump

            input->poll(now, float(dt), frame);
            if (input->quitRequested()) break;
            if (options.runSeconds > 0.0 && now >= options.runSeconds) break;

            if (audio && micOpenedAt >= 0.0 && now - micOpenedAt >= 2.0) {
                // For the log: what opening the microphone at start-up cost the output.
                std::printf("namireel: microphone: the two seconds after it was opened at start-up cost the output %llu underruns\n",
                            (unsigned long long)(audio->underruns() - micUnderrunsBefore));
                std::fflush(stdout);
                micOpenedAt = -1.0;
            }
            if (audio) {
                AudioHealth health;
                health.underruns = audio->underruns();
                health.lateWakes = audio->lateWakes();
                health.outputTimed = audio->outputTiming(health.outputFramesAtZero, health.outputRestarts);
                health.routeChanges = audio->routeChanges();
                health.bluetooth = audio->onBluetooth();
                // A headset is later than the codec, and says how much only once it plays.
                const int latency = audio->latencyFrames();
                if (latency != latencyTold) {
                    latencyTold = latency;
                    app.setOutputLatency(latency);
                }
                app.setAudioHealth(health);
            }
            app.input(frame);
            app.update(dt);

            int w = 0, h = 0;
            SDL_GL_GetDrawableSize(win.window, &w, &h);
            canvas->resetStats();
            const double t0 = secondsSince(start);
            canvas->beginFrame(w, h);
            app.draw(*canvas);
            const double t1 = secondsSince(start);
            canvas->endFrame();
            const double t2 = secondsSince(start);
            SDL_GL_SwapWindow(win.window);
            const double t3 = secondsSince(start);
            total.addDrawn(t1 - t0, t2 - t1, t3 - t2, canvas->stats());
            minute.addDrawn(t1 - t0, t2 - t1, t3 - t2, canvas->stats());
            ++drawn;

            if (app.wantsQuit()) break;

            // Swap normally waits for the display. Where it does not, hold to about 60 Hz.
            const double spent = secondsSince(start) - now;
            const bool minimized = (SDL_GetWindowFlags(win.window) & SDL_WINDOW_MINIMIZED) != 0;
            if ((!vsync || minimized) && spent < 1.0 / 60.0) SDL_Delay(Uint32((1.0 / 60.0 - spent) * 1000.0));
            else if (spent < 0.003) SDL_Delay(1);
        }
        seconds = secondsSince(start);

        app.saveNow();
        exitCode = app.exitCode();
        app.setCapture(nullptr);   // closes the microphone if it is open
        if (audio) {
            audio->stop();
            audio->close();
        }
    }

    total.print("whole run", seconds, options.timeCanvas);
    canvas.reset();
    win.destroy();
    SDL_Quit();
    return exitCode;
}

}  // namespace plat
}  // namespace nr
