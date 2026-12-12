// SPDX-License-Identifier: GPL-3.0-or-later
#include "platform/platform_main.h"

#include <cstdio>
#include <string>
#include <vector>

#include <SDL.h>

#include "core/cpu_list.h"
#include "core/version.h"
#include "platform/capture_device.h"
#include "platform/files.h"
#include "platform/options.h"
#include "platform/selftest.h"
#include "platform/window.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>
#endif

namespace nr {
namespace plat {

namespace {

bool g_errorBoxes = false;

std::vector<std::string> arguments(int argc, char** argv) {
    std::vector<std::string> args;
#ifdef _WIN32
    // argv is in the ANSI code page here; the wide command line gives UTF-8 for any path.
    int count = 0;
    if (wchar_t** wide = CommandLineToArgvW(GetCommandLineW(), &count)) {
        for (int i = 1; i < count; ++i) {
            const int n = WideCharToMultiByte(CP_UTF8, 0, wide[i], -1, nullptr, 0, nullptr, nullptr);
            std::string s(size_t(n > 1 ? n - 1 : 0), '\0');
            if (n > 1) WideCharToMultiByte(CP_UTF8, 0, wide[i], -1, &s[0], n, nullptr, nullptr);
            args.push_back(s);
        }
        LocalFree(wide);
        return args;
    }
#endif
    for (int i = 1; i < argc; ++i) args.push_back(argv[i]);
    return args;
}

// Windows programs built for the console get a console window when started from Explorer.
// If that window is ours alone, let it go; errors then need a message box.
void leaveOwnConsole() {
#ifdef _WIN32
    DWORD ids[2];
    if (GetConsoleProcessList(ids, 2) == 1) {
        FreeConsole();
        g_errorBoxes = true;
    }
#endif
}

}  // namespace

void setErrorBoxes(bool on) { g_errorBoxes = on; }

void reportError(const std::string& message) {
    std::fprintf(stderr, "namireel: %s\n", message.c_str());
    if (g_errorBoxes) SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "NamiReel", message.c_str(), nullptr);
}

}  // namespace plat

int platformMain(int argc, char** argv) {
    using namespace plat;
    SDL_SetMainReady();
#ifndef _WIN32
    // On the device stdout goes to a log file. Line buffering keeps the log complete up to
    // the last line even if the program is killed.
    std::setvbuf(stdout, nullptr, _IOLBF, 0);
#endif

#if defined(NR_DEVICE_BUILD) && NR_DEVICE_BUILD
    const bool deviceBuild = true;
#else
    const bool deviceBuild = false;
#endif

    Options options;
    std::string error;
    if (!parseOptions(arguments(argc, argv), options, error)) {
        std::fprintf(stderr, "namireel: %s\n\n%s", error.c_str(), usageText());
        return 2;
    }
    if (options.help) {
        std::fputs(usageText(), stdout);
        return 0;
    }
    if (options.version) {
        // The updater checks a new version's answer to this before trusting it.
        std::printf("NamiReel %s\n", appVersion());
        return 0;
    }
    if (options.selfTestInput || options.selfTestAudio || options.selfTestCapture) {
        int result = 0;
        if (options.selfTestInput && runInputSelfTest() != 0) result = 1;
        if (options.selfTestAudio && runAudioSelfTest() != 0) result = 1;
        if (options.selfTestCapture && runCaptureSelfTest(deviceBuild || options.audio == "alsa") != 0) result = 1;
        return result;
    }
    if (!finishOptions(options, deviceBuild, error)) {
        std::fprintf(stderr, "namireel: %s\n", error.c_str());
        return 2;
    }

    AppConfig config;
    config.assetDir = options.assetDir.empty() ? joinPath(exeDir(), "assets") : options.assetDir;
    config.deviceBuild = deviceBuild;
    config.audioThreads = options.audioThreads;
    config.audioStretchUs = options.audioStretchUs > 0 ? options.audioStretchUs : 0;
    config.audioCpusAuto = options.audioCpus == "auto";
    if (options.micTripFrames >= 0) config.micTripFrames = options.micTripFrames;
    if (!config.audioCpusAuto) parseCpuList(options.audioCpus, config.audioCpus);
    // Updates: the launcher names the app folder; the address is the build's unless given.
    config.appRoot = options.appRoot;
    config.updateUrl = options.updateUrl.empty() ? std::string(builtUpdateUrl()) : options.updateUrl;
    config.updateLane = options.updateLane;
    config.caFile = joinPath(exeDir(), "cacert.pem");
    if (!options.toolArgs.empty()) {
        // A headless tool: no window, no sound device, and no data folder unless one was named.
        config.dataDir = options.dataDir;
        const int result = App::runTool(config, options.toolArgs);
        if (result >= 0) return result;
        std::fprintf(stderr, "namireel: this program has no %s\n", options.toolArgs[0].c_str());
        return 2;
    }
    if (!options.dataDir.empty()) config.dataDir = options.dataDir;
    else config.dataDir = deviceBuild ? std::string("/mnt/SDCARD/NamiReel") : joinPath(homeDir(), "NamiReel");
    config.openProject = options.projectDir;

    if (!makeDirs(config.dataDir))
        std::fprintf(stderr, "namireel: cannot create the data folder %s\n", config.dataDir.c_str());

    if (!options.scriptFile.empty()) {
        // A scripted run shows the updates row and cards with a made-up updater.
        config.updates = AppConfig::Updates::Scripted;
        return runScript(options, config);
    }

    // Only the Brick Pro build updates itself, and only when its launcher started it.
    if (deviceBuild && !config.appRoot.empty()) config.updates = AppConfig::Updates::Live;
    // Help for a newcomer: the welcome at the first start, and first-day tips (wave 9).
    config.welcome = true;
    config.tips = true;
    std::printf("namireel: NamiReel %s, %s build; updates: %s\n", appVersion(), deviceBuild ? "Brick Pro" : "desktop",
                config.updates == AppConfig::Updates::Live
                    ? (config.updateUrl.empty() ? "none (this build has no update address)" : config.updateUrl.c_str())
                    : (deviceBuild ? "none (not started by the launcher)" : "none (desktop builds do not update)"));
    leaveOwnConsole();
    return runLive(options, config);
}

}  // namespace nr
