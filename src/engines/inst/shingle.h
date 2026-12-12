// SPDX-License-Identifier: GPL-3.0-or-later
// nami.shingle ("Shingle"): a drum synth. Sixteen synthesised pads on MIDI notes 36..51.
//
// Every pad is built from the same few parts, mixed by a recipe:
//  - a tone: one or two partials (sines, or band-limited squares for the cowbell) with a
//    falling pitch envelope, each with its own exponential decay;
//  - noise through a state-variable filter (low-, band-, or high-pass), with an optional
//    swell (shaker) or a run of quick bursts before the tail (clap, tambourine);
//  - metal: a shared bank of six square oscillators at inharmonic ratios, band-passed and
//    high-passed (hats, cymbal, tambourine); like the old machines, the pads share it;
//  - a click: a few milliseconds of high-passed noise;
//  - drive (a soft clipper) and, for the dusty kit, a low-pass on the way out.
// The `kit` selector swaps the recipes for one of four characters: clean, boxy, electro,
// dusty. The other controls act on whatever is sounding, at control rate.
//
// Each pad has one voice. Hitting a sounding pad hands the old sound to a tail that fades
// out over 3 ms while the new hit starts, so retriggers never click; the closed hat chokes
// the open hat the same way over 8 ms. Velocity sets level and brightness. Notes outside
// 36..51 are ignored, and so are note-offs: a drum plays out. The whole kit follows the
// tape's transposition (and pitch bend): slow the tape and the kit goes down.
//
// Timing is the same as PolySynth's: control-rate work runs on a fixed 16-frame grid
// counted from reset(), and everything else per sample, so the output depends only on which
// frame each event lands on.
#pragma once

#include <cstdint>

#include "dsp/osc.h"
#include "dsp/smooth.h"
#include "engines/inst/inst_dsp.h"
#include "engines/module.h"

namespace nr {

class Shingle final : public Instrument {
public:
    static constexpr int kPads = 16;
    static constexpr int kFirstNote = 36;  // pad 0; pad 15 is note 51
    static constexpr int kPeriod = 16;     // control period, frames

    // Parameter indices: one page ("kit"), main row then R2 row.
    enum Param : int {
        kTune = 0,    // blue: the whole kit's pitch, -12 .. +12 semitones
        kDecay = 1,   // green: every decay, 25% .. 400% of the recipe
        kTone = 2,    // white: dark .. bright (filters, clicks, metal)
        kPunch = 3,   // orange: pitch sweep depth, click, and drive
        kKit = 4,     // R2 blue: clean / boxy / electro / dusty
        kSnap = 5,    // R2 green: noise and click amount (snare wires, clap, hat hiss)
        kSpread = 6,  // R2 white: stereo placement of the pads, centre .. wide
        kVolume = 7   // R2 orange: -48 .. +6 dB
    };

    // The pads, in note order from 36. Bank one is 36..43, bank two 44..51.
    enum Pad : int {
        kKick = 0, kSnare, kClosedHat, kOpenHat, kClap, kLowTom, kHighTom, kRim,
        kKick2, kSnare2, kCowbell, kShaker, kConga, kClave, kTambourine, kCymbal
    };

    // What publish() puts in LiveState:
    //  v[0..15]     each pad's envelope now, 0..1, for pad lights: the loudest of its parts'
    //               envelopes times its velocity level (a full-velocity hit starts at 1),
    //               including a tail that is fading out. 0 when the pad is silent.
    //  scope[0..127] the recent output: the mono mix (L + R) / 2 taken every 8th frame, the
    //               last 128 such points (about 21 ms), oldest first, held within -1..1.
    //  level        the output's peak over the last render call, 0..1.
    //  voices       how many pads are sounding (not counting fading tails).
    //  lastNote     the last pad note played, 36..51.
    enum class Kit : uint8_t { Clean = 0, Boxy = 1, Electro = 2, Dusty = 3 };

    Shingle();
    static const ModuleInfo& moduleInfo();
    const ModuleInfo& info() const override;

    void prepare(double sampleRate) override;
    void reset() override;
    void setParam(int index, float value) override;
    void noteOn(int note, float velocity) override;
    void noteOff(int note) override {}
    void allNotesOff() override {}
    void setPitchBend(float semitones) override;
    void setMod(float amount) override;
    void setTranspose(float semitones) override;
    void render(float* left, float* right, int frames, const HostClock& clock) override;
    void publish(LiveState& out) const override;

