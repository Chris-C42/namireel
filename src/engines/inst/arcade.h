// SPDX-License-Identifier: GPL-3.0-or-later
// nami.arcade ("Arcade"): the voices of old game consoles, generic (no particular chip).
//
// One oscillator a voice (two with detune): pulses of three widths, a triangle and a saw that
// step through sixteen levels, and noise from a shift register, long (a hiss) or short (a
// metallic buzz), clocked at the note's pitch. A dial runs from clean to raw: at clean the
// waves are band-limited and the volume moves smoothly; towards raw the band-limiting goes,
// the triangle and saw become staircases, the volume (the AMP page's envelope) moves in
// sixteen steps on a frame clock (50 or 60 times a second), the pitch effects step with it,
// and at the top the output is held for two samples (24 kHz).
//
// The arpeggio turns the notes held into one voice that steps through them on the frame
// clock, as the old machines played chords on one channel; off, every note has its own voice.
// A pitch slide starts each note up to four octaves away and brings it home (lasers, drums),
// and a vibrato comes in after a delay. A duty sweep moves a pulse's width back and forth.
#pragma once

#include <cstdint>

#include "engines/poly_synth.h"

namespace nr {

class Arcade final : public PolySynth {
public:
    // Parameter indices. Page 0 (ENGINE), main row then R2 row; page 1 is kAmpPage; page 2
    // (VIBRATO) has a main row only.
    enum Param : int {
        kWave = 0,        // blue: pulse 12, pulse 25, square, triangle, saw, noise, metal
        kArp = 1,         // green: off (every note its own voice), up, down, bounce, played
        kSlide = 2,       // white: where each note starts, -48 .. +48 semitones away
        kRaw = 3,         // orange: clean .. raw
        kSweep = 4,       // R2 blue: duty sweep, off .. fast
        kSpeed = 5,       // R2 green: frames per arpeggio step: 1, 2, 3, 4, 6, 8
        kSlideTime = 6,   // R2 white: how long the slide takes, 5 ms .. 2 s
        kDetune = 7,      // R2 orange: a second oscillator, up to 30 cents apart
        kVibrato = 16,    // page 2 blue: depth, up to a semitone
        kDelay = 17,      // page 2 green: before the vibrato starts, 0 .. 2 s
        kRate = 18,       // page 2 white: 2 .. 12 Hz
        kFrame = 19       // page 2 orange: the frame clock, 60 or 50 Hz
    };

    enum Wave : int { kPulse12 = 0, kPulse25, kSquare, kTriangle, kSaw, kNoise, kMetal, kWaves };
    enum ArpMode : int { kArpOff = 0, kArpUp, kArpDown, kArpBounce, kArpPlayed, kArpModes };
    static constexpr int kSpeeds = 6;
    static const int kSpeedFrames[kSpeeds];

    // What publish() puts in LiveState::v (besides voices, lastNote, and level).
    //  scope[0..127]    one cycle of the newest voice's output at its pitch now, phase-locked
    //                   (noise: its newest stretch), times its amp envelope; flat when silent
    //  v[kLiveDuty]     the pulse width now, 0..1 (0.125, 0.25, 0.5 when stepped)
    //  v[kLiveSlide]    the newest voice's slide now, in semitones / 48 (-1..1)
    //  v[kLiveVibrato]  its vibrato now, in semitones (-1..1)
    //  v[kLiveVolume]   its volume as the chip would set it, 0..1 (sixteen steps when raw)
    //  v[kLiveNotes]    how many notes have started, counting round at 4096
    //  v[kLiveArpStep]  the arpeggio's place in its pattern, or -1 when it is not running
    //  v[kLiveHeld]     how many notes it is stepping through (0..8 shown)
    //  v[kLiveHeld0 + i] those notes in pattern order (MIDI numbers), i < 6
    enum Live : int {
        kLiveDuty = 0,
        kLiveSlide = 1,
        kLiveVibrato = 2,
        kLiveVolume = 3,
        kLiveNotes = 4,
        kLiveArpStep = 5,
        kLiveHeld = 6,
        kLiveFrames = 7,   // frame ticks since the newest note started, counting round at 4096
        kLiveHeld0 = 8,
        kLiveHeldShown = 8
    };

