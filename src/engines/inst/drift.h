// SPDX-License-Identifier: GPL-3.0-or-later
// nami.drift ("Drift"): a sampler. One sample from the sample library across the keys.
//
// The sample's own pitch counts as middle C (MIDI 60); other keys read it faster or slower
// with four-point Hermite interpolation, at the sample's own rate. Stereo samples play in
// stereo. The played stretch is set by start and length; it can play once, loop forwards, or
// loop back and forth, and run in reverse.
//
// Nothing clicks. A voice reads the sample with up to two heads: when it has to jump (a loop
// wrapping, a retrigger on a sounding voice) the old head carries on and fades out while the
// new one fades in, over the loop crossfade or 2.5 ms. A one-shot fades out over the last
// 2 ms (or more, with `fade`) before the end of its stretch, and every head's edge gain
// passes through a 0.5 ms smoother, so moving start or length under a playing note cannot
// cut it off with a step.
//
// Stereo, and the frozen PolySynth. PolySynth's voiceRender() takes one channel, so Drift
// hands it the mid signal ((L + R) / 2), which PolySynth envelopes, pans, and mixes as usual,
// and adds the side signal ((L - R) / 2) itself after PolySynth::render(): to the left and
// subtracted from the right. To give the side exactly the envelope the mid gets, Drift keeps
// a mirror of each voice's amp envelope, velocity gain, and the volume ramp, stepped in step
// with PolySynth's own. For mono samples the side is zero and the mirror is not stepped at
// all. (So in one rare case the side's envelope is not exact: a voice still sounding a mono
// sample that is retriggered onto a stereo one starts its mirror from silence, and the side
// lags the mid through that note's attack and decay. Every other case matches PolySynth's
// envelope sample for sample; tests/engines/inst/test_drift.cpp checks it.)
//
// Samples. Drift copies the library's first 32 samples (shared_ptrs) in prepare(), which the
// host calls off the audio thread; the audio path never touches the library or a reference
// count. Slots past the end of the library are silent. A playing voice keeps the sample it
// started with when the `sample` control moves; the next note uses the new one. With no
// samples at all the engine is silent and safe. A sound that names its sample (wave 6) is
// handed it through setData() (DriftData below), so any sample in the library can play.
//
// The SAMPLE page (wave 6), every control at 0 leaving the sound exactly as before:
//  - loop from: a sustain loop. While looping, the stretch plays once from its start, then
//    loops from this far into it to its end, so the start is an attack heard once and a short
//    sample holds as a long note. (Playing in reverse, the loop is the same share from the
//    stretch's end.) 0 loops the whole stretch.
//  - let go: "loop" keeps looping through the amp's release, as before; "play out" leaves the
//    loop when the key is let go and plays on to the end of the stretch.
//  - rate and bits: lo-fi. The voice's output is held at a lower sample rate (sample and hold,
//    48 kHz down to 1 kHz) and cut to fewer bits, after the interpolation and before the tone.
#pragma once

#include <cstdint>
#include <memory>

#include "dsp/adsr.h"
#include "dsp/smooth.h"
#include "engines/inst/inst_dsp.h"
#include "engines/inst/sample_library.h"
#include "engines/poly_synth.h"

namespace nr {

// The sample a Drift sound names (ModuleState::sample), resolved off the audio thread: while the
// `sample` control stays on `slot`, the sound plays `sample` there instead of the library's
// sample at that slot. A sample the library does not have leaves `sample` null: the slot is
// silent (the name is kept, so the sound comes back when the file does).
struct DriftData : public ModuleData {
    DriftData();
    int slot = -1;
    const SampleData* sample = nullptr;
    std::shared_ptr<const SampleData> keep;   // holds it alive as long as this lives
};

class Drift final : public PolySynth {
public:
    static constexpr int kSlots = 32;

    // Parameter indices: page 0 (ENGINE), main row then R2 row. Page 1 is kAmpPage.
    enum Param : int {
        kSample = 0,   // blue: which of 32 slots (the library's samples in order); empty slots are silent
        kStart = 1,    // green: where playing starts, 0..100% of the sample
        kLength = 2,   // white: how much plays from the start, 0..100% of what is left (the loop length when looping)
        kTone = 3,     // orange: low-pass, 150 Hz .. 20 kHz
        kTune = 4,     // R2 blue: -24 .. +24 semitones in whole steps, centre none
        kLoop = 5,     // R2 green: off / forward / back & forth
        kReverse = 6,  // R2 white: off / on
        kFade = 7,     // R2 orange: loop crossfade and edge fades, up to half the stretch
        // Page 2 (SAMPLE, wave 6): page 1 is kAmpPage.
        kLoopFrom = 16,  // blue: where the loop begins, 0..100% of the stretch (0: its start)
        kLetGo = 17,     // green: loop / play out (what a let-go key does)
        kRate = 18,      // white: lo-fi rate, off (0) .. 1 kHz
        kBits = 19       // orange: off, 12, 10, 8, 6, 5, 4, 3, 2
    };

