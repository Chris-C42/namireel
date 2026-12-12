// SPDX-License-Identifier: GPL-3.0-or-later
// A compressor for a stereo bus. Feed-forward, the two channels linked.
//
// The stream is cut into steps of kStep frames, counted from reset(). At the end of each step
// the detector takes the louder channel's peak over it, turns that into decibels, and reads the
// gain reduction off a curve with a soft knee kKneeDb wide. The reduction is smoothed in
// decibels by a one-pole that rises with the attack time and falls with the release time (each
// the time to cover 63% of a change), and the gain, make-up added, moves in a straight line
// across the next step. So the detector runs once a step, the gain follows the level one step
// (0.33 ms) late, and the output depends only on where the steps fall, never on how the stream
// is cut into calls.
//
// Off costs nothing: with the ratio at 1:1, no make-up, and the reduction recovered,
// process() leaves the audio alone, bit for bit.
#pragma once

namespace nr {

class BusComp {
public:
    static constexpr int kStep = 16;               // frames per detector step (0.33 ms)
    static constexpr float kKneeDb = 6.f;
    static constexpr int kMakeupGlideSteps = 32;   // the make-up glides over 10.7 ms
    static constexpr float kSettledDb = 1e-5f;     // a reduction this small counts as none

    void prepare(float sampleRate);
    void reset();   // nothing held; the make-up at once where set() last aimed it

    // ratio >= 1 (1 is off); times in ms; make-up in dB. With jump the make-up applies at once.
    void set(float thresholdDb, float ratio, float attackMs, float releaseMs, float makeupDb, bool jump);
    // In place; any frame count.
    void process(float* left, float* right, int frames);
    // False when process() would leave the audio untouched.
    bool active() const;

    float reductionDb() const { return env_; }   // the gain reduction now, 0 or more
    float makeupDb() const { return makeup_; }

    // The curve: the reduction in dB for a level in dB, before smoothing.
    static float reductionFor(float levelDb, float thresholdDb, float ratio);

private:
    void endStep();

    float sampleRate_ = 48000.f;
    float threshold_ = -12.f, ratio_ = 1.f;
    float attack_ = 1.f, release_ = 1.f;   // per-step smoothing coefficients
    float attackMs_ = -1.f, releaseMs_ = -1.f;
    float makeup_ = 0.f, makeupTarget_ = 0.f, makeupStep_ = 0.f;
    int makeupLeft_ = 0;
    float env_ = 0.f;                      // smoothed reduction, dB
    int phase_ = 0;                        // frames of the current step done
    float stepPeak_ = 0.f;
    float from_ = 1.f, to_ = 1.f;          // the gain across the current step
};

}  // namespace nr