    Arcade();
    static const ModuleInfo& moduleInfo();

    void setParam(int index, float value) override;
    void noteOn(int note, float velocity) override;
    void noteOff(int note) override;
    void allNotesOff() override;
    void publish(LiveState& out) const override;

protected:
    void onPrepare() override;
    void onReset() override;
    void onControl(const HostClock& clock) override;
    void voiceStart(int v, const VoicePitch& pitch, bool fromSilence) override;
    void voiceRelease(int v) override;
    void voiceControl(int v, const VoicePitch& pitch) override;
    void voiceRender(int v, float* out, int n) override;
    void shapeEnvelope(int v, float* env, int n) override;

private:
    static constexpr int kScopeRing = 4096;
    static constexpr int kMaxHeld = 16;

    struct Voice {
        float phase = 0.f, phase2 = 0.f;      // the oscillator and its detuned twin, cycles
        float inc = 0.f, incStep = 0.f;       // cycles per sample now, and its ramp
        float inc2 = 0.f, inc2Step = 0.f;
        float clock = 0.f, clockInc = 0.f;    // the noise clock, cycles of the register
        uint32_t lfsr = 1u, lfsrNext = 1u;    // the register now, and after its next step
        float noisePrev = 1.f;                // its level before the last step
        float width = 0.5f, widthStep = 0.f;  // a pulse's width, and its ramp
        float dc = 0.f, dcStep = 0.f;         // the pulse's mean, taken off
        float held = 0.f;                     // the last output, for the raw end's sample hold
        float envHeld = 0.f;                  // the stepped volume, held through a frame
        int envLeft = 0;                      // samples left in that frame
        uint32_t samples = 0;                 // since the note started (the hold's parity)
        int ticks = 0;                        // control periods since the note started
        float offset = 0.f;                   // slide and vibrato now, semitones
        float arpSemis = 0.f;                 // the arpeggio's note, from the one it started on
        float velocity = 0.8f;
        bool fresh = false;
    };

    // The pattern the arpeggio steps through now, in order. Returns its length.
    int arpPattern(int* out) const;
    void setVoicePitch(Voice& vc, const VoicePitch& pitch, float semitones, bool ramp);
    float modOffset(const Voice& vc, int ticks) const;

    Voice voices_[kSynthVoices];

    // Shared, from the controls, once per control period.
    int wave_ = kSquare;
    int arp_ = kArpOff;
    int speed_ = 1;
    int ticksPerFrame_ = 50;
    float raw_ = 0.f, blep_ = 1.f;
    float slide_ = 0.f, slideTicks_ = 1.f;
    float detuneRatio_ = 1.f;
    float twin_ = 0.f;                         // the second oscillator's share, 0 or 0.5
    float sweepTicks_ = 0.f;                   // control periods for a whole sweep back and forth; 0: off
    float vibrato_ = 0.f, vibratoDelayTicks_ = 0.f, vibratoTurnsPerTick_ = 0.f;
    float waveGain_ = 0.55f;
    int holdLevels_ = 0, holdSamples_ = 1;     // the stepped volume: levels (0: off) and frame
    bool stepPitch_ = false;                   // pitch effects move once a frame

    // The arpeggio: the keys held, in the order pressed, and the one voice that plays them.
    int held_[kMaxHeld];
    int heldCount_ = 0;
    int arpVoice_ = -1;
    int arpBase_ = 60;                         // the note that voice was started with
    int arpStep_ = 0;
    int arpNote_ = 60;
    float pendingVelocity_ = 0.8f;
    uint32_t notes_ = 0;

    float scope_[kScopeRing];
    uint32_t scopePos_ = 0;
    int scopeVoice_ = -1;
};

}  // namespace nr
