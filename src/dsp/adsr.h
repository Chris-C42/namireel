// SPDX-License-Identifier: GPL-3.0-or-later
// Attack, decay, sustain, release envelope with curved segments.
//
// Each segment is a one-pole approach to a point a little beyond where it is going, cut off
// when it arrives. Overshooting by a fraction e of the distance makes the segment take
// exactly its set time, coef^N = e / (1 + e), and sets its curve: a large e is nearly
// straight (the attack), a small e is nearly exponential (decay and release).
//
// The timing settings live in an AdsrShape so that every voice of a synth shares one set of
// coefficients, worked out only when a control changes.
#pragma once

#include <cstdint>

namespace nr {

struct AdsrShape {
    // `rate` is how many times a second Adsr::next() will run: the sample rate, or a
    // control rate for an envelope that is only read every few samples.
    // Times are in seconds; the shortest segment is one step.
    void set(float attackSec, float decaySec, float sustainLevel, float releaseSec, float rate);

    // Moves only the sustain level. Cheap enough to call while the control is being swept.
    void setSustain(float sustainLevel) {
        sustain = sustainLevel < 0.f ? 0.f : (sustainLevel > 1.f ? 1.f : sustainLevel);
        decayTarget = sustain - kDecayOvershoot * (1.f - sustain);
    }

    static constexpr float kDecayOvershoot = 0.02f;

    float attackCoef = 0.f, attackTarget = 1.f;
    float decayCoef = 0.f, decayTarget = 1.f;
    float releaseCoef = 0.f;
    float sustain = 1.f;
    float sustainCoef = 1.f;  // how fast a held note follows a moved sustain control
};

class Adsr {
public:
    enum class Stage : uint8_t { Idle = 0, Attack, Decay, Sustain, Release };

    // Silent at once.
    void reset() {
        level_ = 0.f;
        stage_ = Stage::Idle;
    }

    // Starts a note. The attack always rises from the current level, so retriggering a
    // sounding or releasing envelope never steps down to zero and never clicks.
    // With legato = true an envelope that is still held (attack, decay, or sustain) carries
    // on untouched; one that is idle or releasing starts a new attack as usual.
    void gateOn(bool legato = false) {
        if (legato && (stage_ == Stage::Attack || stage_ == Stage::Decay || stage_ == Stage::Sustain)) return;
        stage_ = Stage::Attack;
    }

    // Ends a note: falls from the current level to zero in the release time, whatever that
    // level is. Does nothing when idle or already releasing.
    void gateOff() {
        if (stage_ == Stage::Idle || stage_ == Stage::Release) return;
        releaseTarget_ = -kReleaseCurve * level_;
        stage_ = Stage::Release;
    }

    // Advances one step and returns the level, 0..1.
    float next(const AdsrShape& s) {
        switch (stage_) {
        case Stage::Idle:
            break;
        case Stage::Attack:
            level_ = s.attackTarget + (level_ - s.attackTarget) * s.attackCoef;
            if (level_ >= kTop) {
                level_ = 1.f;
                stage_ = Stage::Decay;
            }
            break;
        case Stage::Decay:
            level_ = s.decayTarget + (level_ - s.decayTarget) * s.decayCoef;
            // No snap to the sustain level: if the control was raised past the envelope
            // mid-decay, the sustain stage walks up to it instead of jumping.
            if (level_ <= s.sustain) {
                if (level_ < 0.f) level_ = 0.f;
                stage_ = Stage::Sustain;
            }
            break;
        case Stage::Sustain:
            level_ += (s.sustain - level_) * s.sustainCoef;
            break;
        case Stage::Release:
            level_ = releaseTarget_ + (level_ - releaseTarget_) * s.releaseCoef;
            if (level_ <= kFloor) {
                level_ = 0.f;
                stage_ = Stage::Idle;
            }
            break;
        }
        return level_;
    }

    float level() const { return level_; }
    Stage stage() const { return stage_; }
    bool active() const { return stage_ != Stage::Idle; }
    bool held() const { return stage_ != Stage::Idle && stage_ != Stage::Release; }

    // Overshoot fractions (see the top of the file).
    static constexpr float kAttackCurve = 0.35f;
    static constexpr float kDecayCurve = AdsrShape::kDecayOvershoot;
    static constexpr float kReleaseCurve = 0.02f;

private:
    static constexpr float kFloor = 1e-6f;     // a release ends here
    static constexpr float kTop = 0.999999f;   // an attack ends here (rounding must not cost a step)

    float level_ = 0.f;
    float releaseTarget_ = 0.f;
    Stage stage_ = Stage::Idle;
};

}  // namespace nr
