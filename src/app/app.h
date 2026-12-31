// SPDX-License-Identifier: GPL-3.0-or-later
// The whole application behind one small interface, so the platform layer (a window with
// sound, or a headless scripted run) can drive it without knowing what is inside.
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "gfx/canvas.h"
#include "ui/input.h"

namespace nr {

class CaptureDevice;   // core/capture.h

struct AppConfig {
    std::string dataDir;        // where tapes, patches, and samples live
    std::string assetDir;       // read-only files shipped with the app
    std::string openProject;    // project folder to open at start; empty = the last one or a new tape
    bool deviceBuild = false;   // true on the Brick Pro
    // Threads that render sound, the audio thread included: 1 is the audio thread alone, 0 as
    // many as suit this machine (one core is left for the screen). The output is the same bit
    // for bit whatever the number.
    int audioThreads = 1;
    // How those threads share their processors with everything else (audio/render_pool.h).
    // audioStretchUs: the longest one works without a real sleep, in microseconds; 0 = no
    // limit, as on a desktop. audioCpus: the processors they keep to, one bit each, 0 = any;
    // with audioCpusAuto the app chooses (every processor but 0 where that leaves each thread
    // one of its own). None of it changes what is rendered.
    int audioStretchUs = 0;
    uint64_t audioCpus = 0;
    bool audioCpusAuto = false;
    // Recording the microphone to tape (app/take_recorder.h): the sound card's own round
    // trip beyond what its counters say, in frames. A guess until it has been measured.
    int micTripFrames = 96;
    // The platform pulls the sound itself in made-up time (a scripted run), so how long a
    // callback takes says nothing: the load figure and its warning are not shown, and a
    // script's pictures stay the same on every run however busy the machine is.
    bool virtualTime = false;

    // Updates over Wi-Fi (wave 8; src/update/updater.h).
    //   Off       nothing about updates shows (desktop builds, tests)
    //   Live      the Brick Pro build started by its launcher: checks at start, offers, installs
    //   Scripted  a made-up updater that moves with the frames, so scripted runs can show the
    //             updates row and its cards (update/scripted.h)
    enum class Updates : uint8_t { Off, Live, Scripted };
    Updates updates = Updates::Off;
    std::string appRoot;        // the app folder the launcher runs from ("" when not started by it)
    std::string updateUrl;      // where the lane files are ("" = never look)
    std::string updateLane;     // "stable", "test", or "" = lane.txt in the app folder, else stable
    std::string caFile;         // the CA bundle curl is given (cacert.pem beside the program)
    // A scripted run whose script says "#! updates: offer at start": its made-up updater checks
    // at start and the start-up offer card shows, as on the device (scripts/w8-start-offer.nrs).
    bool scriptedOfferAtStart = false;

    // Help for a newcomer (wave 9; ui/help/). On in the live app; off in tests and scripted runs
    // unless they ask ("#! welcome", "#! tips"), so their pictures and timing stay as they were.
    //   welcome   the welcome card at the first start (a data folder without state.json)
    //   tips      first-day tips in the status strip
    bool welcome = false;
    bool tips = false;
};

// What the platform's sound output has been through, for the app's overload warning and log.
struct AudioHealth {
    uint64_t underruns = 0;     // times the device ran dry since it was started
    uint64_t lateWakes = 0;     // times it had room that it had not announced (platform/audio_device.h)
    // Where the output stream is in time (core/stream_clock.h), counted in the frames the app
    // has rendered: the frame leaving the converter at steady time t is outputFramesAtZero +
    // t * rate. Not timed: the backend cannot say (SDL), or has not played long enough yet.
    bool outputTimed = false;
    double outputFramesAtZero = 0.0;
    uint32_t outputRestarts = 0;   // times the output stream has stopped and started again
    // The sound moved to a Bluetooth headset or back (platform/audio_device.h): how often
    // since the start, and where it is now.
    uint32_t routeChanges = 0;
    bool bluetooth = false;
};

class App {
public:
    explicit App(const AppConfig& config);
    ~App();

    // UI thread, once per screen frame, in this order.
    void input(const InputFrame& frame);
    void update(double dt);
    void draw(Canvas& canvas);

    // Audio thread. Writes `frames` interleaved stereo float frames at kSampleRate.
    // `in` is interleaved stereo input for the same frames, or nullptr when there is none.
    void renderAudio(float* out, int frames, const float* in);

    // The platform reports the output latency it measured or was promised, in frames.
    void setOutputLatency(int frames);
    // The platform reports how its sound output is doing. UI thread, as often as it likes.
    void setAudioHealth(const AudioHealth& health);
    // The processors the render threads keep to, one bit each (0: any), for the platform to
    // keep its audio thread to as well.
    uint64_t audioCpus() const;

    // A program's own headless tools, run in place of the app (namireel: --bench, see
    // app/bench.h). `args` is the command line from the tool's name on. Returns the process
    // exit code, or -1 when this program has no such tool.
    static int runTool(const AppConfig& config, const std::vector<std::string>& args);
    // The microphone, which the app opens only while it records (core/capture.h); nullptr when
    // there is none. The platform owns it and keeps it until the App is gone.
    void setCapture(CaptureDevice* device);

    bool wantsQuit() const;
    // The process exit status the app wants once it has quit: 0, or kRestartExitCode (75,
    // update/updater.h) when its launcher is to install an update or go back and start it again.
    int exitCode() const;
    // Flush everything to storage. Called on quit and before the device sleeps.
    void saveNow();

    // Scripted runs (the `row` command, wave 8): select the open system sheet's row with this
    // label ("export mix"), as the D-pad would. False when no sheet is open or it has no such row.
    bool selectSheetRow(const std::string& label);
    // Scripted runs (the `welcome` command, wave 9): show the welcome card as if welcome.txt held
    // `text` (its first line a name, the rest a note).
    void showWelcome(const std::string& text);
    // Scripted runs (the `chords` command, wave 12): chords on the chord lane from the tape's start, a
    // bar each, by their degrees of the key (1 to 7), as one undo step.
    void putChords(const std::vector<int>& degrees);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace nr