    // What publish() puts in LiveState (besides voices, lastNote, and level).
    //  scope[0..127] the selected slot's sample outline across its whole length: the peak
    //                |value| of each 128th of it, 0..1 (so never negative). All zeros when the
    //                slot is empty. It does not move with playing; the play head is v[2].
    //  v[kLiveStart] where the played stretch begins, 0..1 of the selected sample's length.
    //  v[kLiveEnd]   where it ends, 0..1 (always after v[0]). With looping on, v[0]..v[1] is
    //                the loop. With reverse on, playing runs from v[1] back to v[0].
    //  v[kLivePlay]  the newest sounding voice's play position, 0..1 of its sample's length; 0
    //                when nothing sounds.
    //  v[kLiveSlot]  the selected slot, 0..1 (slot / 31).
    //  v[4]          1 when the selected slot holds a sample, 0 when it is empty.
    enum Live : int { kLiveStart = 0, kLiveEnd = 1, kLivePlay = 2, kLiveSlot = 3, kLiveLoaded = 4 };

    enum class LoopMode : uint8_t { Off = 0, Forward = 1, BackForth = 2 };

    Drift();
    static const ModuleInfo& moduleInfo();

    void noteOn(int note, float velocity) override;
    void render(float* left, float* right, int frames, const HostClock& clock) override;
    void publish(LiveState& out) const override;
    void setData(const ModuleData* data) override;

protected:
    void onPrepare() override;
    void onReset() override;
    void onControl(const HostClock& clock) override;
    void voiceStart(int v, const VoicePitch& pitch, bool fromSilence) override;
    void voiceRelease(int v) override;
    void voiceControl(int v, const VoicePitch& pitch) override;
    void voiceRender(int v, float* out, int n) override;

private:
    struct Head {
        const SampleData* smp = nullptr;  // what this head reads (a fading head keeps its own)
        double pos = 0.0;     // in the sample's frames
        int dir = 1;          // +1 forwards, -1 backwards
        float xf = 1.f;       // crossfade gain
        float xfStep = 0.f;   // per output frame
        int xfLeft = 0;       // output frames until xf arrives
        float edge = 1.f;     // smoothed edge gain
        bool on = false;
        bool ended = false;   // a one-shot that has passed the end of its stretch
    };

    struct Voice {
        Head head[2];          // [0] the main head (its sample is the voice's), [1] one fading out
        double start = 0.0, end = 0.0;  // the played stretch, in frames
        double loopLo = 0.0, loopHi = 0.0;   // the loop inside it (wave 6): the whole stretch unless `loop from` is set
        bool released = false;              // let go, with the release control on "play out": no more looping
        float holdPhase = 1.f, holdM = 0.f, holdS = 0.f;   // lo-fi rate: the held values
        float xfade = 96.f;    // loop crossfade, frames
        float fadeIn = 0.f, fadeOut = 96.f;  // one-shot edge fades, frames
        float inc = 1.f, incStep = 0.f;      // frames per output frame, and its ramp
        inst::LowPass2 filt[2];              // tone, on mid and side
        // The mirror of PolySynth's envelope and gain for this voice (for the side signal).
        Adsr env;
        float gain = 0.f, gainTarget = 0.f;
        bool mirror = false;   // keep the mirror and the side: a stereo sample has played since a start from silence
        uint32_t frame = 0;    // the absolute frame its next render begins on
        bool fresh = false;
    };

    void readSelectors();
    void place(Voice& vc, const VoicePitch& pitch, bool ramp);
    void jump(Voice& vc, double pos, int dir, float frames);
    void wrap(Voice& vc);
    template <int Mode>
    int runFast(Voice& vc, float* out, int n);
    void runGeneral(Voice& vc, float* mid, float* side, int from, int n);
    void renderPiece(float* left, float* right, int frames, const HostClock& clock);
    void catchUpVolume(uint32_t upTo);

    // What a slot plays: the sample the sound names while the control is on the slot it was
    // named at (setData), otherwise the library's sample there.
    const SampleData* slotSample(int slot) const {
        if (slot == pinnedSlot_) return pinned_;
        return slot >= 0 && slot < kSlots ? slots_[slot].get() : nullptr;
    }

    std::shared_ptr<const SampleData> slots_[kSlots];
    const SampleData* pinned_ = nullptr;
    int pinnedSlot_ = -1;
    Voice voices_[kSynthVoices];

    LoopMode modeOf(const Voice& vc) const { return vc.released ? LoopMode::Off : loop_; }
    void crush(Voice& vc, float* mid, float* side, int n, bool stereo) const;

    // Shared, from the controls.
    int slot_ = 0;
    LoopMode loop_ = LoopMode::Off;
    bool reverse_ = false;
    bool playOut_ = false;       // release: play out
    float holdInc_ = 0.f;        // lo-fi rate, per output frame; 0 = off
    float quant_ = 0.f;          // lo-fi step; 0 = off
    float tuneRatio_ = 1.f;
    inst::OnePoleCoef tone_;
    float toneValue_ = -1.f;
    float edgeCoef_ = 0.1f;
    float pendingGain_ = 0.f;

    // The mirror of PolySynth's shared state, for the side signal.
    AdsrShape ampShape_;
    float shapeA_ = -1.f, shapeD_ = -1.f, shapeS_ = -1.f, shapeR_ = -1.f;
    float gainCoef_ = 1.f;
    float volValue_ = -1.f;
    LinearRamp volume_;

    // Side signal of the current render piece, which frames any voice rendered, and the
    // mirrored volume on each of them. The mirror's volume ramp is stepped up to each control
    // tick before the tick retargets it, exactly as PolySynth's is.
    float side_[kBlock];
    bool covered_[kBlock];
    float volGain_[kBlock];
    uint32_t callStart_ = 0, framesDone_ = 0, volFrame_ = 0;
    bool inRender_ = false;
    float peak_ = 0.f;
};

}  // namespace nr
