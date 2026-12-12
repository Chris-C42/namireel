// SPDX-License-Identifier: GPL-3.0-or-later
// The entry point of the SDL platform layer. A program's main() calls this and returns its
// result; everything else (window, GL, sound, input, scripted runs, the command line) is
// behind it. The nr::App it drives is whichever one the program links.
#pragma once

namespace nr {

// Returns the process exit code: 0 on success, 1 when something failed at run time,
// 2 for a bad command line or script.
int platformMain(int argc, char** argv);

}  // namespace nr
