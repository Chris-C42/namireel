// SPDX-License-Identifier: GPL-3.0-or-later
// Denormal protection for the audio thread.
#pragma once

#include <cstdint>

namespace nr {

// Turns on flush-to-zero (and denormals-are-zero on x86) for the calling thread, so decaying
// filter and delay tails cannot fall into the slow denormal range. Call it once at the top
// of the audio thread, and again in any worker thread that renders.
//
// x86 with SSE: sets FTZ and DAZ in MXCSR. AArch64: sets FZ in FPCR. Elsewhere it does
// nothing. Returns true when the mode was set.
bool enableFlushToZero();

// The calling thread's floating-point mode (rounding, flush-to-zero, denormals-are-zero) as
// one number, and the way to give another thread the same. A thread that renders part of what
// the audio thread renders must be in the audio thread's mode, or the two would round or
// flush differently and the output would depend on who rendered what.
//
// x86 with SSE: MXCSR. AArch64: FPCR. Elsewhere 0, and setting does nothing.
uint32_t floatMode();
void setFloatMode(uint32_t mode);

}  // namespace nr