    // One pad's sound, as the kit defines it before the controls act on it. Times are
    // seconds to -60 dB unless said otherwise; frequencies are Hz at tune 0.
    struct Recipe {
        // Tone: partial A falls from toneHz * sweep to toneHz with time constant sweepSec.
        float toneHz = 0.f, sweep = 1.f, sweepSec = 0.03f, toneDecay = 0.2f, toneLevel = 0.f;
        float ratioB = 0.f, levelB = 0.f, decayB = 0.1f;  // partial B, a ratio of A
        bool square = false;                              // squares instead of sines
        float toneBpHz = 0.f, toneBpQ = 1.f;              // band-pass on the tone (0 = none)
        // Noise.
        float noiseLevel = 0.f;
        int noiseMode = 1;                                // 0 low-pass, 1 band-pass, 2 high-pass
        float noiseHz = 3000.f, noiseQ = 0.7f, noiseAttack = 0.f, noiseDecay = 0.1f;
        int bursts = 0;                                   // quick bursts before the tail
        float burstGap = 0.01f;
        // Metal.
        float metalLevel = 0.f, metalHz = 8000.f, metalQ = 1.f, metalHp = 5000.f, metalDecay = 0.1f;
        // Click.
        float clickLevel = 0.f, clickHz = 3000.f;
        // Output.
        float drive = 0.f, outLpHz = 0.f, level = 1.f, pan = 0.f;
    };
    static Recipe recipe(Kit kit, int pad);

private:
    struct Voice {
        bool on = false;
        Recipe r;
        float vel = 0.8f, velGain = 0.f, light = 0.f, bright = 1.f;
        // Tone.
        float phA = 0.f, phB = 0.f, incA = 0.f, sweepEnv = 0.f, sweepCoef = 0.f, sweepDepth = 0.f;
        float envA = 0.f, kA = 0.f, envB = 0.f, kB = 0.f, gainA = 0.f, gainB = 0.f;
        inst::BandCoef toneBpC;
        inst::BandState toneBp;
        // Noise: band-pass, or two one-pole low- or high-passes.
        Noise noise;
        inst::BandCoef noiseBand;
        inst::BandState noiseBandF;
        inst::OnePoleCoef noisePole;
        inst::LowPass2 noiseLp;
        inst::HighPass2 noiseHp;
        float envN = 0.f, kN = 0.f, kBurst = 0.f, gainN = 0.f, attackStep = 0.f;
        int attackLeft = 0, burstsLeft = 0, burstTimer = 0, burstGap = 0;
        // Metal: band-pass, then high-pass.
        inst::BandCoef metalC;
        inst::BandState metalF;
        inst::OnePoleCoef metalHpC;
        inst::HighPass2 metalHpF;
        float envM = 0.f, kM = 0.f, gainM = 0.f;
        // Click (its own noise, so the two noise users never interleave differently).
        Noise clickNoise;
        inst::OnePoleCoef clickC;
        inst::HighPass2 clickF;
        float envC = 0.f, kC = 0.f, gainC = 0.f;
        int clickLeft = 0;  // samples until the click is over
        // Output.
        float driveIn = 1.f, driveOut = 1.f;
        float panL = 1.f, panR = 1.f;
        float fade = 1.f, fadeStep = 0.f;  // a tail fading out
    };

    void controlTick();
    void snapControls();
    void updateShared(bool snap);
    void startVoice(Voice& vc, int pad, float velocity);
    void setCoefficients(Voice& vc, int pad);
    void runVoice(Voice& vc, float* out, int n);
    void runMetal(int n);
    bool anyActive() const;
    float envelopeOf(const Voice& vc) const;

    float sampleRate_ = (float)kSampleRate;
    float target_[kParamsPerModule];
    float smooth_[kParamsPerModule];
    bool moving_ = false;
    float paramCoef_ = 1.f, bendCoef_ = 1.f;
    float bendTarget_ = 0.f, bend_ = 0.f, transposeTarget_ = 0.f, transpose_ = 0.f;
    float modTarget_ = 0.f, mod_ = 0.f;
    int untilTick_ = 0;

    Voice main_[kPads], tail_[kPads];
    uint32_t hits_[kPads];

    // Shared, from the controls.
    float pitchRatio_ = 1.f, decayScale_ = 1.f, toneScale_ = 1.f, punch_ = 0.5f, snap_ = 0.5f, spread_ = 0.f;
    Kit kit_ = Kit::Clean;
    float volumeValue_ = -1.f;
    LinearRamp volume_;
    inst::OnePoleCoef mixLp_;  // the kit's low-pass on the mix (a = 1: none)
    float lpL_ = 0.f, lpR_ = 0.f;
    bool dirty_ = true;  // shared values changed: voices need new coefficients

    // What runs until the next control tick. Decided at ticks and note-ons only (never when a
    // tail happens to end inside a render call), so the output cannot depend on call sizes.
    bool active_ = false;
    bool metalRun_ = false;

    // The metal bank.
    float metalPhase_[6] = {0.f, 0.f, 0.f, 0.f, 0.f, 0.f};
    float metal_[kPeriod];

    // Live state.
    uint32_t frame_ = 0;
    float scope_[128];
    uint32_t scopePos_ = 0;
    float peak_ = 0.f;
    uint8_t lastNote_ = kFirstNote;
};

}  // namespace nr
