// SPDX-License-Identifier: GPL-3.0-or-later
// Sequencer toys (wave 12): what a clip that makes its own notes is made from.
//
//   Ring    up to four Euclidean rings: so many hits spread as evenly as they go over so many
//           steps, turned, each playing one voice or pad
//   Buoys   a row of bell buoys rocking on a swell, each at a rate that is a simple fraction of
//           the first one's, ringing at the top of its swing
//   Pool    pebbles thrown into a ring of walls that turns, each wall ringing when it is hit
//
// A toy plays in passes. toyPass() gives what one pass hits: which of the toy's things (a ring, a
// buoy, a wall), when, and how hard. It knows nothing of pitch: the clip that holds the toy turns
// things into voices of the chord or into pads (model/toy_clip.h).
//
// The seed is what a re-roll changes. Each pass takes a roll from it: with `vary` off every pass
// has the same one; with it on, the pass's place on the tape goes in too, as a pattern's chance
// is diced (stepRoll in model/pattern.h). There is no running generator and no clock anywhere, and
// everything here is whole numbers, so the same toy makes the same notes on every machine.
//
// A Toy is immutable once shared, as a kit is: an edit makes another and puts it in the clip.
#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "core/types.h"

namespace nr {

enum class ToyKind : uint8_t { Ring = 0, Buoys = 1, Pool = 2 };
constexpr int kToyKinds = 3;
const char* toyKindName(ToyKind kind);   // "ring", "bell buoys", "rock pool"
const char* toyKindId(ToyKind kind);     // as written in a file: "ring", "buoys", "pool"

// Where each number lives in Toy::v. The first eighteen mean the same in every toy.
enum ToyValue : int {
    kToyVoice = 0,     // [8] the chord voice each thing plays on a synth, from 0
    kToyPad = 8,       // [8] ... and the pad on a drum track, from 0
    kToyGate = 16,     // how long a note is: an index into kToyGates
    kToyStray = 17,    // percent: how much the roll is let do (the ring's scatter, the buoys' stray)
    // the ring
    kRingStep = 18,    // a step's length: an index into kToySteps
    kRingSteps = 20,   // [4]
    kRingHits = 24,    // [4]
    kRingTurn = 28,    // [4]
    kRingLevel = 32,   // [4] velocity
    // the buoys
    kBuoyCount = 20,
    kBuoySwell = 21,   // percent: how hard they ring
    kBuoyPeriod = 22,  // the first buoy's swing: an index into kBuoyPeriods
    kBuoySpread = 23,  // each buoy swings this many quarters of that longer than the one before
    // the pool
    kPoolPebbles = 20,
    kPoolWalls = 21,
    kPoolGravity = 22, // percent
    kPoolSpin = 23,    // -100..100, clockwise positive
    kPoolBounce = 24,  // percent
    kPoolSnap = 25,    // the grid hits land on: an index into kPoolSnaps
    kToyValues = 40
};

constexpr int kToyThings = 8;        // the most buoys or walls
constexpr int kToyRings = 4;
constexpr int kMaxPebbles = 6;
constexpr int kToyGateChoices = 7;
constexpr int32_t kToyGates[kToyGateChoices] = {60, 120, 240, 480, 960, 1920, 3840};
constexpr int kToyStepChoices = 6;   // the pattern's step lengths, coarse to fine
constexpr int32_t kToySteps[kToyStepChoices] = {kPPQ, kPPQ / 2, kPPQ / 3, kPPQ / 4, kPPQ / 6, kPPQ / 8};
constexpr int kBuoyPeriodChoices = 5;
constexpr int32_t kBuoyPeriods[kBuoyPeriodChoices] = {240, 480, 960, 1920, 3840};
constexpr int kPoolSnapChoices = 6;  // 0: where they fall
constexpr int32_t kPoolSnaps[kPoolSnapChoices] = {0, 120, 160, 240, 320, 480};

// A pass is this long at least and at most, in ticks.
constexpr int32_t kMinToyPass = 120;
constexpr int32_t kMaxToyPass = 1 << 17;

struct Toy {
    ToyKind kind = ToyKind::Ring;
    uint32_t seed = 1;
    bool vary = false;          // every pass has a roll of its own
    uint8_t base = 60;          // the note the voices climb from where no chord sounds, and the
                                // octave they play in where one does (model/toy_clip.h)
    int32_t offset = 0;         // how far into a pass the clip begins: 0 until a cut makes it so
    std::array<int16_t, kToyValues> v{};
};
using ToyPtr = std::shared_ptr<const Toy>;

bool equal(const Toy& a, const Toy& b);
// Two pointers hold the same toy (both null counts as the same).
bool sameToy(const ToyPtr& a, const ToyPtr& b);

// One of a toy's numbers: its key in a file and its range. An entry without a key is not used by
// that kind of toy.
struct ToyValueInfo {
    std::string key;
    int lo = 0, hi = 0, def = 0;
    bool used() const { return !key.empty(); }
};
const ToyValueInfo& toyValueInfo(ToyKind kind, int index);

// A toy of a kind at its defaults, which play something as they are.
Toy newToy(ToyKind kind, uint32_t seed, uint8_t base = 60);
// Every number brought inside its range, those the kind does not use set to 0.
Toy tidyToy(const Toy& toy);
Toy withToyValue(const Toy& toy, int index, int value);
// The toy with its next seed: a fixed walk from the seed it has, never the clock.
Toy rerolled(const Toy& toy);
// Whether a re-roll can change anything: not for a ring or buoys whose scatter is 0.
bool rollMatters(const Toy& toy);

// How many things the toy has: rings, buoys, or walls.
int toyThings(const Toy& toy);

// ---- a pass ----

struct ToyHit {
    int32_t tick = 0;           // from the pass's start
    uint8_t thing = 0;          // which ring, buoy, or wall
    uint8_t velocity = 100;     // 1..127
    bool ghost = false;         // a ring's hit where its spread has none
};

// The roll of the pass that begins at a tape tick.
uint32_t passRoll(const Toy& toy, int64_t tapeTick);
// What a pass of `ticks` hits, in order of time, then of thing. A thing is never hit twice at once.
void toyPass(const Toy& toy, int32_t ticks, uint32_t roll, std::vector<ToyHit>& out);

// ---- what the pictures need of the same sums ----

// A ring's own hit on a step, before scatter.
bool ringHit(const Toy& toy, int ring, int step);
// One buoy's swing, and the first tick of the pass at which it is at the top.
int32_t buoyPeriod(const Toy& toy, int buoy);
int32_t buoyPhase(const Toy& toy, uint32_t roll, int buoy);
// The swell under a buoy at a tick of the pass, -32767..32767.
int32_t buoySwell(int32_t tick, int buoy);

// Where every pebble is through a pass: one point a step of kPoolStep ticks, in parts of
// kPoolRadius from the pool's middle, x to the right and y down.
constexpr int32_t kPoolStep = 15;
constexpr int32_t kPoolRadius = 1 << 14;
struct PebbleTrace {
    int pebbles = 0;
    std::vector<int16_t> xy;    // step by step, pebble by pebble: x, y
    struct Wave {
        int32_t tick = 0;       // a wave washed in and threw this pebble
        uint8_t pebble = 0;
    };
    std::vector<Wave> waves;
    int steps() const { return pebbles > 0 ? int(xy.size()) / (2 * pebbles) : 0; }
};
void pebbleTrace(const Toy& toy, int32_t ticks, uint32_t roll, PebbleTrace& out);
// How far the walls have turned at a tick of the pass, in 65536ths of a turn, clockwise. Wall k's
// middle is k / walls of a turn on from there.
uint16_t poolTurn(const Toy& toy, int32_t tick);

// sin of a turn's 65536ths, times 32767, by table.
int32_t sin15(uint32_t phase);
inline int32_t cos15(uint32_t phase) { return sin15(phase + 16384u); }

}  // namespace nr
