// SPDX-License-Identifier: GPL-3.0-or-later
// nami.beacon ("Beacon"): four-operator FM.
//
// Four sine operators per voice. Each one's phase can be pushed along by the operators above
// it (phase modulation, which is what is usually called FM): how far is the modulation index,
// in radians. Which operator moves which is the algorithm; this engine offers eight curated
// ones, each a whole recipe (the routing, the operators' fixed ratios, what the free ratio
// moves, what "blend" brings in) rather than a bare wiring diagram, so the controls mean
// something musical on every one of them:
//
//   pair    2 -> 1, and an octave-up copy 4 -> 3 that blend brings in
//   twin    two 2 -> 1 pairs, detuned against each other by detune (a chorus)
//   stack   4 -> 3 -> 2 -> 1, one long chain: brass and hard basses; blend lets op 2 be heard
//   bass    4 -> 2 -> 1 with op 2 fixed at 1:1, and a sine an octave down that blend brings in
//   keys    an electric piano: a 1:1 body, and a tine 4 -> 3 at the free ratio that fades
//           three times as fast; blend is the tine's level
//   bell    2 -> 1 at the free ratio, and a hum an octave down 4 -> 3; the main pair's
//           brightness fades three times as fast
//   glass   one modulator into three carriers (1, 2, 3): glassy pads; blend is the upper two
//   organ   four carriers (1, 2, 0.5, and the free ratio) as drawbars; depth lets op 4 growl
//           into op 1, and blend is the upper two
//
// The index is depth, plus strike times a modulation envelope (attack: swell, decay: fade),
// times velocity (touch), times a key scale that lowers it up the keyboard (taper). An
// anti-alias limit keeps each operator's sidebands under about 16 kHz, so high notes thin out
// instead of folding back. Feedback feeds one modulator's output back into its own phase
// (the average of its last two samples, which keeps it stable): from a sine to a saw, and on
// to noise at the top.
#pragma once

#include <cstdint>

#include "dsp/adsr.h"
#include "engines/poly_synth.h"

namespace nr {

class Beacon final : public PolySynth {
public:
    // Parameter indices. Page 0 (ENGINE), main row then R2 row; page 1 is kAmpPage; page 2
    // (TONE) has a main row only.
    enum Param : int {
        kRatio = 0,       // blue: the free ratio, from a curated list (0.5 .. 14)
        kDepth = 1,       // green: the resting modulation index
        kStrike = 2,      // white: how much brighter each note starts
        kFade = 3,        // orange: how long the strike takes to fade (20 ms .. 10 s)
        kAlgorithm = 4,   // R2 blue: one of the eight algorithms above
        kFeedback = 5,    // R2 green
        kDetune = 6,      // R2 white: the operators spread by a few cents
        kBlend = 7,       // R2 orange: the algorithm's second voice
        kTouch = 16,      // page 2 blue: velocity to brightness
        kTaper = 17,      // page 2 green: key scaling: less index up the keyboard
        kSwell = 18,      // page 2 white: the modulation envelope's attack (1 ms .. 4 s)
        kFine = 19        // page 2 orange: the free ratio moved up to 50 cents either way
    };

    static constexpr int kAlgorithms = 8;
    static constexpr int kRatios = 16;
    static const char* const kAlgorithmLabels[kAlgorithms];
    static const float kRatioValues[kRatios];

    // What publish() puts in LiveState::v (besides voices, lastNote, and level).
    //  scope[0..127]   one cycle at the newest voice's pitch, phase-locked so a steady note
    //                  holds still, times its amp envelope; flat when nothing sounds.
    //  v[kLiveBright]  the newest voice's index now, all operators together, as a share of a
    //                  very bright 12 radians (0..1). At rest: what depth alone gives.
    //  v[kLiveEnv]     its modulation envelope, 0..1 (0 at rest)
    //  v[kLiveVelocity] its velocity, 0..1 (0 at rest)
    //  v[kLiveNotes]   how many notes have started, counting round at 4096: a scene can
    //                  flash on each new one
    //  v[kLiveOp0 + i] operator i: as a modulator, its index as a share of 6 radians; as a
    //                  carrier, its share of the output; 0..1, times the amp envelope
    //  v[kLiveKeyScale] the key scale the newest note got (1 at and below C3)
    //  v[kLiveRatio]   the free ratio in use, fine included
    enum Live : int {
        kLiveBright = 0,
        kLiveEnv = 1,
        kLiveVelocity = 2,
        kLiveNotes = 3,
        kLiveOp0 = 4,
        kLiveKeyScale = 8,
        kLiveRatio = 9
    };

