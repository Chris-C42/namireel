// SPDX-License-Identifier: GPL-3.0-or-later
#include "engines/tide.h"

#include <cmath>

#include "dsp/fastmath.h"

namespace nr {

namespace {

constexpr PageInfo kTidePages[2] = {
    {"engine",
     {param("shape", "shape", 0.38f, 0.f, 100.f, "%"),
      param("cutoff", "cutoff", 0.55f, 40.f, 18000.f, "hz", ParamCurve::Exp),
      param("resonance", "resonance", 0.25f, 0.f, 100.f, "%"),
      param("sweep", "sweep", 0.45f, 0.f, 100.f, "%")},
     {param("detune", "detune", 0.3f, 0.f, 100.f, "%"),
      param("sub", "sub", 0.3f, 0.f, 100.f, "%"),
      param("contour", "contour", 0.45f, 20.f, 6000.f, "ms", ParamCurve::Exp),
      param("drive", "drive", 0.25f, 0.f, 100.f, "%")}},
    kAmpPage};

constexpr ModuleInfo kTideInfo = {"nami.tide", "Tide", ModuleKind::Synth, 2, kTidePages,
                                  "Two oscillators and a ladder filter. Comes in, goes out."};

constexpr float kCutoffLoHz = 40.f;
constexpr float kCutoffOctaves = 8.813781f;  // log2(18000 / 40): the cutoff control's span
constexpr float kKeyTrack = 0.5f;            // octaves of cutoff per octave of pitch, around middle C
constexpr float kSweepOctaves = 6.5f;        // the filter envelope's reach at full sweep
constexpr float kModOctaves = 1.5f;          // how far full modulation opens the filter
constexpr float kVibratoHz = 5.6f;
constexpr float kVibratoSemitones = 0.35f;   // vibrato depth at full modulation
constexpr float kFilterAttackSec = 0.002f;
constexpr float kNoiseLevel = 0.012f;
constexpr float kNarrowWidth = 0.09f;        // the pulse at the top of the shape control
constexpr float kNarrowGain = 1.15f;         // and its level, relative to the saw
constexpr float kLevelTrim = 1.f;
constexpr float kMaxIncrement = 0.45f;       // oscillators stop short of Nyquist

// The detune control as a fine spread in cents plus a coarse interval in semitones.
// Up to 0.70 it only spreads the two oscillators, slowly at first. Then it slides the
// second one up to a fifth, rests there (0.78..0.88), slides on to an octave, and rests
// there from 0.95. On the rests a few cents of spread remain so the interval still moves.
void detuneCurve(float v, float& cents, float& interval) {
    if (v <= 0.70f) {
        const float t = v * (1.f / 0.70f);
        cents = 45.f * t * t;
        interval = 0.f;
        return;
    }
    if (v <= 0.88f) {
        float t = clamp((v - 0.70f) * (1.f / 0.08f), 0.f, 1.f);
        t = t * t * (3.f - 2.f * t);
        cents = lerp(45.f, 5.f, t);
        interval = 7.f * t;
        return;
    }
    float t = clamp((v - 0.88f) * (1.f / 0.07f), 0.f, 1.f);
    t = t * t * (3.f - 2.f * t);
    cents = 5.f;
    interval = lerp(7.f, 12.f, t);
}

}  // namespace

const ModuleInfo& Tide::moduleInfo() { return kTideInfo; }

Tide::Tide() : PolySynth(kTideInfo) {
    setSmoothed(kContour, false);  // a time: read as a coefficient
    for (float& s : scope_) s = 0.f;
    prepare(kSampleRate);
}

void Tide::onPrepare() { contourValue_ = shapeValue_ = detuneValue_ = driveValue_ = -1.f; }

void Tide::onReset() {
    for (int v = 0; v < kSynthVoices; ++v) {
        Voice& vc = voices_[v];
        vc = Voice();
        vc.noise.seed(0x6d2b79f5u + 0x9e3779b9u * (uint32_t)(v + 1));
    }
    vibratoPhase_ = 0.f;
    vibratoRatio_ = 1.f;
    for (float& s : scope_) s = 0.f;
    scopePos_ = 0;
    scopeVoice_ = -1;
}

void Tide::onControl(const HostClock&) {
    // Most control periods nothing has moved, so each group is worked out only on a change.

    // Shape. One control walks through four waves; the gains keep the loudness even along
    // the way. Both oscillators are mixed at half level.
    //   0 .. 1/3    triangle fades into saw (the triangle is read a quarter cycle late so
    //               the two fundamentals line up and the blend never thins out)
    //   1/3 .. 2/3  a second saw, half a cycle on, is taken away: saw becomes square
    //   2/3 .. 1    that second saw moves closer: the square narrows to a thin pulse
    const float shape = value(kShape);
    if (shape != shapeValue_) {
        shapeValue_ = shape;
        if (shape < 1.f / 3.f) {
            const float t = shape * 3.f;
            triGain_ = 0.5f * 1.15f * (1.f - t);
            sawGain_ = 0.5f * t;
            saw2Gain_ = 0.f;
            width_ = 0.5f;
        } else if (shape < 2.f / 3.f) {
            const float t = shape * 3.f - 1.f;
            const float g = 0.5f * lerp(1.f, 0.62f, t);
            triGain_ = 0.f;
            sawGain_ = g;
            saw2Gain_ = g * t;
            width_ = 0.5f;
        } else {
            const float t = shape * 3.f - 2.f;
            // A thin pulse has little energy for its height; it is made up late in the travel.
            const float g = 0.5f * (0.62f + (kNarrowGain - 0.62f) * t * t);
            triGain_ = 0.f;
            sawGain_ = saw2Gain_ = g;
            width_ = lerp(0.5f, kNarrowWidth, t);
        }
    }

    // Detune: half the spread down on the first oscillator, half up (plus any interval) on
    // the second, so the pitch stays centred.
    if (value(kDetune) != detuneValue_) {
        detuneValue_ = value(kDetune);
        float cents, interval;
        detuneCurve(detuneValue_, cents, interval);
        ratio1_ = semitonesToRatio(-cents * 0.005f);
        ratio2_ = semitonesToRatio(interval + cents * 0.005f);
    }

    subGain_ = 0.85f * value(kSub);
    noiseGain_ = kNoiseLevel;

    // Drive runs from half to about 5.7 times the mix into the filter's clipper; the level
    // coming out is trimmed by the square root so loudness stays put while the tone thickens.
    if (value(kDrive) != driveValue_) {
        driveValue_ = value(kDrive);
        drive_ = 0.5f * fastExp2(3.5f * driveValue_);
        makeup_ = kLevelTrim / std::sqrt(drive_);
    }

    resonance_ = value(kResonance);
    baseOctaves_ = value(kCutoff) * kCutoffOctaves;
    sweepOctaves_ = value(kSweep) * kSweepOctaves;

    // Filter envelope: a quick rise, then a fall to nothing in the contour time (the same
    // time after note-off). It is stepped once per control period.
    if (value(kContour) != contourValue_) {
        contourValue_ = value(kContour);
        const ParamInfo& p = kTidePages[0].alt[2];
        const float seconds = expMap(p.lo, p.hi, contourValue_) * 0.001f;
        filterShape_.set(kFilterAttackSec, seconds, 0.f, seconds, sampleRate() / (float)kControlPeriod);
    }

    // Performance modulation: opens the filter and brings in vibrato, the same on every voice.
    const float m = mod();
    modOctaves_ = m * kModOctaves;
    vibratoPhase_ += kVibratoHz * (float)kControlPeriod / sampleRate();
    if (vibratoPhase_ >= 1.f) vibratoPhase_ -= 1.f;
    vibratoRatio_ = m > 0.f ? semitonesToRatio(m * kVibratoSemitones * fastSin01(vibratoPhase_)) : 1.f;

    scopeVoice_ = leadVoice();
}

void Tide::setPitch(Voice& vc, const VoicePitch& pitch, bool ramp) {
    const float base = pitch.freq * vibratoRatio_ / sampleRate();
    const float t1 = clamp(base * ratio1_, 0.f, kMaxIncrement);
    const float t2 = clamp(base * ratio2_, 0.f, kMaxIncrement);
    const float ts = clamp(base * 0.5f, 0.f, kMaxIncrement);
    if (ramp) {
        const float inv = 1.f / (float)kControlPeriod;
        vc.step1 = (t1 - vc.inc1) * inv;
        vc.step2 = (t2 - vc.inc2) * inv;
        vc.stepSub = (ts - vc.incSub) * inv;
    } else {
        vc.inc1 = t1;
        vc.inc2 = t2;
        vc.incSub = ts;
        vc.step1 = vc.step2 = vc.stepSub = 0.f;
    }
}

void Tide::setFilter(Voice& vc, const VoicePitch& pitch, bool ramp) {
    // Cutoff in octaves above 40 Hz: the control, half key tracking, the envelope, and mod.
    float octaves = baseOctaves_ + kKeyTrack * (pitch.note - 60.f) * (1.f / 12.f) +
                    sweepOctaves_ * vc.filterEnvLevel + modOctaves_;
    vc.cutoffNorm = clamp(octaves * (1.f / kCutoffOctaves), 0.f, 1.f);
    octaves = clamp(octaves, -1.f, 9.2f);
    const float hz = kCutoffLoHz * fastExp2(octaves);
    vc.filter.setDrive(drive_);
    if (ramp) vc.filter.glideTo(hz, resonance_, sampleRate(), kControlPeriod);
    else vc.filter.set(hz, resonance_, sampleRate());
}

void Tide::voiceStart(int v, const VoicePitch& pitch, bool fromSilence) {
    Voice& vc = voices_[v];
    if (fromSilence) {
        // Every note from silence starts the same way: both waves at a zero crossing.
        vc.phase1 = vc.phase2 = 0.5f;
        vc.phaseSub = 0.f;
        vc.filter.reset();
        vc.filterEnv.reset();
        vc.filterEnvLevel = 0.f;
    }
    vc.filterEnv.gateOn();
    setPitch(vc, pitch, false);
    setFilter(vc, pitch, false);
    vc.fresh = true;
}

void Tide::voiceRelease(int v) { voices_[v].filterEnv.gateOff(); }

void Tide::voiceControl(int v, const VoicePitch& pitch) {
    Voice& vc = voices_[v];
    vc.filterEnvLevel = vc.filterEnv.next(filterShape_);
    const bool ramp = !vc.fresh;
    vc.fresh = false;
    setPitch(vc, pitch, ramp);
    setFilter(vc, pitch, ramp);
}

void Tide::voiceRender(int v, float* out, int n) {
    Voice& vc = voices_[v];
    // Work on copies so the compiler can keep the state in registers.
    float p1 = vc.phase1, p2 = vc.phase2, ps = vc.phaseSub;
    float i1 = vc.inc1, i2 = vc.inc2, is = vc.incSub;
    const float d1 = vc.step1, d2 = vc.step2, ds = vc.stepSub;
    Ladder filter = vc.filter;
    Noise noise = vc.noise;
    const float subGain = subGain_, noiseGain = noiseGain_, makeup = makeup_;

    if (triGain_ > 0.f) {
        const float gT = triGain_, gS = sawGain_;
        for (int i = 0; i < n; ++i) {
            float t = p1 + 0.75f;
            if (t >= 1.f) t -= 1.f;
            float x = gT * blampTriangle(t, i1) + gS * blepSaw(p1, i1);
            t = p2 + 0.75f;
            if (t >= 1.f) t -= 1.f;
            x += gT * blampTriangle(t, i2) + gS * blepSaw(p2, i2);
            x += subGain * fastSin01(ps) + noiseGain * noise.next();
            out[i] = filter.process(x) * makeup;
            p1 += i1;
            if (p1 >= 1.f) p1 -= 1.f;
            p2 += i2;
            if (p2 >= 1.f) p2 -= 1.f;
            ps += is;
            if (ps >= 1.f) ps -= 1.f;
            i1 += d1;
            i2 += d2;
            is += ds;
        }
    } else {
        const float gS = sawGain_, gP = saw2Gain_, w = width_;
        for (int i = 0; i < n; ++i) {
            float t = p1 + w;
            if (t >= 1.f) t -= 1.f;
            float x = gS * blepSaw(p1, i1) - gP * blepSaw(t, i1);
            t = p2 + w;
            if (t >= 1.f) t -= 1.f;
            x += gS * blepSaw(p2, i2) - gP * blepSaw(t, i2);
            x += subGain * fastSin01(ps) + noiseGain * noise.next();
            out[i] = filter.process(x) * makeup;
            p1 += i1;
            if (p1 >= 1.f) p1 -= 1.f;
            p2 += i2;
            if (p2 >= 1.f) p2 -= 1.f;
            ps += is;
            if (ps >= 1.f) ps -= 1.f;
            i1 += d1;
            i2 += d2;
            is += ds;
        }
    }

    vc.phase1 = p1;
    vc.phase2 = p2;
    vc.phaseSub = ps;
    vc.inc1 = i1;
    vc.inc2 = i2;
    vc.incSub = is;
    vc.filter = filter;
    vc.noise = noise;

    if (v == scopeVoice_) {
        for (int i = 0; i < n; ++i) scope_[(scopePos_ + (uint32_t)i) & (kScopeRing - 1)] = out[i];
        scopePos_ += (uint32_t)n;
    }
}

void Tide::publish(LiveState& out) const {
    PolySynth::publish(out);
    out.v[kLiveResonance] = value(kResonance);
    out.v[kLiveShape] = value(kShape);

    const int lead = scopeVoice_;
    if (lead < 0 || !voiceActive(lead)) {
        out.v[kLiveCutoff] = value(kCutoff);
        out.v[kLiveFilterEnv] = 0.f;
        for (float& s : out.scope) s = 0.f;
        return;
    }
    const Voice& vc = voices_[lead];
    out.v[kLiveCutoff] = vc.cutoffNorm;
    out.v[kLiveFilterEnv] = vc.filterEnvLevel;

    // The last whole cycle at the note's pitch, read back from the ring and resampled to
    // 128 points. The sub oscillator keeps time: it runs at half the pitch, so its phase
    // crosses 0 at the start of every second cycle, and always showing one of those keeps
    // the picture still even with the sub mixed in. (Detuned oscillators drift against it,
    // which is the beating you hear.) A cycle too long for the ring, below about 36 Hz, is
    // shown as the ring's newest stretch instead.
    const float incSub = vc.incSub > 1e-6f ? vc.incSub : 1e-6f;
    float period = 0.5f / incSub;
    float back = (vc.phaseSub >= 0.5f ? vc.phaseSub - 0.5f : vc.phaseSub + 0.5f) / incSub;
    const float room = (float)(kScopeRing - 8);
    if (period + back > room) {
        back = 0.f;
        if (period > room) period = room;
    }
    const float start = (float)(scopePos_ & (kScopeRing - 1)) + (float)(2 * kScopeRing) - back - period;
    const float step = period * (1.f / 128.f);
    const float gain = voiceLevel(lead);
    for (int k = 0; k < 128; ++k) {
        const float pos = start + step * (float)k;
        const int i = (int)pos;
        const float f = pos - (float)i;
        const float a = scope_[i & (kScopeRing - 1)], b = scope_[(i + 1) & (kScopeRing - 1)];
        out.scope[k] = clamp((a + (b - a) * f) * gain, -1.f, 1.f);
    }
}

}  // namespace nr
