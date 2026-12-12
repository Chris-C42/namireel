// SPDX-License-Identifier: GPL-3.0-or-later
// Filters: one-pole low/high-pass, DC blocker, a zero-delay-feedback state-variable filter,
// a four-pole ladder low-pass, and RBJ biquads for equalisers.
//
// The one-pole, state-variable, and ladder filters are trapezoidal (TPT, zero-delay-feedback)
// designs, built on the integrator y = v + s, s' = y + v with gain g = tan(pi fc / fs).
// Their responses are the analog prototypes with the frequency axis warped by the bilinear
// transform, which is what the tests check them against.
//
// Setters cost a few divisions. Call them once per block, or every 16 samples for a swept
// cutoff, never per sample.
#pragma once

#include "core/types.h"
#include "dsp/fastmath.h"

namespace nr {

// Six dB per octave low-pass or high-pass. Use one object for one output: both calls
// advance the same state.
class OnePole {
public:
    void reset() { s_ = 0.f; }
    void setCutoff(float hz, float sampleRate) {
        const float g = prewarp(hz, sampleRate);
        G_ = g / (1.f + g);
    }
    float lowpass(float x) {
        const float v = (x - s_) * G_;
        const float y = v + s_;
        s_ = y + v;
        return y;
    }
    float highpass(float x) { return x - lowpass(x); }

private:
    float s_ = 0.f, G_ = 1.f;
};

// Removes DC and nothing much else: y[n] = x[n] - x[n-1] + R y[n-1].
class DcBlocker {
public:
    void reset() { x1_ = y1_ = 0.f; }
    void setCutoff(float hz, float sampleRate) { r_ = clamp(1.f - kTwoPi * hz / sampleRate, 0.9f, 0.99999f); }
    float process(float x) {
        const float y = x - x1_ + r_ * y1_;
        x1_ = x;
        y1_ = y;
        return y;
    }

private:
    float x1_ = 0.f, y1_ = 0.f, r_ = 0.9974f;  // about 20 Hz at 48 kHz
};

// Twelve dB per octave state-variable filter with low-pass, band-pass, and high-pass
// outputs from one pass. The feedback is solved within the sample, so it stays stable and
// in tune at any cutoff and any Q, right up to the edge of self-oscillation.
//
// The band-pass output peaks at Q (not 1); multiply by 1 / Q for a unity-peak band-pass.
class Svf {
public:
    struct Out {
        float lp, bp, hp;
    };

    void reset() { s1_ = s2_ = 0.f; }

    // q is the usual quality factor: 0.5 is critically damped, 0.707 is maximally flat.
    // It is held to [0.25, 1000]; at the top the filter rings for seconds but never grows.
    void set(float cutoffHz, float q, float sampleRate) {
        g_ = prewarp(cutoffHz, sampleRate);
        k_ = 1.f / clamp(q, 0.25f, 1000.f);
        d_ = 1.f / (1.f + g_ * (g_ + k_));
    }

    Out process(float x) {
        const float hp = (x - (k_ + g_) * s1_ - s2_) * d_;
        const float v1 = g_ * hp;
        const float bp = v1 + s1_;
        s1_ = bp + v1;
        const float v2 = g_ * bp;
        const float lp = v2 + s2_;
        s2_ = lp + v2;
        return {lp, bp, hp};
    }

private:
    float s1_ = 0.f, s2_ = 0.f;
    float g_ = 0.1f, k_ = 1.414f, d_ = 0.87f;
};

// Twenty-four dB per octave ladder low-pass: four one-pole stages in a feedback loop, with
// a soft clipper where the input meets the feedback.
//
// - Resonance 0..1 maps to loop gain 0..4; 1 is the edge of self-oscillation and values up
//   to 1.15 are accepted, where it sings on its own at a level the clipper sets.
// - Drive is the gain into the clipper. 1 is clean for signals around +-0.5.
// - Compensation makes up the passband level that resonance takes away (a plain ladder's
//   DC gain is 1 / (1 + k)): the input is scaled by 1 + amount * k. 0.5 by default.
//
// The clipper holds the first stage's input within +-1 and the stages are low-passes, so
// the output cannot run away whatever the settings. With the cutoff at or below a quarter
// of the sample rate every stage is a weighted average and |y| <= 1 exactly. Above that a
// stage can overshoot on content near Nyquist, more so if the cutoff then jumps down; the
// tests see 1.6 with fixed settings and more with the cutoff leaping at random, so as a
// last resort the output is held to +-2. Ordinary playing never gets there.
class Ladder {
public:
    void reset() { s1_ = s2_ = s3_ = s4_ = 0.f; }

    void setDrive(float drive) { drive_ = drive; }
    void setCompensation(float amount) { comp_ = clamp(amount, 0.f, 1.f); }

    // Sets the coefficients at once.
    void set(float cutoffHz, float resonance, float sampleRate) {
        target(cutoffHz, resonance, sampleRate);
        G_ = Gt_;
        a_ = at_;
        ramp_ = 0;
    }