    // How one algorithm is wired and voiced (see the top of the file). Operators are 0..3
    // (op 1..4); an operator only modulates those below it.
    struct Algorithm {
        float base[4];        // fixed ratio of each operator...
        uint8_t free;         // ...times the free ratio for operators whose bit is set
        float route[4][4];    // route[i][j]: how hard operator j moves operator i (j > i)
        float weight[4];      // each modulator's share of the index
        float out[4];         // each operator's level in the output, at blend 0...
        float outBlend[4];    // ...and what blend adds to it at 1
        float detune[4];      // each operator's share of the detune, in cents (+-)
        uint8_t fast;         // operators whose index follows the envelope three times as fast
        uint8_t feedback;     // operators with feedback (bits 1 and 3 only)
        float trim;           // output level
    };
    static const Algorithm& algorithm(int index);

    Beacon();
    static const ModuleInfo& moduleInfo();

    void noteOn(int note, float velocity) override;
    void publish(LiveState& out) const override;

protected:
    void onPrepare() override;
    void onReset() override;
    void onControl(const HostClock& clock) override;
    void voiceStart(int v, const VoicePitch& pitch, bool fromSilence) override;
    void voiceRelease(int v) override;
    void voiceControl(int v, const VoicePitch& pitch) override;
    void voiceRender(int v, float* out, int n) override;

private:
    static constexpr int kScopeRing = 4096;

    struct Voice {
        float phase[4] = {0.f, 0.f, 0.f, 0.f};
        float inc[4] = {0.f, 0.f, 0.f, 0.f};      // cycles per sample, now
        float incStep[4] = {0.f, 0.f, 0.f, 0.f};  // and its per-sample ramp
        float index[4] = {0.f, 0.f, 0.f, 0.f};    // each modulator's index, in turns, now
        float indexStep[4] = {0.f, 0.f, 0.f, 0.f};
        float level[4] = {0.f, 0.f, 0.f, 0.f};    // each operator's level in the output
        float fb0[2] = {0.f, 0.f};                // the last two outputs of each operator,
        float fb1[2] = {0.f, 0.f};                // for feedback (only ops 2 and 4 have it;
        float fb2[2] = {0.f, 0.f};                // the others' are kept for symmetry)
        float fb3[2] = {0.f, 0.f};
        Adsr modEnv;                              // stepped once per control period
        float envLevel = 0.f;
        float velocity = 0.8f;
        float velScale = 1.f;
        float keyScale = 1.f;
        float bright = 0.f;                       // for the scene
        float lockPhase = 0.f;                    // half the note's frequency, for the scope
        float lockInc = 0.f;
        bool fresh = false;
    };

    void setVoice(Voice& vc, const VoicePitch& pitch, bool ramp);

    Voice voices_[kSynthVoices];

    // Shared, from the controls, once per control period.
    int algo_ = 0;
    float ratio_ = 1.f;                 // the free ratio, fine included
    float detuneRatio_[4] = {1.f, 1.f, 1.f, 1.f};
    float depthRad_ = 0.f, strikeRad_ = 0.f;
    float fb1_ = 0.f, fb3_ = 0.f;       // feedback, in turns per unit of the summed last two outputs
    float level_[4] = {1.f, 0.f, 0.f, 0.f};
    float touch_ = 0.f, taper_ = 0.f, modBoost_ = 1.f;
    float vibratoPhase_ = 0.f, vibratoRatio_ = 1.f;
    AdsrShape modShape_;
    float fadeValue_ = -1.f, swellValue_ = -1.f;
    float pendingVelocity_ = 0.8f;
    uint32_t notes_ = 0;

    float scope_[kScopeRing];
    uint32_t scopePos_ = 0;
    int scopeVoice_ = -1;
};

}  // namespace nr
