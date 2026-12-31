// SPDX-License-Identifier: GPL-3.0-or-later
// The shared base of every synth engine.
//
// PolySynth owns everything synths have in common: eight voices and who gets them, the play
// modes, glide, pitch bend, tape transpose, velocity, the amp envelope, parameter
// smoothing, and the AMP page on page 1. An engine adds its own sound by overriding a few
// hooks that work on one voice at a time; it keeps its per-voice DSP state in an array of
// its own voice type, indexed by the voice number the hooks are given.
//
// Timing. Control-rate work (parameter smoothing, glide, bend, the engine's coefficient
// updates) runs once every kControlPeriod frames, counted from reset() and not from the
// start of a render call. Everything in between is per sample. So the output depends only
// on which frame each event lands on, never on how the host cuts the stream into render
// calls: any mix of call sizes gives the same samples, bit for bit. (The host normally
// calls with exactly kBlock frames; tests/engines checks the rest.)
//
// Silence. While no voice is sounding there is nothing to smooth: parameters take effect at
// once, the engine's onControl() is not called, and render() only writes zeros. The first
// note after a silence brings everything up to date before it starts, so a patch loaded
// while a track is quiet plays with exactly its saved values from the first sample.
//
// Level. A voice's raw signal is scaled by voiceGain_ (0.5), so one note at full velocity
// peaks at about half scale before the volume control and a chord of four sits near full
// scale. There is no clipper here: eight loud voices with the volume at +6 dB can pass 1.0,
// and the mixer and master limiter deal with that.
#pragma once

#include <cstdint>

#include "core/types.h"
#include "dsp/adsr.h"
#include "dsp/smooth.h"
#include "engines/module.h"

namespace nr {

constexpr int kSynthVoices = 8;
constexpr int kControlPeriod = 16;  // frames between control-rate updates

enum class PlayMode : uint8_t {
    Poly = 0,   // a voice per note
    Mono = 1,   // one voice; every new note retriggers the envelopes
    Legato = 2  // one voice; notes played while another is held slide without retriggering
};

inline constexpr const char* kPlayModeLabels[3] = {"poly", "mono", "legato"};

// The AMP page. Every synth puts this on page 1, so the amp controls are always in the same
// place: compose your page array as {yourEnginePage, kAmpPage}.
inline constexpr PageInfo kAmpPage = {
    "amp",
    {param("attack", "attack", 0.13f, 1.f, 5000.f, "ms", ParamCurve::Exp),
     param("decay", "decay", 0.58f, 5.f, 8000.f, "ms", ParamCurve::Exp),
     param("sustain", "sustain", 0.7f, 0.f, 100.f, "%"),
     param("release", "release", 0.5f, 5.f, 8000.f, "ms", ParamCurve::Exp)},
    {selector("mode", "mode", 3, 0, kPlayModeLabels),
     param("glide", "glide", 0.f, 1.f, 2000.f, "ms", ParamCurve::Exp),  // the bottom of the range is off
     param("velocity", "velocity", 0.5f, 0.f, 100.f, "%"),
     param("volume", "volume", 0.889f, -48.f, 6.f, "db")}};  // 0.889 is 0 dB; the very bottom is silence

// Where the AMP page's parameters sit in a synth's 32 values.
constexpr int kAmpAttack = paramIndex(1, 0, Hue::Blue);
constexpr int kAmpDecay = paramIndex(1, 0, Hue::Green);
constexpr int kAmpSustain = paramIndex(1, 0, Hue::White);
constexpr int kAmpRelease = paramIndex(1, 0, Hue::Orange);
constexpr int kAmpMode = paramIndex(1, 1, Hue::Blue);
constexpr int kAmpGlide = paramIndex(1, 1, Hue::Green);
constexpr int kAmpVelocity = paramIndex(1, 1, Hue::White);
constexpr int kAmpVolume = paramIndex(1, 1, Hue::Orange);

class PolySynth : public Instrument {
public:
    const ModuleInfo& info() const override { return info_; }

    void prepare(double sampleRate) override;
    void reset() override;
    void setParam(int index, float value) override;
    void noteOn(int note, float velocity) override;  // velocity 0 is a note-off
    void noteOff(int note) override;
    void allNotesOff() override;
    void setPitchBend(float semitones) override;
    void setMod(float amount) override;
    void setTranspose(float semitones) override;
    void render(float* left, float* right, int frames, const HostClock& clock) override;

    // Fills voices, lastNote, and level. Engines override this, call it first, and add
    // their own values and scope.
    void publish(LiveState& out) const override;

protected:
    // `info` must outlive the synth and have kAmpPage as its page 1. The engine's
    // constructor should end with prepare(kSampleRate) so a new instance is ready to play.
    explicit PolySynth(const ModuleInfo& info);

    // A voice's pitch for the coming control period, with glide, bend, and tape transpose
    // already applied.
    struct VoicePitch {
        float note;  // fractional MIDI note number
        float freq;  // the same in Hz
    };

    // ---- hooks an engine implements ----

