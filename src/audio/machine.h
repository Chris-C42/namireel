// SPDX-License-Identifier: GPL-3.0-or-later
// Tape machines. A machine sets how a tape sounds; it never changes track count or length.
//
// Three stages (DESIGN.md section 5):
//   record    saturation and band limiting, baked into a take when it is printed or recorded
//   transport wow, flutter, drift, and dropouts, live, as small changes of the tape rate
//   playback  high-frequency loss per track and hiss at the master, live
//
// The first two machines are plain rows of numbers run through the generic stages below. The
// later ones are a row of numbers plus a character of their own (MachineKind), one machine per
// file in audio/machines/: extra steps around the generic record stage, and a live stage on
// the master (audio/machine_colour.h) for whatever the machine does to everything it plays.
#pragma once

#include <cstdint>

#include "audio/machines/disc.h"
#include "audio/machines/memo.h"
#include "audio/machines/twelve.h"
#include "audio/machines/worn.h"
#include "core/types.h"

namespace nr {

// Which machine's own code runs beside the generic stages. Plain: none.
enum class MachineKind : uint8_t { Plain = 0, Worn, Memo, Video, Twelve, Disc };

struct MachineSpec {
    const char* id;          // stored in project files, e.g. "nami.pocket"
    const char* name;        // shown to the user
    const char* blurb;       // one line for the machine picker

    // Record stage.
    float recDrive;          // 0 = off; otherwise the gain into the soft saturator (1 = gentle)
    float recLowCutHz;       // 0 = off
    float recHighCutHz;      // 0 = off
    float recComp;           // gentle compression, 0 = off .. 1
    int recBits;             // word length; 0 = off
    float recSampleRate;     // reduced sample rate in Hz; 0 = off

    // Transport. Depths are peak fractions of the tape rate: 0.003 is 0.3 %.
    float wowDepth;
    float wowRateHz;
    float flutterDepth;
    float flutterRateHz;
    float drift;             // very slow wander
    float dropouts;          // 0 = none .. 1 = frequent and deep (on what the tracks play from tape)

    // Playback.
    float playHighCutHz;     // per-track high-frequency loss; 0 = off
    float hissLevel;         // RMS level of the machine's own noise at the master, linear; 0 = off

    MachineKind kind = MachineKind::Plain;
    bool ownNoise = false;   // the machine's live stage makes its noise (hissLevel is its RMS), not TapeHiss

    // How strongly the machine's character is applied, 0..2 (wave 6): 1 is the machine as
    // designed. The numbers above already carry it (withCharacter); the machine's own stages
    // in audio/machines/ read it for their own depths.
    float character = 1.f;
    // Gains after the record stage and after the machine's live stage that keep the level near
    // the machine's own when the character is turned up past 100 % (withCharacter sets them;
    // 1 = none, and nothing is done).
    float recTrim = 1.f;
    float playTrim = 1.f;
};

int machineCount();
const MachineSpec& machineAt(int index);             // index is clamped; 0 is nami.clean
const MachineSpec* findMachine(const char* id);      // nullptr when unknown

// A machine with its character turned to `amount` (0..2; out of range is held to it). At 1 the
// spec comes back exactly as it is, so a tape at 100 % sounds bit for bit as before. Otherwise
// every depth scales with the amount (drive, compression, low cut, wow, flutter, drift,
// dropouts, hiss), and the band limits move: towards 0 they open up until at 0 they are gone,
// above 1 they close an octave further for each 100 %. Word length runs from 16 bits at 0 %
// (none at exactly 0) through the machine's own at 100 % to 4 bits fewer again at 200 %; a
// reduced sample rate moves as a band limit does. At 0 a machine is next to clean: what is
// left is its own stages' fixed parts (the disc's latency, the sampler's clip at full scale).
MachineSpec withCharacter(const MachineSpec& spec, float amount);

// Where a band limit of `hz` goes at a character amount, for the machines' own stages too:
// the same rule as withCharacter's. `open` is where it ends up at 0 (the top of the band, or
// the bottom for a low cut); 0 is returned at an amount of 0, meaning "no limit".
double bandAtCharacter(double hz, float amount, double open);

// Applied once, when audio is printed or recorded to a take. Offline use; any block size.
class TapeRecordStage {
public:
    TapeRecordStage();
    void configure(const MachineSpec& spec);   // also resets
    void reset();
    void process(float* left, float* right, int frames);
    bool active() const { return active_; }    // false: process() leaves the audio untouched
    // How many frames late process() hands the audio back: a machine whose record stage looks
    // ahead (the disc's codec) delays it. Whoever records skips that many frames at the start
    // and feeds that many more at the end.
    int latency() const { return kind_ == MachineKind::Disc ? machines::DiscRecord::latency() : 0; }

private:
    void processGeneric(float* left, float* right, int frames);

