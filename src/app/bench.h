// SPDX-License-Identifier: GPL-3.0-or-later
// namireel --bench: how long the sound engine takes to render a tape, measured through the
// same AudioEngine::render() the sound device calls. No window, no sound device, no sound.
//
//   namireel --bench TAPE [options]
//
//   TAPE             a tape's folder (the one holding project.json), or the word "synthetic"
//                    for a dense tape built in code (audio/heavy_tape.h), or the word "hashes"
//                    (see below)
//   --threads N      render threads, 1 to 8 (default 1: the audio thread alone)
//   --auto           use the extra threads only while the load calls for them, as the app
//                    does; without it they are used in every callback
//   --seconds S      how much audio to measure (default 20)
//   --warm S         audio rendered first and left out of the figures (default 2)
//   --period N       frames per callback (default 256, the Brick Pro's)
//   --paced          keep a sound device's time: sleep until the device would have room for
//                    the next period, at real-time priority with memory locked. Wake-up cost
//                    and the CPU's frequency scaling are then in the figures, and a callback
//                    that would have left the device dry counts as an underrun
//   --periods N      periods in the device buffer the pacing imitates (default 3)
//   --priority N     SCHED_FIFO priority of the audio thread when paced (default 50; 0: none)
//   --cpu N          keep the audio thread on CPU N
//   --chord T        hold a seven-note chord on track T (1 to 8), a new one every bar
//   --arp T          run an arpeggio through the performer on track T (1 to 8) as well
//   --stopped        leave the tape stopped: live notes only
//   --profile        time every module and stage (a little slower: more looks at the clock)
//
// It prints the average, 99th-percentile, and worst callback, how many callbacks passed 80%
// and 100% of their period, the cost of each track and stage (with --profile), what the
// threads did, the CPU frequencies seen, and a hash of everything rendered: the hash must be
// the same for every thread count, period, and pacing. The last line, "bench-result:", holds
// the main figures as key=value pairs for scripts.
//
// Unpaced, the audio thread renders flat out, so the CPU governor soon raises the clock; for
// figures at the clock the device really plays at, use --paced.
//
//   namireel --bench hashes
//
// renders every instrument, effect, modulation source, and tape machine by itself, each at
// its defaults and at two other settings, and prints a hash of each render. It is the way to
// tell whether two builds of the program (other compiler flags, another compiler) make the
// same sound bit for bit on one kind of processor: their lists must be the same line for line.
// It rests between renders so the processor stays under half load.
#pragma once

#include <string>
#include <vector>

#include "app/app.h"

namespace nr {

// `args` starts after "--bench". Returns the process exit code.
int runBench(const AppConfig& config, const std::vector<std::string>& args);

}  // namespace nr