    // Moves the cutoff to a new value along a straight coefficient ramp over the next
    // `samples` calls to process(). Resonance and drive take effect at once.
    void glideTo(float cutoffHz, float resonance, float sampleRate, int samples) {
        target(cutoffHz, resonance, sampleRate);
        if (samples <= 0) {
            G_ = Gt_;
            a_ = at_;
            ramp_ = 0;
            return;
        }
        const float inv = 1.f / (float)samples;
        dG_ = (Gt_ - G_) * inv;
        da_ = (at_ - a_) * inv;
        ramp_ = samples;
    }

    float process(float x) {
        if (ramp_ > 0) {
            G_ += dG_;
            a_ += da_;
            if (--ramp_ == 0) {
                G_ = Gt_;
                a_ = at_;
            }
        }
        // Each stage is y = G in + (1 - G) s, then s' = 2y - s. With K_i standing for what
        // stage i would put out if the first stage's input were zero, y_i = G^i u + K_i.
        //
        // It is written out so that as little as possible waits on the previous sample.
        // The path from one sample's states to the next is the longest chain of dependent
        // operations in a synth voice, and its length, not the amount of arithmetic, sets
        // the speed: so the feedback is summed straight from the states, and the parts of
        // the new states that do not need u are worked out while the clipper is busy.
        const float G = G_, a = a_;
        const float G2 = G * G, G3 = G2 * G, G4 = G2 * G2, h = 1.f - G;
        const float hk = h * (k_ * a);
        // k K4 / (1 + k G^4), then the loop solved for the first stage's input and clipped:
        // softClip() without its final clamp, which only tidies the last bit.
        const float fb = (hk * G3 * s1_ + hk * G2 * s2_) + (hk * G * s3_ + hk * s4_);
        float u = clamp(x * (in_ * a) - fb, -3.f, 3.f);
        const float u2 = u * u;
        u = u * (27.f + u2) / (27.f + 9.f * u2);

        const float K1 = h * s1_;
        const float K2 = G * K1 + h * s2_;
        const float K3 = G * K2 + h * s3_;
        const float K4 = G * K3 + h * s4_;
        s1_ = (G + G) * u + (K1 + (K1 - s1_));
        s2_ = (G2 + G2) * u + (K2 + (K2 - s2_));
        s3_ = (G3 + G3) * u + (K3 + (K3 - s3_));
        s4_ = (G4 + G4) * u + (K4 + (K4 - s4_));
        return clamp(G4 * u + K4, -kOutputLimit, kOutputLimit);
    }

    static constexpr float kOutputLimit = 2.f;

    // Loop gain (0..4.6) and input gain now in use; for tests and meters.
    float loopGain() const { return k_; }
    float inputGain() const { return in_; }

private:
    void target(float cutoffHz, float resonance, float sampleRate) {
        const float g = prewarp(cutoffHz, sampleRate);
        Gt_ = g / (1.f + g);
        k_ = 4.f * clamp(resonance, 0.f, 1.15f);
        const float G2 = Gt_ * Gt_;
        at_ = 1.f / (1.f + k_ * G2 * G2);
        in_ = drive_ * (1.f + comp_ * k_);
    }

    float s1_ = 0.f, s2_ = 0.f, s3_ = 0.f, s4_ = 0.f;
    float G_ = 0.1f, a_ = 1.f, Gt_ = 0.1f, at_ = 1.f, dG_ = 0.f, da_ = 0.f;
    float k_ = 0.f, in_ = 1.f, drive_ = 1.f, comp_ = 0.5f;
    int ramp_ = 0;
};

// Second-order equaliser sections from Robert Bristow-Johnson's Audio EQ Cookbook, run in
// transposed direct form II. Setters use libm; call them when a control moves.
class Biquad {
public:
    void reset() { z1_ = z2_ = 0.f; }
    void setIdentity();
    // A bell of `gainDb` at `hz`. q sets its width (0.7 is broad, 4 is narrow).
    void setPeaking(float hz, float q, float gainDb, float sampleRate);
    // Shelves: `gainDb` below (low) or above (high) `hz`. q = 0.707 gives the steepest
    // shelf with no overshoot.
    void setLowShelf(float hz, float q, float gainDb, float sampleRate);
    void setHighShelf(float hz, float q, float gainDb, float sampleRate);

    float process(float x) {
        const float y = b0_ * x + z1_;
        z1_ = b1_ * x - a1_ * y + z2_;
        z2_ = b2_ * x - a2_ * y;
        return y;
    }

    // Gain (linear) of the current coefficients at a frequency; for drawing EQ curves.
    // Not for the audio thread.
    float magnitude(float hz, float sampleRate) const;

private:
    void normalise(double b0, double b1, double b2, double a0, double a1, double a2);

    float b0_ = 1.f, b1_ = 0.f, b2_ = 0.f, a1_ = 0.f, a2_ = 0.f;
    float z1_ = 0.f, z2_ = 0.f;
};

}  // namespace nr
