// SPDX-License-Identifier: GPL-3.0-or-later
// The command line.
#pragma once

#include <string>
#include <vector>

namespace nr {
namespace plat {

struct Options {
    std::string dataDir;       // --data DIR      tapes, patches, samples
    std::string assetDir;      // --assets DIR    read-only files shipped with the app
    std::string projectDir;    // --project DIR   tape to open at start
    std::string scriptFile;    // --script FILE   run headless from a script
    std::string shotsDir;      // --shots DIR     where the script's screenshots go
    std::string wavFile;       // --wav FILE      what the scripted run sounded like
    bool fullscreen = false;   // --fullscreen
    bool forceFbo = false;     // --force-fbo     draw through the off-screen buffer
    bool noStencilStrokes = false;   // --no-stencil-strokes   NanoVG without its stencil strokes
    bool noAntialias = false;        // --no-antialias         NanoVG without edge antialiasing
    bool plainDraws = false;         // --plain-draws          one GL draw call or more per sub-path, as NanoVG does
    bool timeCanvas = false;         // --time-canvas          log the time spent in fills, strokes, and text
    bool help = false;         // --help

    // Sound. Empty or 0 means "not given"; finishOptions() fills in the defaults.
    std::string audio;         // --audio sdl|alsa         (alsa: Linux builds; the device default)
    std::string audioDevice;   // --audio-device NAME      an ALSA PCM instead of the usual chain
    std::string audioBluetooth; // --audio-bluetooth FILE|off  where the system names a connected Bluetooth headset
    int audioPeriod = 0;       // --audio-period N         frames per period (NR_AUDIO_PERIOD)
    int audioPeriods = 0;      // --audio-periods N        periods in the ALSA buffer
    int audioPriority = -1;    // --audio-priority N       SCHED_FIFO priority, 0 = none
    int audioCpu = -2;         // --audio-cpu N            pin the ALSA thread to a CPU, -1 = any
    int audioThreads = -1;     // --audio-threads N        threads that render sound; 0 = as many as suit
                               //                          the machine (NR_AUDIO_THREADS)
    std::string audioCpus;     // --audio-cpus LIST|any|auto   processors the render threads keep to
    int audioStretchUs = -1;   // --audio-stretch US       the longest they work without a real sleep; 0 = no limit
    int audioOwnClockMs = -2;  // --audio-own-clock MS     the alsa thread's own wake-up; -1 = the device's alone

    // Controls.
    std::string input;         // --input sdl|evdev        (evdev: Linux builds; the device default)
    std::string inputDevice;   // --input-device PATH      (NR_INPUT_DEVICE)
    int sliderPlayValue = -1;  // --slider-play-value 0|1  (NR_SLIDER_PLAY_VALUE)

    double runSeconds = 0.0;   // --run-for SECONDS        leave by itself (for tests)
    bool selfTestInput = false;   // --self-test-input
    bool selfTestAudio = false;   // --self-test-audio

    // A headless tool of the program's own (App::runTool): its name and everything after it.
    std::vector<std::string> toolArgs;   // --bench TAPE [options], --update-tool COMMAND [options]

    // Updates (wave 8; src/update/updater.h). Only the Brick Pro build started by its launcher
    // updates itself.
    bool version = false;      // --version          print "NamiReel <version>" and leave
    std::string appRoot;       // --app-root DIR     the app folder the launcher runs from
    std::string updateUrl;     // --update-url URL   where the lane files are (default: the build's)
    std::string updateLane;    // --update-lane stable|test   (default: lane.txt, else stable)
    bool selfTestCapture = false; // --self-test-capture (platform/capture_device.h)
    int micStandby = -1;          // --mic-standby 0|1   open the microphone at start-up and keep it open
    int micTripFrames = -1;       // --mic-trip FRAMES   the sound card's own round trip, for microphone takes
};

// args excludes the program name. On failure returns false and explains in `error`.
bool parseOptions(const std::vector<std::string>& args, Options& out, std::string& error);

// Fills what the command line left open from the environment (NR_AUDIO_PERIOD,
// NR_INPUT_DEVICE, NR_SLIDER_PLAY_VALUE), then from the build's defaults: on the device ALSA
// and evdev, on the desktop SDL for both. Returns false, with `error`, for a backend this
// build does not have. Bad environment values are reported on stderr and ignored.
bool finishOptions(Options& o, bool deviceBuild, std::string& error);

const char* usageText();

}  // namespace plat
}  // namespace nr
