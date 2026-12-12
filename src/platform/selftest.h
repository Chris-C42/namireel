// SPDX-License-Identifier: GPL-3.0-or-later
// Checks of the platform layer that need no device, window, or sound card. They run from the
// command line (--self-test-input, --self-test-audio), so they can run on the handheld too,
// and as the nr_platform_selftest program in the desktop test suite.
#pragma once

namespace nr {
namespace plat {

// The evdev parser fed with made-up kernel events: every button, the D-pad, the sticks and
// their dead zone, the triggers, the slider both ways round, dropped events. Prints a summary
// and returns 0 when everything passed, 1 otherwise.
int runInputSelfTest();

// Float to 16-bit conversion, and (with ALSA) that alsa-lib accepts the softvol definition.
int runAudioSelfTest();

}  // namespace plat
}  // namespace nr
