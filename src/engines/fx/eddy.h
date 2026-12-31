// SPDX-License-Identifier: GPL-3.0-or-later
// nami.eddy ("Eddy"): a granular delay. What went past a moment ago comes back in grains: short
// windowed pieces read from a delay line, whole and in order for a clean echo, or moved in pitch,
// turned round, scattered, and left out.
//
// Signal path (stereo throughout):
//   input + feedback -> soft clip -> the line (2.7 s)
//   the line -> up to kGrains grains -> tone (a low-pass) -> a 25 Hz high-pass -> wet
//   wet -> feedback, and equal-power mix with the dry input
//
//  - A grain chooses everything when it is born: how far back it reads, its pitch, its way, its
//    side. So nothing in flight ever jumps: a new time, tempo, or pitch is heard from the next
//    grain on, and the windows hide the change. Between control ticks a window is a straight line.
//  - Time: a grain born now plays what was recorded one delay ago and on from there. Reversed, it
//    plays the same stretch from its far end, so chopped repeats stay in time either way. One
//    that would have to read what is not recorded yet (long, and fast or reversed) reads further
//    back: with sync on by whole delays, so it stays on the grid.
//  - Sync sets the delay, and clock the grains, to note lengths as the tape runs (its speed
//    counts too). While the tape plays, the clock's grains start on the tape's own grid.
//  - Density is how many grains sound at once, as Silt's; the clock takes its place. The level is
//    worked out from it, from the window, and from how far neighbouring grains are copies in step,
//    so an even stream of plain grains gives back exactly what went in, whatever the size.
//  - Random choices are a hash of the grain's number: on the clock its line on the tape, otherwise
//    counted from where the tape last started. Two renders of a tape are the same.
//  - Freeze: the line is written with what it held a moment ago instead of with the sound, a loop
//    of whole delays at least half a second long, joined over 5 ms. The grains know nothing of it
//    and go on over the held loop for as long as it is on, sample for sample the same, so it
//    neither fades nor builds up. The dry sound plays on over it and is not recorded.
//
// Bounds: what is written is held within +-2 by a gentle saturator, and so is the wet signal.
// Mix at zero passes the input bit for bit.
//
// Timing: as the other effects here: control work on a fixed 16-frame grid counted from reset(),
// everything between worked out from the period's start, so the output does not depend on how the
// stream is cut into process() calls. A grain is born on that grid, but as old as it would be had
// it been born on its exact moment.
//
// Sleep: once the input has been digital silence and the whole line is below -140 dB, the effect
// passes the silence through until a sample that is not zero arrives. A frozen loop with
// something in it keeps it awake.
#pragma once

#include <cstdint>
#include <vector>

#include "engines/fx/fx_util.h"
#include "engines/module.h"

namespace nr {

class Eddy final : public Effect {
public:
    enum Param : int {
        // page 0, ECHO
        kTime = 0,       // blue: 30 ms .. 2 s, while sync is free
        kFeedback = 1,   // green: 0 .. 100 %
        kSize = 2,       // white: a grain's length, 20 .. 500 ms
        kMix = 3,        // orange: dry to wet, equal power
        kSync = 4,       // R2 blue: free, or the delay as a note length
        kTone = 5,       // R2 green: a low-pass in the loop, 300 Hz .. 20 kHz
        kDensity = 6,    // R2 white: grains at once, 0.5 .. 8 (while clock is free)
        kFreeze = 7,     // R2 orange: off / on
        // page 1, GRAINS
        kInterval = 8,   // blue: off, or what some grains are moved by
        kShare = 9,      // green: how many of them
        kReverse = 10,   // white: how many play backwards
        kSpread = 11,    // orange: each grain's side
        kClock = 12,     // R2 blue: free, or a grain on every note length
        kScatter = 13,   // R2 green: how much further back grains may reach, and how uneven they come
        kShape = 14,     // R2 white: the window, chopped .. smooth
        kGaps = 15       // R2 orange: the share of grains left out
    };
    static constexpr int kSyncs = 9;
    static constexpr int kClocks = 9;
    static constexpr int kIntervals = 8;
    static constexpr int kGrains = 12;
    static constexpr int kLiveGrainCount = 6;