    bool active_ = false, generic_ = false;
    float trim_ = 1.f;   // MachineSpec::recTrim
    bool lowCut_ = false, highCut_ = false, comp_ = false;
    float drive_ = 0.f, invDrive_ = 1.f;
    float hpCoef_ = 0.f, hp_[2] = {0.f, 0.f};
    float compAmount_ = 0.f, env_ = 0.f, envAttack_ = 0.f, envRelease_ = 0.f;
    float quant_ = 0.f;
    float holdStep_ = 0.f, holdPhase_ = 1.f, held_[2] = {0.f, 0.f};
    float b0_ = 1.f, b1_ = 0.f, b2_ = 0.f, a1_ = 0.f, a2_ = 0.f;
    float z1_[2] = {0.f, 0.f}, z2_[2] = {0.f, 0.f};

    MachineKind kind_ = MachineKind::Plain;
    machines::WornRecord worn_;
    machines::MemoRecord memo_;
    machines::TwelveRecord twelve_;
    machines::DiscRecord disc_;
};

// The transport's unsteadiness. next() is called once per engine block while the tape runs and
// returns that block's rate deviation; the same seed always gives the same sequence.
class TapeWobble {
public:
    TapeWobble();
    // Also resets to seed 1. With `glide`, the deviation and the dropout gain move from where
    // the last machine left them to the new machine's over the next kGlideBlocks blocks, so a
    // change of machine on a running tape bends the pitch instead of jumping it.
    // With `glide` and the same machine as before at another character amount, only the depths
    // change: the phases and the random sequence carry on, and so they do through the one
    // reset() that comes next (the renderer resets after it configures).
    void configure(const MachineSpec& spec, bool glide = false);
    void reset(uint32_t seed);
    float next();                              // exactly 0 on a machine without wow, flutter, or drift
    float gain() const { return gainOut_; }    // dropout gain for the block just advanced; 1 = none
    bool active() const { return active_; }

    static constexpr int kGlideBlocks = 16;    // 21 ms

private:
    float step();

    bool active_ = false;
    uint32_t rng_ = 1;
    float wowDepth_ = 0.f, wowInc_ = 0.f, flutterDepth_ = 0.f, flutterInc_ = 0.f;
    float driftDepth_ = 0.f, dropouts_ = 0.f;
    float wowPhase_ = 0.f, flutterPhase_ = 0.f, flutterPhase2_ = 0.f;
    float wander_ = 0.f, wanderTarget_ = 0.f;
    int wanderLeft_ = 0;
    float drift_ = 0.f, driftTarget_ = 0.f;
    int driftLeft_ = 0;
    float dropGain_ = 1.f, dropTarget_ = 1.f;
    int dropLeft_ = 0;
    float lastDev_ = 0.f, gainOut_ = 1.f;
    float glideDev_ = 0.f, glideGain_ = 1.f;
    int glideLeft_ = 0;
    const char* machine_ = nullptr;   // the machine configured last (its id)
    bool keepPlace_ = false;          // the next reset() keeps the place (a change of character)
};

// High-frequency loss on what a track plays back from tape.
class TapePlaybackStage {
public:
    void configure(const MachineSpec& spec);   // also resets
    // For a change of machine on a running tape: keeps the filter's state and moves its
    // coefficient to the new machine's over the next kGlideBlocks calls of process().
    void retune(const MachineSpec& spec);
    void reset();
    void process(float* left, float* right, int frames);
    bool active() const { return coef_ > 0.f; }

private:
    float coef_ = 0.f;
    float state_[2] = {0.f, 0.f};
    float glideFrom_ = 0.f, glideTo_ = 0.f, glideTarget_ = 0.f;
    int glideLeft_ = 0;
};

// Tape hiss, added once at the master.
class TapeHiss {
public:
    void configure(const MachineSpec& spec);   // also resets to seed 1
    void reset(uint32_t seed);
    // Adds hiss to the block, fading its level linearly from gainFrom to gainTo (0..1).
    void process(float* left, float* right, int frames, float gainFrom, float gainTo);
    bool active() const { return level_ > 0.f; }

private:
    float level_ = 0.f;
    uint32_t rng_ = 1;
    float last_[2] = {0.f, 0.f};
};

}  // namespace nr
