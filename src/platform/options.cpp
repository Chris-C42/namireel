// SPDX-License-Identifier: GPL-3.0-or-later
#include "platform/options.h"

#include "core/cpu_list.h"

#include <cerrno>
#include <cstdio>
#include <cstdlib>

namespace nr {
namespace plat {

namespace {

#if defined(NR_HAVE_ALSA) && NR_HAVE_ALSA
const bool kHaveAlsa = true;
#else
const bool kHaveAlsa = false;
#endif
#if defined(NR_HAVE_EVDEV) && NR_HAVE_EVDEV
const bool kHaveEvdev = true;
#else
const bool kHaveEvdev = false;
#endif

const int kDefaultAlsaPeriod = 256;
const int kDefaultSdlPeriod = 512;
const int kDefaultPeriods = 3;
const int kDefaultPriority = 50;

// A whole number in [lo, hi], nothing else on the line.
bool parseInt(const std::string& s, int lo, int hi, int& out) {
    if (s.empty()) return false;
    errno = 0;
    char* end = nullptr;
    const long v = std::strtol(s.c_str(), &end, 10);
    if (errno != 0 || !end || *end != '\0' || v < lo || v > hi) return false;
    out = int(v);
    return true;
}

bool parseSeconds(const std::string& s, double& out) {
    if (s.empty()) return false;
    char* end = nullptr;
    const double v = std::strtod(s.c_str(), &end);
    if (!end || *end != '\0' || !(v > 0.0) || v > 1e6) return false;
    out = v;
    return true;
}

// An integer from the environment, or `fallback` when unset or unusable.
int envInt(const char* name, int lo, int hi, int fallback) {
    const char* v = std::getenv(name);
    if (!v || !*v) return fallback;
    int n;
    if (parseInt(v, lo, hi, n)) return n;
    std::fprintf(stderr, "namireel: ignoring %s=%s (expected a whole number from %d to %d)\n", name, v, lo, hi);
    return fallback;
}

}  // namespace

const char* usageText() {
    return
        "NamiReel\n"
        "\n"
        "  --data DIR      where tapes, patches, and samples live (default: NamiReel in your home folder;\n"
        "                  /mnt/SDCARD/NamiReel on the Brick Pro)\n"
        "  --assets DIR    read-only files shipped with the app (default: assets beside the program)\n"
        "  --project DIR   open this tape at start\n"
        "  --fullscreen    start full screen\n"
        "  --force-fbo     draw through the off-screen buffer even when the window has a stencil buffer\n"
        "\n"
        "Drawing, for comparing frame rates (the defaults are the full-quality picture):\n"
        "  --no-stencil-strokes    draw each line in one pass instead of three; see-through lines then\n"
        "                          show darker spots where a line crosses itself\n"
        "  --no-antialias          no smoothing of edges: fewer triangles and no blended fringe\n"
        "  --plain-draws           hand shapes to the GPU as NanoVG does by itself, one draw call or more per\n"
        "                          sub-path, instead of one per shape (the same picture, more calls)\n"
        "  --time-canvas           add the time spent in fills, strokes, and text to the log's canvas line\n"
        "\n"
        "Sound:\n"
        "  --audio sdl|alsa        the output (default: alsa on the Brick Pro, sdl elsewhere; alsa needs Linux)\n"
        "  --audio-period N        frames per period, 16 to 8192 (default 256 with alsa, 512 with sdl;\n"
        "                          also NR_AUDIO_PERIOD)\n"
        "  --audio-periods N       periods in the alsa buffer, 2 to 16 (default 3)\n"
        "  --audio-device NAME     an ALSA PCM to use instead of the codec through softvol and its fallbacks\n"
        "  --audio-bluetooth FILE  with alsa: the file in which the system names a connected Bluetooth headset;\n"
        "                          while it does, the sound goes to the headset (default on the Brick Pro:\n"
        "                          /tmp/btdev_addr; off: never)\n"
        "  --audio-priority N      SCHED_FIFO priority of the alsa thread, 1 to 99, or 0 for none (default 50)\n"
        "  --audio-cpu N           keep the alsa thread on CPU N (default: any)\n"
        "  --audio-threads N       threads that render sound, 1 to 8, or 0 for as many as suit the machine\n"
        "                          (default 0: on the Brick Pro three, the extra two coming in when a tape\n"
        "                          needs them; 1 with --script; also NR_AUDIO_THREADS)\n"
        "  --audio-cpus LIST       the processors those threads keep to: a list like 1-3 or 0,2, or any, or\n"
        "                          auto (default: auto on the Brick Pro, which is every processor but 0,\n"
        "                          where the device's interrupts are handled; any elsewhere)\n"
        "  --audio-stretch US      the longest a render thread works without a real sleep, in microseconds,\n"
        "                          100 to 100000, or 0 for no limit (default 500 on the Brick Pro, so that the\n"
        "                          system's own threads get their turn; 0 elsewhere)\n"
        "  --mic-standby 0|1       with alsa: open the microphone once at start-up and keep it open, so that\n"
        "                          the record panel and recording to tape never open the sound card while\n"
        "                          something plays (default 1; 0 opens it each time it is wanted, with a click)\n"
        "  --mic-trip FRAMES       recording the microphone to tape: the sound card's own delay from its\n"
        "                          output counter to its capture counter, in frames at 48 kHz, 0 to 4800\n"
        "                          (default 96, a guess; a loop-back measurement gives the real figure)\n"
        "  --audio-own-clock MS    with alsa: the audio thread wakes by its own clock this many milliseconds\n"
        "                          after the device should have had room, 0 to 20, or -1 to wait for the\n"
        "                          device alone (default 1)\n"
        "\n"
        "Controls:\n"
        "  --input sdl|evdev       the controls (default: evdev on the Brick Pro, sdl elsewhere; evdev needs Linux)\n"
        "  --input-device PATH     the evdev device (default: the one named \"TRIMUI Player1\";\n"
        "                          also NR_INPUT_DEVICE)\n"
        "  --slider-play-value V   the slider's switch value, 0 or 1, that means PLAY (default 0;\n"
        "                          also NR_SLIDER_PLAY_VALUE)\n"
        "  With evdev, holding Select + Start for a second leaves the app.\n"
        "\n"
        "Scripted run, with no window and no sound device (see scripts/README.md):\n"
        "  --script FILE   run this script at exactly 60 frames per second of virtual time\n"
        "  --shots DIR     write the script's screenshots here as PNG files\n"
        "  --wav FILE      write what the run sounded like (48 kHz, 16-bit stereo)\n"
        "\n"
        "Checks:\n"
        "  --self-test-input   check the evdev event parser with made-up events, then exit\n"
        "  --self-test-audio   check the sample conversion (and the ALSA definition), then exit\n"
        "  --self-test-capture record one second from the microphone, print its levels, then exit\n"
        "                      (alsa on the Brick Pro or with --audio alsa, sdl elsewhere)\n"
        "  --run-for SECONDS   leave by itself after this long\n"
        "  --bench TAPE [...]  time the sound engine on a tape's folder, or on the word synthetic, with no\n"
        "                      window and no sound. Everything after it is the benchmark's own:\n"
        "                      --threads N, --auto, --seconds S, --warm S, --period N, --paced, --periods N,\n"
        "                      --priority N, --cpu N, --chord TRACK, --arp TRACK, --stopped, --profile\n"
        "\n"
        "Updates (the Brick Pro build, started by its launcher; see docs/releasing.md):\n"
        "  --app-root DIR      the app folder the launcher runs from (the launcher gives it)\n"
        "  --update-url URL    where the lane files are, an https:// address (default: the build's own,\n"
        "                      if it has one; without one the app never looks)\n"
        "  --update-lane L     stable or test (default: test when lane.txt in the app folder says so,\n"
        "                      else stable)\n"
        "  --update-tool CMD [...]  check, install, back, or status, headless, against an app folder:\n"
        "                      the updater without the screen, for tests (run it with --help)\n"
        "\n"
        "  --version       print the version and leave\n"
        "  --help          show this text\n";
}

bool parseOptions(const std::vector<std::string>& args, Options& out, std::string& error) {
    for (size_t i = 0; i < args.size(); ++i) {
        const std::string& a = args[i];
        if (a == "--bench" || a == "--update-tool") {
            // The rest of the line belongs to the tool.
            out.toolArgs.assign(args.begin() + (std::ptrdiff_t)i, args.end());
            break;
        }
        std::string* value = nullptr;
        if (a == "--data") value = &out.dataDir;
        else if (a == "--assets") value = &out.assetDir;
        else if (a == "--project") value = &out.projectDir;
        else if (a == "--script") value = &out.scriptFile;
        else if (a == "--shots") value = &out.shotsDir;
        else if (a == "--wav") value = &out.wavFile;
        else if (a == "--audio") value = &out.audio;
        else if (a == "--audio-device") value = &out.audioDevice;
        else if (a == "--audio-bluetooth") value = &out.audioBluetooth;
        else if (a == "--audio-cpus") value = &out.audioCpus;
        else if (a == "--input") value = &out.input;
        else if (a == "--input-device") value = &out.inputDevice;
        else if (a == "--app-root") value = &out.appRoot;
        else if (a == "--update-url") value = &out.updateUrl;
        else if (a == "--update-lane") value = &out.updateLane;

        // Numbers: the option, its range, and where it goes.
        int* number = nullptr;
        int lo = 0, hi = 0;
        if (a == "--audio-period") { number = &out.audioPeriod; lo = 16; hi = 8192; }
        else if (a == "--audio-periods") { number = &out.audioPeriods; lo = 2; hi = 16; }
        else if (a == "--audio-priority") { number = &out.audioPriority; lo = 0; hi = 99; }
        else if (a == "--audio-cpu") { number = &out.audioCpu; lo = -1; hi = 63; }
        else if (a == "--audio-threads") { number = &out.audioThreads; lo = 0; hi = 8; }
        else if (a == "--audio-stretch") { number = &out.audioStretchUs; lo = 0; hi = 100000; }
        else if (a == "--audio-own-clock") { number = &out.audioOwnClockMs; lo = -1; hi = 20; }
        else if (a == "--mic-standby") { number = &out.micStandby; lo = 0; hi = 1; }
        else if (a == "--mic-trip") { number = &out.micTripFrames; lo = 0; hi = 4800; }
        else if (a == "--slider-play-value") { number = &out.sliderPlayValue; lo = 0; hi = 1; }

        if (value || number || a == "--run-for") {
            if (i + 1 >= args.size() || args[i + 1].empty()) {
                error = a + " needs a value";
                return false;
            }
            const std::string& v = args[++i];
            if (value) {
                *value = v;
            } else if (number) {
                if (!parseInt(v, lo, hi, *number)) {
                    error = a + " needs a whole number from " + std::to_string(lo) + " to " + std::to_string(hi) +
                            ", not " + v;
                    return false;
                }
            } else if (!parseSeconds(v, out.runSeconds)) {
                error = "--run-for needs a number of seconds, not " + v;
                return false;
            }
        } else if (a == "--fullscreen") {
            out.fullscreen = true;
        } else if (a == "--force-fbo") {
            out.forceFbo = true;
        } else if (a == "--no-stencil-strokes") {
            out.noStencilStrokes = true;
        } else if (a == "--no-antialias") {
            out.noAntialias = true;
        } else if (a == "--plain-draws") {
            out.plainDraws = true;
        } else if (a == "--time-canvas") {
            out.timeCanvas = true;
        } else if (a == "--self-test-input") {
            out.selfTestInput = true;
        } else if (a == "--self-test-audio") {
            out.selfTestAudio = true;
        } else if (a == "--self-test-capture") {
            out.selfTestCapture = true;
        } else if (a == "--version") {
            out.version = true;
        } else if (a == "--help" || a == "-h") {
            out.help = true;
        } else {
            error = "unknown option: " + a;
            return false;
        }
    }
    if (out.scriptFile.empty() && (!out.shotsDir.empty() || !out.wavFile.empty())) {
        error = "--shots and --wav only work with --script";
        return false;
    }
    if (!out.audio.empty() && out.audio != "sdl" && out.audio != "alsa") {
        error = "--audio is sdl or alsa, not " + out.audio;
        return false;
    }
    if (!out.input.empty() && out.input != "sdl" && out.input != "evdev") {
        error = "--input is sdl or evdev, not " + out.input;
        return false;
    }
    if (!out.updateLane.empty() && out.updateLane != "stable" && out.updateLane != "test") {
        error = "--update-lane is stable or test, not " + out.updateLane;
        return false;
    }
    uint64_t cpus = 0;
    if (!out.audioCpus.empty() && out.audioCpus != "auto" && !parseCpuList(out.audioCpus, cpus)) {
        error = "--audio-cpus is a list like 1-3 or 0,2, or any, or auto, not " + out.audioCpus;
        return false;
    }
    if (out.audioStretchUs > 0 && out.audioStretchUs < 100) {
        error = "--audio-stretch is 0 or at least 100 microseconds";
        return false;
    }
    return true;
}

bool finishOptions(Options& o, bool deviceBuild, std::string& error) {
    if (o.audio.empty()) o.audio = deviceBuild && kHaveAlsa ? "alsa" : "sdl";
    if (o.audio == "alsa" && !kHaveAlsa) {
        error = "this build has no ALSA output (--audio alsa needs a Linux build with ALSA)";
        return false;
    }
    if (o.input.empty()) o.input = deviceBuild && kHaveEvdev ? "evdev" : "sdl";
    if (o.input == "evdev" && !kHaveEvdev) {
        error = "this build has no evdev input (--input evdev needs a Linux build)";
        return false;
    }

    if (o.audioPeriod == 0)
        o.audioPeriod = envInt("NR_AUDIO_PERIOD", 16, 8192, o.audio == "alsa" ? kDefaultAlsaPeriod : kDefaultSdlPeriod);
    if (o.audioPeriods == 0) o.audioPeriods = kDefaultPeriods;
    if (o.audioPriority < 0) o.audioPriority = kDefaultPriority;
    if (o.audioCpu < -1) o.audioCpu = -1;
    // The Brick Pro's render threads keep off the processor that handles its interrupts and
    // work in short stretches; a scripted run renders in made-up time and wants neither.
    const bool handheld = deviceBuild && o.scriptFile.empty();
    if (o.audioCpus.empty()) o.audioCpus = handheld ? "auto" : "any";
    if (o.audioStretchUs < 0) o.audioStretchUs = handheld ? 500 : 0;
    if (o.audioOwnClockMs < -1) o.audioOwnClockMs = 1;
    // A Bluetooth headset takes the sound on the handheld, as it does for the stock programs,
    // unless the command line names one output to use.
    if (o.audioBluetooth.empty()) o.audioBluetooth = handheld && o.audio == "alsa" && o.audioDevice.empty() ? "/tmp/btdev_addr" : "off";
    if (o.micStandby < 0) o.micStandby = o.audio == "alsa" ? 1 : 0;
    // A scripted run pulls its sound on the UI thread in virtual time: extra threads would
    // gain it nothing, so it has them only when asked.
    if (o.audioThreads < 0) o.audioThreads = envInt("NR_AUDIO_THREADS", 0, 8, o.scriptFile.empty() ? 0 : 1);

    if (o.inputDevice.empty()) {
        const char* v = std::getenv("NR_INPUT_DEVICE");
        if (v && *v) o.inputDevice = v;
    }
    if (o.sliderPlayValue < 0) o.sliderPlayValue = envInt("NR_SLIDER_PLAY_VALUE", 0, 1, 0);
    return true;
}

}  // namespace plat
}  // namespace nr
