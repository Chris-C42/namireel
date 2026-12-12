// SPDX-License-Identifier: GPL-3.0-or-later
#include "engines/mod/buoy.h"

#include <cmath>

#include "dsp/fastmath.h"

namespace nr {

namespace {

constexpr const char* kShapeLabels[5] = {"sine", "triangle", "ramp up", "ramp down", "square"};
constexpr float kMinRate = 0.02f, kMaxRate = 20.f;
constexpr float kMaxFade = 10.f;

constexpr PageInfo kPages[1] = {
    {"buoy",
     {param("rate", "rate", 0.5663f, kMinRate, kMaxRate, "hz", ParamCurve::Exp),   // 1 Hz
      selector("shape", "shape", 5, 0, kShapeLabels),
      param("phase", "phase", 0.f, 0.f, 360.f, "deg"),
      param("fade", "fade", 0.f, 0.f, kMaxFade, "s")},
     {selector("sync", "sync", modsrc::kSyncSteps, 0, modsrc::kSyncLabels),
      selector("trigger", "trigger", 2, 0, modsrc::kTriggerLabels),
      selector("polarity", "polarity", 2, 0, modsrc::kPolarityLabels),
      param("smooth", "smooth", 0.f, 0.f, 100.f, "%")}}};

constexpr ModuleInfo kInfo = {"nami.buoy", "Buoy", ModuleKind::Mod, 1, kPages,
                              "An LFO. Up and down, on time, all day."};

inline double frac(double x) { return x - (double)modsrc::floorI(x); }

// The integral of a shape from the start of its cycle to phase p (any p). Every shape averages
// to zero over a cycle, so this repeats every cycle too, and a window's average is the
// difference of two of these. Not used for the sine, which smooth leaves alone.
double shapeIntegral(int shape, double p) {
    p = frac(p);
    switch (shape) {
    case Buoy::kTriangle: {
        // The triangle is 4q - 1 then 3 - 4q, with q a quarter of a cycle on from p.
        double q = p + 0.25;
        if (q >= 1.0) q -= 1.0;
        return q <= 0.5 ? 2.0 * q * q - q : -2.0 * q * q + 3.0 * q - 1.0;
    }
    case Buoy::kRampUp: return p * p - p;
    case Buoy::kRampDown: return p - p * p;
    case Buoy::kSquare: return p < 0.5 ? p : 1.0 - p;
    default: return 0.0;
    }
}

}  // namespace

const ModuleInfo& Buoy::moduleInfo() { return kInfo; }
const ModuleInfo& Buoy::info() const { return kInfo; }

Buoy::Buoy() {
    ctl_.init(kInfo);
    prepare(kSampleRate);
}

void Buoy::prepare(double sampleRate) {
    const double sr = sampleRate > 1000.0 ? sampleRate : (double)kSampleRate;
    blockSeconds_ = (float)((double)kBlock / sr);
    reset();
}

void Buoy::reset() {
    phase_ = 0.0;
    rateHz_ = 1.0;
    sinceTrigger_ = 1e9;   // a fresh Buoy starts faded in
    wasPlaying_ = false;
    out_ = lagged_ = 0.f;
    fade_ = 1.f;
    shownPhase_ = 0.f;
    history_.clear();
}

void Buoy::setParam(int index, float value) { ctl_.set(index, value); }

float Buoy::shapeAt(int shape, float p) {
    switch (shape) {
    case kTriangle: {
        float f = p + 0.25f;
        if (f >= 1.f) f -= 1.f;
        return 1.f - 4.f * std::fabs(f - 0.5f);
    }
    case kRampUp: return 2.f * p - 1.f;
    case kRampDown: return 1.f - 2.f * p;
    case kSquare: return p < 0.5f ? 1.f : -1.f;
    default: return fastSin01(p);
    }
}

float Buoy::smoothShapeAt(int shape, float p, float smooth) {
    const double w = (double)clamp(smooth, 0.f, 1.f) * (double)kSmoothWidth;
    if (shape == kSine || shape < 0 || shape > kSquare || !(w > 1e-6)) return shapeAt(shape, p);
    // The shape averaged over a window w wide centred on p ...
    const double avg = (shapeIntegral(shape, (double)p + 0.5 * w) - shapeIntegral(shape, (double)p - 0.5 * w)) / w;
    // ... over the highest the average gets: a ramp's or a triangle's peak loses w of its height
    // (the line falls 2 a cycle and the window takes half of w on either side); a square's flat
    // tops are half a cycle long, so a window up to that wide still sits wholly on one.
    const double peak = shape == kSquare ? 1.0 : 1.0 - w;
    const double v = avg / peak;
    return (float)(v < -1.0 ? -1.0 : (v > 1.0 ? 1.0 : v));
}

float Buoy::tick(const ModInput& in) {
    const float* v = ctl_.v;
    const int sync = ctl_.step(kSync, modsrc::kSyncSteps);
    const bool key = ctl_.step(kTrigger, 2) == 1;
    const double beats = modsrc::kSyncBeats[sync];
    rateHz_ = sync ? modsrc::safeBpm(in.clock.bpm) / (60.0 * beats) : (double)expMap(kMinRate, kMaxRate, v[kRate]);

    // Restarts: a key (in key trigger), and the tape starting (for the fade).
    bool restart = false;
    if (key && in.keys > 0) {
        phase_ = 0.0;
        restart = true;
    }
    if (in.clock.playing && !wasPlaying_) restart = true;
    wasPlaying_ = in.clock.playing;
    if (restart) sinceTrigger_ = 0.0;

    // Synced and free-running with the tape playing: the phase is the tape's.
    const bool locked = sync > 0 && !key && in.clock.playing;
    if (locked) phase_ = frac(in.clock.beat / beats);

    const float offset = v[kPhase];
    float p = (float)frac(phase_ + (double)offset);
    if (p >= 1.f) p = 0.f;   // rounding of a value just under 1
    shownPhase_ = p;
    const bool unipolar = ctl_.step(kPolarity, 2) == 1;
    const int shape = ctl_.step(kShape, 5);
    // The sine's polynomial can round past 1.
    float x = clamp(v[kSmooth] > 0.f ? smoothShapeAt(shape, p, v[kSmooth]) : shapeAt(shape, p), -1.f, 1.f);
    if (unipolar) x = 0.5f * (x + 1.f);

    const float fadeTime = v[kFade] * kMaxFade;
    fade_ = fadeTime > 0.f ? (float)(sinceTrigger_ < (double)fadeTime ? sinceTrigger_ / (double)fadeTime : 1.0) : 1.f;
    x *= fade_;

    // Smooth used to be a lag here. The sum stays as it was with the lag wide open, so a tape
    // made before smooth changed sounds the same to the bit where smooth is 0.
    lagged_ += x - lagged_;
    out_ = clamp(lagged_, unipolar ? 0.f : -1.f, 1.f);

    // On to the next block.
    if (!locked) phase_ = frac(phase_ + rateHz_ * (double)blockSeconds_);
    if (sinceTrigger_ < 1e9) sinceTrigger_ += (double)blockSeconds_;
    history_.push(out_);
    return out_;
}

void Buoy::publish(LiveState& out) const {
    out.v[kLiveOut] = out_;
    out.v[kLivePhase] = shownPhase_;
    out.v[kLiveFade] = fade_;
    out.v[kLiveRate] = clamp((float)rateHz_ / 20.f, 0.f, 1.f);
    out.v[kLiveShape] = (float)ctl_.step(kShape, 5) * 0.25f;
    history_.copyTo(out.scope, out.v[15]);
    out.level = std::fabs(out_) < 1.f ? std::fabs(out_) : 1.f;
    out.voices = 0;
    out.lastNote = 0;
}

}  // namespace nr
