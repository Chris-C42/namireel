// SPDX-License-Identifier: GPL-3.0-or-later
#include "engines/inst/halyard.h"

#include <cmath>

#include "dsp/fastmath.h"

namespace nr {

namespace {

constexpr PageInfo kHalyardPages[2] = {
    {"engine",
     {param("pluck", "pluck", 0.55f, 0.f, 100.f, "%"),
      // (id "ring": the AMP page already has a "decay", and ids are unique within a module)
      param("ring", "decay", 0.67f, 60.f, 20000.f, "ms", ParamCurve::Exp),
      param("tone", "tone", 0.55f, 0.f, 100.f, "%"),
      param("body", "body", 0.4f, 0.f, 100.f, "%")},
     {param("strings", "strings", 0.f, 0.f, 100.f, "%"),
      param("stretch", "stretch", 0.1f, 0.f, 100.f, "%"),
      param("mute", "mute", 0.35f, 0.f, 100.f, "%"),
      param("drive", "drive", 0.f, 0.f, 100.f, "%")}},
    kAmpPage};

constexpr ModuleInfo kHalyardInfo = {"nami.halyard", "Halyard", ModuleKind::Synth, 2, kHalyardPages,
                                     "A plucked string. Mostly holds the sail up."};

constexpr float kDecayLoSec = 0.06f, kDecayHiSec = 20.f;  // the decay control's range (to -60 dB)
constexpr float kMuteSec = 0.045f;      // how long a fully muted string takes to die
constexpr float kToneLo = 6.f;          // damping low-pass cutoff, in harmonics of the note...
constexpr float kToneOctaves = 5.058894f;  // ...from 6 up to 200 (log2 33.3)
constexpr float kMaxSlide = 0.5f;       // fastest change of the read position, samples per sample
constexpr float kPickSoft = 0.45f, kPickHard = 0.07f;  // pick position, fraction from the bridge
constexpr float kPulseSoftSec = 0.003f, kPulseHardSec = 0.00012f;
constexpr float kBrightSoftHz = 900.f;  // the pluck's brightness filter, soft..
constexpr float kBrightOctaves = 4.f;   // ..up 4 octaves when hard
constexpr float kMaxGain = 0.99995f;    // loss per pass never quite reaches 1
constexpr float kStretchShare = 0.09f;  // the allpasses take at most this share of the period, each
constexpr float kRepluckHold = 0.45f;   // a new pluck on a ringing string damps it to this, for one pass
constexpr float kLevel = 1.15f;         // output trim (see the loudness test)
constexpr float kEnergyScale = 4.f;     // energy shown = rms * amp * this

// The body: three resonances of a medium box. `size` scales the frequencies.
constexpr float kBodyHz[3] = {108.f, 212.f, 415.f};
constexpr float kBodyQ[3] = {7.f, 11.f, 8.f};
constexpr float kBodyGain[3] = {1.f, 0.75f, 0.5f};

inline float smoothstep01(float t) {
    t = clamp(t, 0.f, 1.f);
    return t * t * (3.f - 2.f * t);
}

}  // namespace

const ModuleInfo& Halyard::moduleInfo() { return kHalyardInfo; }

Halyard::Halyard() : PolySynth(kHalyardInfo) { prepare(kSampleRate); }

void Halyard::onPrepare() {
    const float sr = sampleRate();
    // The longest period, plus a period's worth of history for the scope, plus room.
    const int maxDelay = (int)(2.f * sr / kMinHz) + 64;
    for (int v = 0; v < kSynthVoices; ++v) {
        lines_[v][0].prepare(maxDelay);
        lines_[v][1].prepare(maxDelay);
    }
    holdCoef_ = inst::followCoef(0.0004f, sr);
    dampCoef_ = inst::followCoef(0.012f, sr / (float)kControlPeriod);
    bodyValue_ = -1.f;
}

void Halyard::onReset() {
    for (int v = 0; v < kSynthVoices; ++v) {
        voices_[v] = Voice();
        lines_[v][0].clear();
        lines_[v][1].clear();
    }
    scopeVoice_ = -1;
    pendingVelocity_ = 0.8f;
}

void Halyard::noteOn(int note, float velocity) {
    // The velocity is wanted for the pluck's brightness; PolySynth does the rest.
    pendingVelocity_ = velocity > 1.f ? 1.f : velocity;
    PolySynth::noteOn(note, velocity);
}

void Halyard::onControl(const HostClock&) {
    const float sr = sampleRate();
    const float pluck = value(kPluck);
    pickShare_ = lerp(kPickSoft, kPickHard, pluck);
    t60_ = expMap(kDecayLoSec, kDecayHiSec, value(kDecay));
    harmonics_ = kToneLo * fastExp2(value(kTone) * kToneOctaves);
    stretch_ = value(kStretch);
    muteT60_ = kMuteSec;

    // Body: none at 0; from a small bright box to a large, more resonant body. The dry string
    // gives a little way as the body comes in, so the level stays about the same.
    const float body = value(kBody);
    if (body != bodyValue_) {
        bodyValue_ = body;
        const float size = fastExp2(lerp(0.55f, -0.6f, body));
        const float qScale = lerp(0.8f, 1.5f, body);
        for (int k = 0; k < kModes; ++k) {
            body_[k].set(kBodyHz[k] * size, kBodyQ[k] * qScale, sr);
            bodyGain_[k] = kBodyGain[k];
        }
        bodyWet_ = 1.7f * body;
        bodyDry_ = 1.f - 0.3f * body;
    }

    // Strings: a second string fades in over the first tenth of the travel, detuned a cent
    // or two at first and up to 15 cents at 0.6; then it slides up to the octave (0.8) and
    // spreads a few cents there, thinner, like the octave course of a twelve-string.
    const float s = value(kStrings);
    if (s <= 0.f) {
        level2_ = 0.f;
        detune2_ = 1.f;
    } else {
        float cents, interval, level;
        if (s <= 0.6f) {
            const float t = s * (1.f / 0.6f);
            cents = 1.5f + 13.5f * t * t;
            interval = 0.f;
            level = 0.8f;
        } else if (s <= 0.8f) {
            const float t = smoothstep01((s - 0.6f) * 5.f);
            cents = lerp(15.f, 4.f, t);
            interval = 12.f * t;
            level = lerp(0.8f, 0.7f, t);
        } else {
            cents = lerp(4.f, 9.f, (s - 0.8f) * 5.f);
            interval = 12.f;
            level = 0.7f;
        }
        level2_ = level * clamp(s * 10.f, 0.f, 1.f);
        detune2_ = semitonesToRatio(interval + cents * 0.01f);
    }

    // Drive: gain into the clipper, and a make-up that keeps the loudness about level.
    driveAmt_ = value(kDrive);
    driveIn_ = 1.f + 6.f * driveAmt_;
    driveOut_ = 1.f / std::sqrt(driveIn_);

    scopeVoice_ = leadVoice();
}

// Sets a loop up to sound at `hz`: the damping low-pass, the stiffness allpasses, the read
// position (the period less the filters' phase delay at the fundamental), and the loss that
// gives the wanted decay time at the fundamental.
void Halyard::tune(Loop& s, float hz, float t60, float harmonics, bool ramp) {
    const float sr = sampleRate();
    if (!(hz >= kMinHz)) hz = kMinHz;
    const float period = sr / hz;
    const float w = kTwoPi / period;  // the fundamental, radians per sample
    const float sw = fastSin(w), cw = fastCos(w);

    // The loss per pass that gives the wanted decay at the fundamental.
    const float passGain = fastExp2(-9.96578428f * period / (sr * t60));

    // Damping low-pass at a number of harmonics set by the tone (and the mute, after release).
    // A one-pole also takes something from the fundamental itself; it may take at most 70%
    // of the pass's loss (in dB), or a dark, long note would die early. With
    // u = 2 (1 - cos w), its gain at w is (1 - a) / sqrt((1 - a)^2 + a u), so the limit
    // m on that gain is a <= q (1 - a)^2 with q = (1 / m^2 - 1) / u: solved for a below.
    const float fc = harmonics * hz;
    float a = fc >= 0.45f * sr ? 0.f : inst::fastExpE(-kTwoPi * fc / sr);
    const float u = 2.f * (1.f - cw);
    if (a > 0.f && u > 1e-12f) {
        const float m2 = fastExp2(1.4f * fastLog2(passGain));  // (passGain^0.7)^2
        const float q = (1.f / m2 - 1.f) / u;
        const float aMax = q > 1e-6f ? ((2.f * q + 1.f) - std::sqrt(4.f * q + 1.f)) / (2.f * q) : 0.f;
        if (a > aMax) a = aMax;
    }
    const float lpDelay = inst::fastAtan2(a * sw, 1.f - a * cw) / w;
    const float lpMag = (1.f - a) / std::sqrt(1.f - 2.f * a * cw + a * a);

    // Stiffness: each allpass delays low frequencies by up to a share of the period and high
    // frequencies by about one sample, so partials come out progressively sharp. Scaling the
    // delay with the period keeps the character the same up and down the keyboard.
    const float st = stretch_ * std::sqrt(stretch_);
    float dcDelay = 1.f + st * (kStretchShare * period - 1.f);
    if (dcDelay < 1.f) dcDelay = 1.f;
    const float c = (1.f - dcDelay) / (1.f + dcDelay);
    const float apDelay = (inst::fastAtan2(sw, c + cw) - inst::fastAtan2(c * sw, 1.f + c * cw)) / w;

    float delay = period - lpDelay - (float)kStages * apDelay;
    delay = clamp(delay, 2.f, sr / kMinHz);

    // Loss: -60 dB after t60 seconds at the fundamental, counting what the low-pass takes.
    float g = passGain / lpMag;
    if (g > kMaxGain) g = kMaxGain;

    s.period = period;
    s.lpA = a;
    s.apA = c;
    s.gain = g;
    if (ramp) {
        // The read position slides at most kMaxSlide samples per sample (reading the string
        // between half and one and a half times its speed), so even a jump to another note
        // on a ringing string is a quick slide rather than a zip.
        s.delayStep = clamp((delay - s.delay) * (1.f / (float)kControlPeriod), -kMaxSlide, kMaxSlide);
    } else {
        s.delay = delay;
        s.delayStep = 0.f;
    }
}

// The raw pluck at time t: a pulse of exPulse samples (a smooth bump plus some noise), less
// the same pulse exPick samples later (the reflection from the far side of the pick).
float Halyard::pluckAt(const Voice& vc, int t) const {
    const float len = vc.exPulse;
    auto pulse = [&](int u) -> float {
        if (u < 0 || (float)u >= len) return 0.f;
        const float sn = fastSin01(0.5f * (float)u / len);
        const float w = sn * sn;
        return w * ((1.f - vc.exNoise) + vc.exNoise * 2.2f * inst::hashNoise(vc.exSeed + (uint32_t)u));
    };
    return pulse(t) - pulse(t - vc.exPick);
}

void Halyard::startPluck(Voice& vc, float period) {
    const float sr = sampleRate();
    const float pluck = value(kPluck);
    const float vel = vc.velocity;
    // Velocity pushes the pluck harder (and so brighter) or softer.
    const float hard = clamp(pluck + 0.35f * (vel - 0.75f), 0.f, 1.f);
    vc.pick = pickShare_;
    float pulse = sr * lerp(kPulseSoftSec, kPulseHardSec, std::sqrt(hard));
    pulse = clamp(pulse, 2.f, 0.5f * period);
    vc.exPulse = pulse;
    int pick = (int)(pickShare_ * period + 0.5f);
    if (pick < 1) pick = 1;
    vc.exPick = pick;
    vc.exNoise = 0.1f + 0.6f * hard * hard;
    const float brightHz = kBrightSoftHz * fastExp2(kBrightOctaves * hard + 1.2f * (vel - 0.75f));
    vc.exLpA = brightHz >= 0.45f * sr ? 0.f : inst::fastExpE(-kTwoPi * brightHz / sr);
    vc.exLp = vc.exLp2 = 0.f;
    // The comb's two pulses overlap when the pick is close to the pulse length, which takes
    // some of the height away: make it up (within reason).
    const float overlap = (float)pick >= 0.5f * pulse ? 1.f : fastSin01(0.5f * (float)pick / pulse);
    vc.exLevel = 1.f / (overlap > 0.3f ? overlap : 0.3f);
    vc.exLag2 = vc.second ? (int)(sr * (detune2_ > 1.5f ? 0.0025f : 0.0012f)) : 0;
    vc.exLen = (int)pulse + pick + vc.exLag2 + 2;
    vc.exAt = 0;
    vc.exSeed = 0x2f6b1a37u * (vc.plucks + 1u) + 0x51d3u;
    ++vc.plucks;
}

void Halyard::voiceStart(int v, const VoicePitch& pitch, bool fromSilence) {
    Voice& vc = voices_[v];
    if (fromSilence) {
        const uint32_t plucks = vc.plucks;
        vc = Voice();
        vc.plucks = plucks;
        lines_[v][0].clear();
    } else {
        // A new pluck on a ringing string: the pick stops some of what was there first.
        vc.holdTarget = kRepluckHold;
        vc.holdLeft = (int)vc.str[0].period;
    }
    vc.velocity = pendingVelocity_;
    vc.released = false;
    vc.damp = 0.f;
    tune(vc.str[0], pitch.freq, t60_, harmonics_, !fromSilence);
    if (level2_ > 0.f) {
        if (!vc.second) {
            lines_[v][1].clear();
            vc.str[1] = Loop();
            vc.level2 = level2_;
            vc.level2Step = 0.f;
            tune(vc.str[1], pitch.freq * detune2_, t60_, harmonics_, false);
        } else {
            tune(vc.str[1], pitch.freq * detune2_, t60_, harmonics_, true);
        }
        vc.second = true;
    }
    startPluck(vc, vc.str[0].period);
    vc.fresh = fromSilence;
}

void Halyard::voiceRelease(int v) { voices_[v].released = true; }

void Halyard::voiceControl(int v, const VoicePitch& pitch) {
    Voice& vc = voices_[v];
    if (vc.released) vc.damp += (1.f - vc.damp) * dampCoef_;
    // After release the mute pulls the decay time down towards kMuteSec (on a log scale)
    // and darkens the loop.
    const float dm = vc.damp * value(kMute);
    float t60 = t60_;
    float harm = harmonics_;
    if (dm > 0.f && muteT60_ < t60) {
        t60 *= fastExp2(dm * fastLog2(muteT60_ / t60));
        harm *= fastExp2(-2.f * dm);
    }
    const bool ramp = !vc.fresh;
    vc.fresh = false;
    tune(vc.str[0], pitch.freq, t60, harm, ramp);
    if (vc.second) {
        if (level2_ <= 0.f && vc.level2 <= 1e-6f) {
            vc.second = false;  // faded out: stop running it
        } else {
            tune(vc.str[1], pitch.freq * detune2_, t60, harm, ramp);
            vc.level2Step = (level2_ - vc.level2) * (1.f / (float)kControlPeriod);
        }
    }
    vc.dampingShown = clamp(1.f - fastLog2(t60 / kDecayLoSec) / fastLog2(kDecayHiSec / kDecayLoSec), 0.f, 1.f);
}

void Halyard::voiceRender(int v, float* out, int n) {
    Voice& vc = voices_[v];
    DelayLine& line0 = lines_[v][0];

    // String one. Work on copies so the compiler can keep the state in registers.
    {
        Loop s = vc.str[0];
        float delay = s.delay, lp = s.lp, ap0 = s.ap[0], ap1 = s.ap[1], ap2 = s.ap[2], ap3 = s.ap[3];
        const float dStep = s.delayStep, a = s.lpA, c = s.apA, g = s.gain;
        float hold = vc.hold;
        const float holdCoef = holdCoef_;
        const bool exciting = vc.exAt < vc.exLen;
        const bool holding = hold != 1.f || vc.holdTarget != 1.f;
        for (int i = 0; i < n; ++i) {
            const float r = line0.read(delay);
            delay += dStep;
            lp = r + a * (lp - r);
            float x = lp, y;
            y = c * x + ap0; ap0 = x - c * y; x = y;
            y = c * x + ap1; ap1 = x - c * y; x = y;
            y = c * x + ap2; ap2 = x - c * y; x = y;
            y = c * x + ap3; ap3 = x - c * y; x = y;
            float gain = g;
            if (holding) {
                if (vc.holdLeft > 0 && --vc.holdLeft == 0) vc.holdTarget = 1.f;
                hold += (vc.holdTarget - hold) * holdCoef;
                if (vc.holdTarget == 1.f && hold > 0.99999f) hold = 1.f;
                gain *= hold;
            }
            x *= gain;
            if (exciting && vc.exAt + i < vc.exLen) {
                const float e = pluckAt(vc, vc.exAt + i);
                vc.exLp = e + vc.exLpA * (vc.exLp - e);
                x += vc.exLevel * vc.exLp;
            }
            line0.write(x);
            out[i] = x;
        }
        s.delay = delay;
        s.lp = lp;
        s.ap[0] = ap0;
        s.ap[1] = ap1;
        s.ap[2] = ap2;
        s.ap[3] = ap3;
        s.scopePhase += (float)n;
        if (s.scopePhase >= s.period) s.scopePhase -= s.period * (float)(int)(s.scopePhase / s.period);
        vc.str[0] = s;
        vc.hold = hold;
    }

    // String two, if it is running.
    if (vc.second) {
        DelayLine& line1 = lines_[v][1];
        Loop s = vc.str[1];
        float delay = s.delay, lp = s.lp, ap0 = s.ap[0], ap1 = s.ap[1], ap2 = s.ap[2], ap3 = s.ap[3];
        const float dStep = s.delayStep, a = s.lpA, c = s.apA, g = s.gain;
        float level = vc.level2;
        const float levelStep = vc.level2Step;
        const bool exciting = vc.exAt < vc.exLen;
        for (int i = 0; i < n; ++i) {
            const float r = line1.read(delay);
            delay += dStep;
            lp = r + a * (lp - r);
            float x = lp, y;
            y = c * x + ap0; ap0 = x - c * y; x = y;
            y = c * x + ap1; ap1 = x - c * y; x = y;
            y = c * x + ap2; ap2 = x - c * y; x = y;
            y = c * x + ap3; ap3 = x - c * y; x = y;
            x *= g;
            if (exciting && vc.exAt + i < vc.exLen) {
                const float e = pluckAt(vc, vc.exAt + i - vc.exLag2);
                vc.exLp2 = e + vc.exLpA * (vc.exLp2 - e);
                x += vc.exLevel * vc.exLp2;
            }
            line1.write(x);
            level += levelStep;
            if (level < 0.f) level = 0.f;
            // Two strings are louder than one: keep the sum near one string's level.
            out[i] = (out[i] + level * x) * (1.f / (1.f + 0.6f * level));
        }
        s.delay = delay;
        s.lp = lp;
        s.ap[0] = ap0;
        s.ap[1] = ap1;
        s.ap[2] = ap2;
        s.ap[3] = ap3;
        vc.str[1] = s;
        // The ramp was set for a whole control period; voiceControl sets the next one.
        vc.level2 = level;
    }
    if (vc.exAt < vc.exLen) vc.exAt += n;

    // Body, drive, level, and the energy meter.
    const bool drive = driveAmt_ > 0.f;
    const float dIn = driveIn_, dOut = driveOut_, dAmt = driveAmt_;
    float sum = 0.f;
    if (bodyWet_ <= 0.f) {
        // No body: the resonators rest.
        for (int k = 0; k < kModes; ++k) vc.res[k][0] = vc.res[k][1] = 0.f;
        for (int i = 0; i < n; ++i) {
            float y = kLevel * out[i];
            if (drive) y += dAmt * (softClip(y * dIn) * dOut - y);
            out[i] = y;
            sum += y * y;
        }
        vc.rms = std::sqrt(sum / (float)n);
        return;
    }
    const inst::ResonatorCoef b0 = body_[0], b1 = body_[1], b2 = body_[2];
    const float g0 = bodyGain_[0] * bodyWet_, g1 = bodyGain_[1] * bodyWet_, g2 = bodyGain_[2] * bodyWet_;
    const float dry = bodyDry_ * kLevel, wetTrim = kLevel;
    float r00 = vc.res[0][0], r01 = vc.res[0][1], r10 = vc.res[1][0], r11 = vc.res[1][1], r20 = vc.res[2][0], r21 = vc.res[2][1];
    for (int i = 0; i < n; ++i) {
        const float x = out[i];
        const float y0 = b0.b * x + b0.c1 * r00 - b0.c2 * r01;
        r01 = r00;
        r00 = y0;
        const float y1 = b1.b * x + b1.c1 * r10 - b1.c2 * r11;
        r11 = r10;
        r10 = y1;
        const float y2 = b2.b * x + b2.c1 * r20 - b2.c2 * r21;
        r21 = r20;
        r20 = y2;
        float y = dry * x + wetTrim * (g0 * y0 + g1 * y1 + g2 * y2);
        if (drive) y += dAmt * (softClip(y * dIn) * dOut - y);
        out[i] = y;
        sum += y * y;
    }
    vc.res[0][0] = r00;
    vc.res[0][1] = r01;
    vc.res[1][0] = r10;
    vc.res[1][1] = r11;
    vc.res[2][0] = r20;
    vc.res[2][1] = r21;
    vc.rms = std::sqrt(sum / (float)n);
}

void Halyard::publish(LiveState& out) const {
    PolySynth::publish(out);
    // (From the controls themselves: onControl() does not run while nothing sounds.)
    out.v[kLivePick] = lerp(kPickSoft, kPickHard, value(kPluck));
    out.v[kLiveBody] = value(kBody);
    const int lead = scopeVoice_;
    if (lead < 0 || !voiceActive(lead)) {
        out.v[kLiveEnergy] = 0.f;
        out.v[kLiveDamping] = clamp(1.f - value(kDecay), 0.f, 1.f);  // the decay control is log-scaled already
        for (float& s : out.scope) s = 0.f;
        return;
    }
    const Voice& vc = voices_[lead];
    const float amp = voiceLevel(lead);
    out.v[kLiveEnergy] = clamp(vc.rms * amp * kEnergyScale, 0.f, 1.f);
    out.v[kLiveDamping] = vc.dampingShown;

    // One period of the loop, read back from where the current period began, so a steady
    // note draws the same shape every time.
    const DelayLine& line = lines_[lead][0];
    float period = vc.str[0].period;
    float back = vc.str[0].scopePhase;
    const float room = (float)(line.size() - 8);
    if (period + back > room) {
        back = 0.f;
        if (period > room) period = room;
    }
    for (int k = 0; k < 128; ++k) {
        const float d = 1.f + back + period * (1.f - (float)k * (1.f / 128.f));
        const int di = (int)d;
        const float f = d - (float)di;
        const float a = line.readInt(di), b = line.readInt(di + 1);
        out.scope[k] = clamp((a + (b - a) * f) * amp, -1.f, 1.f);
    }
}

}  // namespace nr
