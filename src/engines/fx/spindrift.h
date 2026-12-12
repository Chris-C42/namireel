// SPDX-License-Identifier: GPL-3.0-or-later
// nami.spindrift ("Spindrift"): pitch and shimmer. Two pitch-shifted voices a set interval from
// the sound, detuned apart to thicken it, and a diffuse tail whose sound is shifted again each
// time round, so it climbs (or falls) as it rings.
//
// Signal path (the shifters and the tail work on the mono sum; the dry sound stays stereo):
//   input -> voice A (interval + detune) and voice B (interval - detune), panned apart by spread
//         -> the tail: two allpasses, then a four-line feedback delay network, its output
//            shifted by voice A's interval and fed back in (rise), so it climbs
//   wet = the voices and the tail, balanced by shimmer; equal-power mix with the dry input
//
//  - The shifters are delay lines read by two taps half a window apart that move at the
//    pitch ratio's speed, each faded in and out with a sin^2 window as it wraps (the two
//    gains always sum to 1). The window is 21 ms. Where a voice's tap wraps (silent at that
//    moment), it is placed where what it reads best matches what the other tap is playing
//    (a search of +-4 ms by correlation over 1.3 ms), so a held note keeps its pitch and its
//    phase across the splice instead of drifting by up to half a cycle each time (which put
//    a held sine up to 40 cents off for an octave). The climbing shifter does the same, so
//    the shimmer's octaves are in tune. A shifted
//    voice is late: about 15 ms on average (half the window, and 4.7 ms of room for the
//    search). The dry path has no delay, and the app does not shift anything to make up for
//    the voices' lag: they sound a hair behind, like a double. Prints are taken before the
//    effects and are not affected.
//  - Interval: -24, -12, -7, -5, 0, +3, +4, +5, +7, +12, +19, or +24 semitones. Detune moves
//    voice A up and voice B down by up to 25 cents each (at 0 they are the same). Changes of
//    interval move the taps' speed, not their place, so they never click.
//  - Shimmer balances the voices (0) against the tail (1), at equal power.
//  - The tail: a feedback delay network of four lines (32 to 58 ms) mixed by a 4x4 Hadamard
//    matrix, each damped by a one-pole whose gain at DC gives the decay time exactly (0.3 to
//    20 s) and whose loss of highs follows tone (dark .. bright). A longer decay takes in
//    less (as Grotto does), so a long wash's level stays within a few dB of a short one's.
//  - Rise: the tail's output, shifted by voice A's interval, a 50 Hz high-pass, and a soft
//    clip, is fed back into it, scaled by how much the tail holds at the decay set, so the
//    loop's gain is at most 0.8 of unity whatever the decay. Each pass moves it another interval:
//    an octave up climbs into a bright wash, an octave down sinks into a rumble the high-pass
//    takes away. At unison (and within half a semitone of it) the loop would only reinforce
//    the tail's own modes, so it fades out there.
//  - Spread pans the two voices apart and widens the tail from mono to fully stereo.
//
// Bounds: every value written into the tail's lines is held to +-kTankLimit, the feedback
// goes through a soft clip, and the wet signal ends in a gentle saturator that holds it within
// +-2, so the output is bounded for any input and any settings. Mix at zero passes the input
// bit for bit.
//
// Timing: control-rate work runs on a fixed 16-frame grid counted from reset(), and the
// shifters' phases are worked out in closed form from each period's start, so the output does
// not depend on how the host cuts the stream into process() calls, and two fresh instances
// given the same input and calls produce identical output.
//
// Sleep: once the input has been digital silence and nothing in the lines has been above
// -140 dB for a line's length, the effect passes the silence through until a sample that is
// not zero arrives.
#pragma once

#include <cstdint>

#include "engines/fx/fx_util.h"
#include "engines/module.h"

namespace nr {

class Spindrift final : public Effect {
public:
    // Parameter indices: page 0, main row then R2 row.
    enum Param : int {
        kInterval = 0,  // blue: -24 .. +24 semitones, from a list of twelve
        kDetune = 1,    // green: voice A up and voice B down by up to 25 cents
        kShimmer = 2,   // white: the voices (0) .. the tail (1)
        kMix = 3,       // orange: dry to wet, equal power
        kDecay = 4,     // R2 blue: the tail, 0.3 .. 20 s
        kTone = 5,      // R2 green: the tail, dark .. bright
        kRise = 6,      // R2 white: how much of the tail is shifted and fed back in
        kSpread = 7     // R2 orange: the voices panned apart, the tail from mono to stereo
    };
    static constexpr int kIntervals = 12;
    static constexpr int kTankLines = 4;
    static constexpr float kTankLimit = 1.5f;

