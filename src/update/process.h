// SPDX-License-Identifier: GPL-3.0-or-later
// Runs another program and waits for it, for the updater: curl, tar, and a staged version's own
// checks. Only ever called from the updater's background thread.
//
// The child is started with posix_spawn (no copy of the app's memory is made), gets no stdin,
// and has its stdout and stderr captured together. File descriptors the app has open (the sound
// card, the controls) are closed in the child where the system lets them be listed. On Windows
// nothing is run: the result says it was not started.
#pragma once

#include <atomic>
#include <functional>
#include <string>
#include <vector>

namespace nr {
namespace upd {

struct ProcessResult {
    bool started = false;    // the program could be started
    int exitCode = -1;       // its exit status when it exited normally
    int signal = 0;          // the signal that ended it, if one did
    bool timedOut = false;   // it ran past the time allowed and was stopped
    bool cancelled = false;  // `cancel` turned true and it was stopped
    std::string output;      // stdout and stderr, at most `maxOutput` bytes of it
    std::string error;       // why it could not be started

    bool ok() const { return started && exitCode == 0 && signal == 0 && !timedOut && !cancelled; }
    // "exit 6", "signal 11", "timed out", "cancelled", "not started: ..." for the log.
    std::string describe() const;
};

// argv[0] is looked up on PATH unless it holds a '/'. `env` entries ("NAME=value") are added to
// the app's own environment. timeoutSeconds <= 0: no limit. A program stopped for its time or
// for `cancel` gets SIGTERM, then SIGKILL a second later.
// `tick`, when given, is called about every 50 ms while the program runs.
ProcessResult runProcess(const std::vector<std::string>& argv, double timeoutSeconds,
                         const std::atomic<bool>* cancel = nullptr, size_t maxOutput = 64 * 1024,
                         const std::vector<std::string>& env = std::vector<std::string>(),
                         const std::function<void()>& tick = std::function<void()>());

// False where runProcess cannot run anything (Windows).
bool canRunProcesses();

}  // namespace upd
}  // namespace nr