    // Sample rate is known: size and precompute. Followed by onReset().
    virtual void onPrepare() {}
    // Clear every voice's state and any engine-wide state.
    virtual void onReset() {}
    // Once per control period while any voice sounds, before the voices, and once more just
    // before a note that breaks a silence: read value() and work out anything the voices
    // share.
    virtual void onControl(const HostClock& clock) {}
    // A note begins on voice v. Set its pitch and filter at once (no ramp) and start its
    // envelopes. fromSilence is false when the voice was still sounding (stolen, or
    // retriggered in mono mode): then keep the oscillator phases and filter state so the
    // change makes no click, and let envelopes rise from where they are.
    virtual void voiceStart(int v, const VoicePitch& pitch, bool fromSilence) = 0;
    // The key was let go; the amp envelope has begun its release.
    virtual void voiceRelease(int v) {}
    // Once per control period for each sounding voice: move towards this pitch over the
    // next kControlPeriod frames, step control-rate envelopes, update filter coefficients.
    virtual void voiceControl(int v, const VoicePitch& pitch) = 0;
    // Write n (1..kControlPeriod) frames of the voice's raw mono signal, before the amp
    // envelope. Keep it within about +-1.
    virtual void voiceRender(int v, float* out, int n) = 0;

    // ---- for engines ----

    float sampleRate() const { return sampleRate_; }
    // A parameter's value now, 0..1, after smoothing. Stepped parameters change at once.
    float value(int index) const { return smooth_[index]; }
    // Stops a continuous parameter being smoothed (times and other things that cannot
    // zipper). Call from the constructor.
    void setSmoothed(int index, bool on) { smoothed_[index] = on; }
    // Performance modulation, 0..1, smoothed.
    float mod() const { return mod_; }
    // The most recently started voice that is still sounding, or -1.
    int leadVoice() const;
    bool voiceActive(int v) const { return slots_[v].active; }
    // The voice's amp envelope level, 0..1.
    float voiceLevel(int v) const { return slots_[v].amp.level(); }
    PlayMode playMode() const { return mode_; }

    // Scales every voice. Set in the constructor if the engine's voices run hot or quiet.
    float voiceGain_ = 0.5f;

    // Wave 8. An engine that sets this (in its constructor) is given each voice's amp envelope,
    // already times the voice's velocity gain, for the frames about to render, and may change
    // it in place before voiceRender() is called: a chip's volume moves in a few coarse steps.
    // Engines that leave it off render exactly as before.
    bool shapesEnvelope_ = false;
    virtual void shapeEnvelope(int v, float* env, int n) {}

    // Wave 11. An engine that sets this (in its constructor) writes its voices in stereo:
    // voiceRenderStereo() is called in place of voiceRender(), for the same frames, and the
    // voice's envelope and place are applied to both sides. finishMix() is then given the voices'
    // sum before the volume, once per stretch of at most a control period while anything sounds:
    // a filter all the voices share. Engines that leave it off render exactly as before.
    bool stereoVoices_ = false;
    virtual void voiceRenderStereo(int v, float* left, float* right, int n) {}
    virtual void finishMix(float* left, float* right, int n) {}
    // Within a render call: frames from the start of the stretch being rendered to the next
    // control period, and the clock the call was given.
    int framesToTick() const { return untilTick_; }
    const HostClock& hostClock() const { return hostClock_; }

private:
    struct Slot {
        Adsr amp;
        bool active = false;  // sounding (held or releasing)
        bool gate = false;    // key down
        int note = 60;        // the note this voice is playing or gliding to
        float pitch = 60.f;   // where the glide is now, in semitones
        float gain = 0.f, gainTarget = 0.f;
        float panL = 1.f, panR = 1.f;
        uint32_t age = 0;     // order of starting; larger is newer
    };

    void controlTick(const HostClock& clock);
    void snapControls();
    void followControls();
    void updateShared(bool snap);
    bool anyActive() const;
    void start(int v, float gain, bool fromSilence);
    void release(int v);
    int pickVoice(int note) const;
    VoicePitch pitchOf(const Slot& s) const;
    bool glideOn() const;
    void pushHeld(int note);
    void removeHeld(int note);

    const ModuleInfo& info_;
    float sampleRate_ = (float)kSampleRate;

    float target_[kParamsPerModule];
    float smooth_[kParamsPerModule];
    bool smoothed_[kParamsPerModule];
    bool moving_ = true;   // some smoothed value has yet to reach its target
    int untilTick_ = 0;    // frames left in the current control period
    HostClock hostClock_;  // as of the latest render call

    Slot slots_[kSynthVoices];
    AdsrShape ampShape_;
    float shapeAttack_ = -1.f, shapeDecay_ = -1.f, shapeRelease_ = -1.f, shapeSustain_ = -1.f;
    PlayMode mode_ = PlayMode::Poly;
    float glideValue_ = -1.f, glideCoef_ = 1.f;
    float volumeValue_ = -1.f;
    LinearRamp volume_;

    float bendTarget_ = 0.f, bend_ = 0.f;
    float transposeTarget_ = 0.f, transpose_ = 0.f;
    float modTarget_ = 0.f, mod_ = 0.f;
    float paramCoef_ = 1.f, bendCoef_ = 1.f, transposeCoef_ = 1.f, modCoef_ = 1.f, gainCoef_ = 1.f;

    int held_[16];         // keys down in mono and legato modes, oldest first
    int heldCount_ = 0;
    float lastPitch_ = 60.f;
    bool havePrev_ = false;
    uint32_t clock_ = 0;
    uint8_t lastNote_ = 0;
    float peak_ = 0.f;
};

}  // namespace nr