    // What publish() puts in LiveState:
    //  v[0]  the interval in use, (semitones + 24) / 48: 0.5 is unison, 0.75 an octave up
    //  v[1]  detune, the knob as smoothed, 0..1
    //  v[2]  shimmer, the knob as smoothed, 0..1
    //  v[3]  the tail's level now, RMS over about 50 ms on a 60 dB scale, 0..1
    //  v[4]  the voices' level now, the same way
    //  v[5]  decay, the knob as smoothed, 0..1
    //  v[6]  tone, the knob as smoothed, 0..1
    //  v[7]  rise as it acts: the knob as smoothed, times the fade at unison, 0..1
    //  v[8]  spread, the knob as smoothed, 0..1
    //  v[9]  voice A's tap phase, 0..1 (it turns at the rate the pitch moves the taps)
    //  v[10] the level of what is being fed back round the tail, on the 60 dB scale
    //  scope[128]  the recent output, one mono sample every second frame, oldest first
    //  level output peak of the last process() call, 0..1. voices and lastNote are 0.
    enum Live : int {
        kLiveInterval = 0,
        kLiveDetune = 1,
        kLiveShimmer = 2,
        kLiveTail = 3,
        kLiveVoices = 4,
        kLiveDecay = 5,
        kLiveTone = 6,
        kLiveRise = 7,
        kLiveSpread = 8,
        kLivePhase = 9,
        kLiveClimb = 10
    };

    Spindrift();
    static const ModuleInfo& moduleInfo();

    const ModuleInfo& info() const override;
    void prepare(double sampleRate) override;
    void reset() override;
    void setParam(int index, float value) override;
    void process(float* left, float* right, int frames, const HostClock& clock) override;
    void publish(LiveState& out) const override;

    // The interval of a list position, in semitones.
    static int semitonesOf(int step);
    // For tests: the decay time in seconds the decay control asks for now, and the shifters'
    // delay on average (half the window plus the shortest tap), in samples.
    float decaySeconds() const;
    static float voiceLatency();

private:
    // A pitch shifter's moving taps: the phase at the start of the control period and how far
    // it moves each frame; each tap's offset from where the phase puts it (set when it wraps)
    // and its phase on the last frame (to see the wrap; below 0 when there was none yet).
    struct Shifter {
        float phase = 0.f, inc = 0.f;
        float off[2] = {0.f, 0.f}, lastP[2] = {-1.f, -1.f};
    };

    void controlTick(bool snap);
    void run(float* left, float* right, int n, int first, float& peak);
    template <bool kFull>
    void chunk(float* left, float* right, int n, int first, float& peak);
    // Adds the shifter's output for the chunk (frames numbered `kf`) from `line` into out[];
    // with `align`, a tap that wraps is placed to match the other.
    template <bool kFull>
    void shift(const fx::Line& line, Shifter& sh, const float* kf, int n, float* out, bool align);
    // The offset (-kSearch .. kSearch samples) from `dNew` at which the line best matches what
    // is read at `dOther`, frame t of the chunk.
    float alignTap(const fx::Line& line, int t, float dOther, float dNew) const;
    void updateTank(bool force);

    fx::Controls ctl_;
    float sampleRate_ = (float)kSampleRate;
    float srScale_ = 1.f;
    int untilTick_ = 0;
    int quietRun_ = 0, quietNeed_ = 0, tankQuiet_ = 0, tankNeed_ = 0;
    bool sleeping_ = true, through_ = false, voicesOn_ = false, tankOn_ = false;
    float paramCoef_ = 1.f;

    // The shifters.
    float window_ = 1536.f, minDelay_ = 32.f;
    fx::Line in_;          // the mono input, for the voices
    fx::Line tailLine_;    // the tail's mono output, for the climbing shifter
    Shifter voice_[2], climb_;
    int lastInterval_ = -1;
    float lastDetune_ = -1.f;

    // The tail.
    fx::Line diff_[2];
    int diffDelay_[2] = {0, 0};
    fx::Line line_[kTankLines];
    int lineLen_[kTankLines] = {0, 0, 0, 0};
    float dampA_[kTankLines] = {}, dampB_[kTankLines] = {}, dampS_[kTankLines] = {};
    float lastDecay_ = -1.f, lastTone_ = -1.f, decayT_ = 1.f, tankIn_ = 1.f, tankOut_ = 1.f, climbNorm_ = 1.f;
    fx::OnePoleDf climbHp_;
    fx::Ramp tankInR_, tankOutR_, rise_;
    float riseNow_ = 0.f;

    // Gains.
    fx::Ramp voiceGain_, tailGain_, panA_, panB_, width_, dry_, wet_;
    float lastMix_ = -1.f, mixDry_ = 1.f, mixWet_ = 0.f;

    // Meters.
    float tailAcc_ = 0.f, voiceAcc_ = 0.f, climbAcc_ = 0.f, tailPow_ = 0.f, voicePow_ = 0.f, climbPow_ = 0.f, powCoef_ = 0.f;
    uint32_t frames_ = 0;
    fx::ScopeRing scope_;
    float peak_ = 0.f;
};

}  // namespace nr
