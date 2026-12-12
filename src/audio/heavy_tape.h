// SPDX-License-Identifier: GPL-3.0-or-later
// A dense tape built in code, for the benchmark (app/bench.h) and for the tests that need a
// real load: eight tracks of the app's own instruments and effects, about as much as a player
// would pile onto one tape.
//
//   1  Halyard   six-note chords, a bar each               Cove, Grotto
//   2  Halyard   seven-note chords, half a bar each        Swell, Grotto      Buoy on the instrument
//   3  Tide      a line in eighths with glides             Grotto, Swell
//   4  Shingle   a full drum pattern                       Sluice, Grotto
//   5  Tide      a sixteen-step pattern with locks,        (none)             two Buoys, B moving A
//                and four bars of printed audio
//   6  Shingle   a sparse second kit
//   7  Tide      a held three-note pad
//   8  Tide      a run of sixteenths
//
// Tracks 1 to 4 also feed both sends (Grotto on A, Cove on B), and the master's EQ and
// compressor are on. 96 BPM, eight bars, with the loop on over all of them. Nothing in it is
// random: the same call always gives the same tape, so its render can be compared bit for bit.
#pragma once

#include "engines/registry.h"
#include "model/project.h"
#include "model/takes.h"

namespace nr {

constexpr int kHeavyTapeBars = 8;
constexpr double kHeavyTapeBpm = 96.0;

// The registry needs the built-in modules; one that is missing leaves its slot empty. The
// printed audio on track 5 is added to `takes`. `machine` is the tape machine's id.
Project makeHeavyTape(const ModuleRegistry& registry, TakeStore& takes, const char* machine = "nami.clean");

}  // namespace nr