    // What publish() puts in LiveState. The scope is the recent output (one mono sample every
    // second frame, oldest first).
    //  v[0]  the delay in use, on the time control's scale, 0..1
    //  v[1]  how many grains sound now, out of kGrains
    //  v[2]  1 while frozen, moving in the 5 ms between
    //  v[3]  the level of the wet sound, on a 60 dB scale
    //  v[4 + 2k]  grain k of six: how far back it reads, 0..1 of 2.7 s; negative when it plays
    //             backwards; 0 with no grain
    //  v[5 + 2k]  ... (class + 0.99 * its level) / 3, class 0 at its own pitch, 1 moved up, 2 down
    enum Live : int { kLiveTime = 0, kLiveCount = 1, kLiveFrozen = 2, kLiveWet = 3, kLiveGrains = 4 };

    Eddy();
    static const ModuleInfo& moduleInfo();

    const ModuleInfo& info() const override;
    void prepare(double sampleRate) override;
    void reset() override;
    void setParam(int index, float value) override;
    void process(float* left, float* right, int frames, const HostClock& clock) override;
    void publish(LiveState& out) const override;

    // For tests and drawing.
    static double syncBeats(int step);    // the delay's length in quarter notes; 0 for free
    static double clockBeats(int step);
    float delayFrames() const { return delay_; }   // what the next grain would read back by
    int grainsSounding() const;
    bool asleep() const { return sleeping_; }

private:
    struct Grain {
        bool on = false, last = false;
        int8_t moved = 0;                // -1 down, 0, 1 up: for the scene
        uint32_t at = 0;                 // the line's index it reads at the period's first frame ...
        float frac = 0.f;                // ... and the fraction past it
        float inc = 1.f;                 // line samples per frame, negative for reversed
        float age = 0.f, len = 1.f;      // frames
        float invLen = 1.f;
        float gl = 1.f, gr = 1.f;
        float w0 = 0.f, w1 = 0.f;        // the window at the period's ends
    };

    void controlTick(const HostClock& clock, int offset, bool snap);
    void readTiming(const HostClock& clock, bool snap);
    void bearGrains(const HostClock& clock, int offset);
    void spawn(uint32_t key, float age);
    float window(float x) const;
    float level() const;
    void run(float* left, float* right, int n, int first, float& peak);
    template <bool kFull>
    void chunk(float* left, float* right, int n, int first, float& peak);
    template <bool kFull>
    void play(const Grain& g, int first, int n, float* outL, float* outR) const;

    fx::Controls ctl_;
    float sampleRate_ = (float)kSampleRate;
    int untilTick_ = 0;
    int quietRun_ = 0, quietNeed_ = 0;
    bool sleeping_ = true, through_ = false;
    float paramCoef_ = 1.f;

    // The line: left and right side by side.
    std::vector<float> buf_;
    uint32_t mask_ = 0, w_ = 0;          // frames
    bool frozen_ = false;
    float hold_ = 0.f;                   // 0 recording .. 1 held
    uint32_t loop_ = 1;                  // the held loop's length, frames

    // Grains.
    Grain grains_[kGrains];
    float delay_ = 1.f;                  // frames; a whole number
    float len_ = 1.f, period_ = 1.f;     // frames
    bool synced_ = false;
    double untilGrain_ = 0.0;            // frames to the next one, off the tape's grid
    uint32_t count_ = 0, seed_ = 0;
    bool playing_ = false, bornLast_ = false;
    float edge_ = 0.5f;                  // the window's rise and fall, as a share of the grain
    float scatter_ = 0.f;                // frames
    float sizeFor_ = -1.f, timeFor_ = -1.f, densityFor_ = -1.f, scatterFor_ = -1.f, toneFor_ = -1.f;
    float timeFrames_ = 1.f, density_ = 1.f;

    fx::OnePoleDf2 low_, high_;
    fx::Ramp fb_, dry_, wet_;
    float lastMix_ = -1.f, mixDry_ = 1.f, mixWet_ = 0.f;

    // Meters.
    float wetAcc_ = 0.f, wetPow_ = 0.f, powCoef_ = 0.f;
    uint32_t frames_ = 0;
    fx::ScopeRing scope_;
    float peak_ = 0.f;
};

}  // namespace nr
