// SPDX-License-Identifier: GPL-3.0-or-later
// A three-band equaliser for a stereo bus: a low shelf, a bell whose frequency moves, and a
// high shelf. Each band is a second-order section from Robert Bristow-Johnson's Audio EQ
// Cookbook, run in transposed direct form II, the two channels side by side.
//
// Settings glide. set() aims the three gains and the bell's frequency, and each call to
// process() moves them one step of a straight line that arrives after kGlideCalls calls,
// working the coefficients out again (with libm, so only while something moves). A stick
// sweeping a band then never clicks, and the result depends only on how many calls there were;
// the renderer always calls with one 64-frame block.
//
// What is flat costs nothing. A band at exactly 0 dB has coefficients that are an exact
// identity, so once what it holds has died away below kQuietState it is skipped, and when every
// band is skipped process() leaves the audio alone, bit for bit, until a gain moves.
#pragma once

namespace nr {

class BusEq {
public:
    static constexpr float kLowShelfHz = 100.f;
    static constexpr float kHighShelfHz = 8000.f;
    static constexpr float kShelfQ = 0.707f;   // the steepest shelf with no overshoot
    static constexpr float kBellQ = 0.9f;      // broad: about an octave and a half across
    static constexpr int kGlideCalls = 8;      // 10.7 ms in 64-frame blocks
    static constexpr float kQuietState = 1e-9f;

    void prepare(float sampleRate);   // also makes it flat
    void reset();   // nothing held; the settings go at once to where set() last aimed them

    // Gains in dB, the bell in Hz. With jump the new settings apply at once.
    void set(float lowDb, float midDb, float midHz, float highDb, bool jump);
    // In place; any frame count.
    void process(float* left, float* right, int frames);
    // False when process() would leave the audio untouched.
    bool active() const { return active_; }

    // The level change in dB that these settings make at `hz`. Uses libm: for drawing and
    // tests, not for the audio thread.
    static float responseDb(float lowDb, float midDb, float midHz, float highDb, float hz, float sampleRate);
    // The same at n frequencies, the coefficients worked out once.
    static void responseDb(float lowDb, float midDb, float midHz, float highDb, const float* hz, float* outDb, int n,
                           float sampleRate);

private:
    struct Coefs {
        float b0 = 1.f, b1 = 0.f, b2 = 0.f, a1 = 0.f, a2 = 0.f;
    };
    // cur_, target_, step_: low dB, mid dB, log2 of the bell's Hz, high dB.
    static Coefs band(int which, float db, float hz, float sampleRate);
    float gainOf(int which, const float* v) const { return v[which == 2 ? 3 : which]; }
    void design();

    float sampleRate_ = 48000.f;
    float cur_[4] = {0.f, 0.f, 9.96578428f, 0.f};
    float target_[4] = {0.f, 0.f, 9.96578428f, 0.f};
    float step_[4] = {0.f, 0.f, 0.f, 0.f};
    int left_ = 0;            // calls until cur_ reaches target_
    Coefs c_[3];              // low, mid, high
    float z_[3][2][2] = {};   // band, channel, state
    bool on_[3] = {false, false, false};
    bool active_ = false;
};

}  // namespace nr
