// SPDX-License-Identifier: GPL-3.0-or-later
// The scripted headless run: no visible window, no sound device, virtual time at exactly
// 60 frames per second. Each frame:
//
//   Script::frame -> App::input -> App::update(1/60) -> App::draw into 1024 x 768
//     -> App::renderAudio for exactly 800 frames (appended to the WAV) -> any screenshots
//
// Nothing here reads a clock, so a script gives the same PNGs and WAV on every run with
// the same GL driver.
#include <cstdio>
#include <cstring>
#include <memory>
#include <vector>

#include <SDL.h>

#include "core/types.h"
#include "platform/capture_device.h"
#include "platform/files.h"
#include "platform/frame_stats.h"
#include "platform/gl_canvas.h"
#include "platform/script.h"
#include "platform/window.h"

namespace nr {
namespace plat {

int runScript(const Options& options, const AppConfig& config) {
    std::vector<uint8_t> text;
    if (!readFile(options.scriptFile, text)) {
        std::fprintf(stderr, "namireel: cannot read the script %s\n", options.scriptFile.c_str());
        return 2;
    }
    std::string error;
    Script script;
    if (!script.parse(std::string(text.begin(), text.end()), error)) {
        std::fprintf(stderr, "namireel: %s: %s\n", options.scriptFile.c_str(), error.c_str());
        return 2;
    }

    const bool takeShots = !options.shotsDir.empty();
    if (takeShots && !makeDirs(options.shotsDir)) {
        std::fprintf(stderr, "namireel: cannot create the folder %s\n", options.shotsDir.c_str());
        return 1;
    }
    if (!takeShots && script.shotCount() > 0)
        std::fprintf(stderr, "namireel: no --shots folder given; the script's %d screenshots are skipped\n",
                     script.shotCount());

    if (SDL_Init(SDL_INIT_VIDEO) != 0) {
        std::fprintf(stderr, "namireel: SDL could not start: %s\n", SDL_GetError());
        return 1;
    }

    const int width = int(kCanvasW), height = int(kCanvasH);
    GlWindow win;
    if (!win.create("NamiReel (scripted run)", width, height, SDL_WINDOW_HIDDEN | SDL_WINDOW_BORDERLESS,
                    !options.forceFbo, error)) {
        std::fprintf(stderr, "namireel: %s\n", error.c_str());
        SDL_Quit();
        return 1;
    }
    SDL_GL_SetSwapInterval(0);

    int result = 0;
    int dw = 0, dh = 0;
    SDL_GL_GetDrawableSize(win.window, &dw, &dh);
    std::unique_ptr<GlCanvas> canvas;
    if (dw != width || dh != height) {
        std::fprintf(stderr, "namireel: wanted a %dx%d drawing surface but got %dx%d\n", width, height, dw, dh);
        result = 1;
    } else {
        CanvasOptions canvasOptions;
        canvasOptions.forceFbo = options.forceFbo;
        canvasOptions.antialias = !options.noAntialias;
        canvasOptions.stencilStrokes = !options.noStencilStrokes;
        canvasOptions.plainDraws = options.plainDraws;
        canvasOptions.timeCalls = options.timeCanvas;
        canvas = GlCanvas::create(joinPath(config.assetDir, "fonts"), canvasOptions, error);
        if (!canvas) {
            std::fprintf(stderr, "namireel: %s\n", error.c_str());
            result = 1;
        }
    }

    WavWriter wav;
    if (result == 0 && !options.wavFile.empty()) {
        const std::string dir = parentDir(options.wavFile);
        if (!dir.empty()) makeDirs(dir);
        if (!wav.open(options.wavFile, kSampleRate, 2)) {
            std::fprintf(stderr, "namireel: cannot write %s\n", options.wavFile.c_str());
            result = 1;
        }
    }

    if (result == 0) {
        std::printf("namireel: %s\n", canvas->description().c_str());

        const int audioFrames = kSampleRate / kScriptFps;   // 800
        std::vector<float> audio(size_t(audioFrames) * 2);
        std::vector<uint8_t> pixels;
        std::vector<std::string> shots;
        InputFrame frame;
        int frames = 0, shotsWritten = 0;
        // The only clock read in a scripted run: how long drawing took, for the log. Nothing
        // the app sees depends on it.
        FrameStats stats;
        const Uint64 clock = SDL_GetPerformanceCounter();
        const double tick = 1.0 / double(SDL_GetPerformanceFrequency());
        // A microphone that hears a soft hum, a frame's worth before each frame (wave 6).
        std::unique_ptr<ScriptCapture> mic = makeScriptCapture();
        {
            AppConfig scripted = config;
            scripted.virtualTime = true;
            // A script may ask for the start-up offer of updates (scripts/README.md).
            const std::string all(text.begin(), text.end());
            scripted.scriptedOfferAtStart = all.find("\n#! updates: offer at start") != std::string::npos;
            // ... and for the help a newcomer gets (wave 9): the welcome at the first start (a
            // scripted run's data folder starts empty), and the first-day tips.
            scripted.welcome = all.find("\n#! welcome") != std::string::npos;
            scripted.tips = all.find("\n#! tips") != std::string::npos;
            App app(scripted);
            app.setCapture(mic.get());
            for (int f = 0; f < script.frameCount() && result == 0; ++f) {
                script.frame(f, frame, shots);
                // `row`: select a system sheet row by its label, before this frame's input.
                for (const Script::RowRequest& rq : script.rowRequests()) {
                    if (!app.selectSheetRow(rq.label)) {
                        std::fprintf(stderr, "namireel: %s: line %d: no system sheet row \"%s\" to select (is the sheet open?)\n",
                                     options.scriptFile.c_str(), rq.line, rq.label.c_str());
                        result = 1;
                    }
                }
                if (result != 0) break;
                // `welcome`: the welcome card, with a made-up welcome.txt.
                for (const std::string& w : script.welcomeRequests()) app.showWelcome(w);
                // `chords`: chords on the lane, so that a script need not make them by hand.
                for (const std::vector<int>& d : script.chordRequests()) app.putChords(d);
                mic->hear(audioFrames);
                app.input(frame);
                app.update(1.0 / double(kScriptFps));

                canvas->resetStats();
                const double t0 = double(SDL_GetPerformanceCounter() - clock) * tick;
                canvas->beginFrame(width, height);
                app.draw(*canvas);
                const double t1 = double(SDL_GetPerformanceCounter() - clock) * tick;
                canvas->endFrame();
                const double t2 = double(SDL_GetPerformanceCounter() - clock) * tick;
                stats.addDrawn(t1 - t0, t2 - t1, 0.0, canvas->stats());

                std::memset(audio.data(), 0, audio.size() * sizeof(float));
                app.renderAudio(audio.data(), audioFrames, nullptr);
                if (wav.isOpen() && !wav.append(audio.data(), audioFrames)) {
                    std::fprintf(stderr, "namireel: cannot write %s\n", options.wavFile.c_str());
                    result = 1;
                }

                // Screenshots come from the window's back buffer, the same pixels a swap
                // would show, so they cover the off-screen path's copy to the window too.
                for (size_t i = 0; i < shots.size() && takeShots; ++i) {
                    const std::string path = joinPath(options.shotsDir, shots[i] + ".png");
                    if (!canvas->readPixels(width, height, pixels) || !writePng(path, pixels.data(), width, height)) {
                        std::fprintf(stderr, "namireel: cannot write %s\n", path.c_str());
                        result = 1;
                    } else {
                        ++shotsWritten;
                    }
                }

                SDL_GL_SwapWindow(win.window);
                SDL_PumpEvents();
                ++frames;
                if (app.wantsQuit()) break;
            }
            app.saveNow();
            app.setCapture(nullptr);
        }
        if (wav.isOpen() && !wav.close()) {
            std::fprintf(stderr, "namireel: cannot finish %s\n", options.wavFile.c_str());
            result = 1;
        }
        stats.print("whole run", 0.0, options.timeCanvas);
        std::printf("namireel: ran %d frames (%.2f s of virtual time), %d screenshots%s%s\n", frames,
                    double(frames) / double(kScriptFps), shotsWritten,
                    options.wavFile.empty() ? "" : ", sound in ", options.wavFile.c_str());
    }

    canvas.reset();
    win.destroy();
    SDL_Quit();
    return result;
}

}  // namespace plat
}  // namespace nr
