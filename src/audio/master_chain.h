// SPDX-License-Identifier: GPL-3.0-or-later
// The mixer after the tracks (DESIGN.md section 5): the two send buses, and the master's EQ
// and compressor. The renderer owns one of each and calls them once per engine block.
//
//   tracks --(post-fader sends)--> bus A: effect --> return level --.
//          --(post-fader sends)--> bus B: effect --> return level --+--> sum --> master effect
//   --> EQ (low shelf, bell, high shelf) --> compressor --> tape hiss --> click --> limiter --> level
//
// Everything here does nothing, and costs next to nothing, while it cannot be heard: a bus with
// no input and a silent tail is not run at all, a flat EQ and a compressor that is off leave
// the audio alone bit for bit. So a tape whose sends are at zero and whose master is at its
// defaults sounds exactly as it did before these stages existed.
//
// Also here: what the Master's 0..1 values mean, shared with the MIX room.
#pragma once

#include "core/types.h"
#include "dsp/bus_comp.h"
#include "dsp/bus_eq.h"
#include "engines/module.h"
#include "engines/registry.h"
#include "model/project.h"

namespace nr {

// ---- the send buses' effects ----

// An effect for a send bus at its defaults, with its "mix" fully wet: on a bus the return
// level does the mix's work, and dry signal coming back would only thicken the track.
ModuleState sendBusModule(const ModuleInfo& info);
// Turns a module's "mix" fully wet, if it has one.
void makeFullyWet(ModuleState& state, const ModuleInfo& info);
// A new tape's buses: send A a reverb (nami.grotto) and send B an echo (nami.cove), fully
// wet. Every track's sends start at zero, so nothing is heard from them until one is turned up.
// A module the registry lacks leaves its bus empty.
void setNewTapeSends(Master& master, const ModuleRegistry& registry);
constexpr const char* kDefaultSendA = "nami.grotto";
constexpr const char* kDefaultSendB = "nami.cove";

// ---- the scales of Master's values ----
constexpr float kEqRangeDb = 12.f;
float eqGainDb(float v);            // -12 .. +12 dB, linear; 0.5 is 0 dB
float eqMidHz(float v);             // 100 Hz .. 10 kHz, exponential; 0.5 is 1 kHz
float compThresholdDb(float v);     // -48 .. 0 dB, linear; the default 0.75 is -12 dB
float compRatio(float v);           // 1:1 .. 20:1, exponential; 0 is 1:1, which is off
float compAttackMs(float v);        // 1 .. 100 ms, exponential; 0.5 is 10 ms
float compReleaseMs(float v);       // 20 .. 2000 ms, exponential; 0.5 is 200 ms
float compMakeupDb(float v);        // 0 .. +24 dB, linear
float sendReturnToGain(float v);    // as a strip's level: 0.75 is unity, 1 about +5 dB

// A gain that moves to a new value in a straight line over kRampBlocks blocks.
struct BlockRamp {
    static constexpr int kRampBlocks = 8;
    float cur = 0.f, target = 0.f, step = 0.f;
    int left = 0;
    void jump(float v);
    void aim(float v);
    float advance(float& from);   // moves one block on; returns the end value, `from` the start
};

// One send bus. The renderer sums the tracks' sends into a pair of buffers and hands them over
// once a block, with the bus's effect.
//
// Sleep: a bus that has had no input, and whose effect has put out nothing above -140 dB, for
// kIdleBlocks blocks in a row stops running its effect until input arrives again. The wait is
// longer than any gap inside an effect's tail (an echo's longest delay is under 3 s), so
// nothing that would still be heard is cut. A bus starts asleep, so an unused one never runs.
class SendBus {
public:
    static constexpr int kIdleBlocks = 2250;   // 3 s
    static constexpr float kQuiet = 1e-7f;     // -140 dB

    void reset();                              // asleep, nothing held (the effect was replaced or reset)
    void setReturn(float gain, bool jump);
    // `left`/`right`: the bus input for this block, kBlock frames; used as scratch. `fed`: some
    // track added to it this block. fx == nullptr (empty, missing, or switched off): the bus
    // returns nothing. The return is added into mixL/mixR.
    void run(Effect* fx, float* left, float* right, bool fed, const HostClock& clock, float* mixL, float* mixR);

    bool idle() const { return idle_; }
    float peak(int ch) const { return peak_[ch & 1]; }   // after the return level; falls back slowly

private:
    bool idle_ = true;
    int quiet_ = 0;
    BlockRamp gain_;
    float peak_[2] = {0.f, 0.f};
};

// The master's EQ and compressor, set from a Master.
class MasterChain {
public:
    MasterChain();
    void reset();                              // nothing held; settings stay
    void configure(const Master& m, bool jump);
    void process(float* left, float* right);   // one kBlock block, in place

    bool eqActive() const { return eq_.active(); }
    bool compActive() const { return comp_.active(); }
    float compReductionDb() const { return comp_.reductionDb(); }

private:
    BusEq eq_;
    BusComp comp_;
};

}  // namespace nr
