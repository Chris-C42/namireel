// SPDX-License-Identifier: GPL-3.0-or-later
#include "engines/mod/wake.h"

#include <cmath>

#include "dsp/fastmath.h"

namespace nr {

namespace {

constexpr const char* kListenLabels[2] = {"pre fx", "post fx"};
constexpr const char* kModeLabels[2] = {"follow", "gate"};
constexpr float kMinAttack = 0.5f, kMaxAttack = 500.f;     // ms
constexpr float kMinRelease = 10.f, kMaxRelease = 5000.f;  // ms
constexpr float kMinGain = -12.f, kMaxGain = 36.f;         // dB
constexpr float kMinFloor = -72.f, kMaxFloor = -12.f;      // dBFS
constexpr float kMaxHold = 500.f;                          // ms

constexpr PageInfo kPages[1] = {
    {"wake",
     {param("attack", "attack", 0.4337f, kMinAttack, kMaxAttack, "ms", ParamCurve::Exp),      // 10 ms
      param("release", "release", 0.4821f, kMinRelease, kMaxRelease, "ms", ParamCurve::Exp),  // 200 ms
      param("gain", "gain", 0.25f, kMinGain, kMaxGain, "db"),                                // 0 dB
      param("floor", "floor", 0.4f, kMinFloor, kMaxFloor, "db")},                            // -48 dBFS
     {selector("listen", "listen", 2, 0, kListenLabels),
      param("hold", "hold", 0.f, 0.f, kMaxHold, "ms"),
      selector("polarity", "polarity", 2, 1, modsrc::kPolarityLabels),
      selector("mode", "mode", 2, 0, kModeLabels)}}};

constexpr ModuleInfo kInfo = {"nami.wake", "Wake", ModuleKind::Mod, 1, kPages,
                              "Follows the track's loudness. Loud playing, big wake."};

}  // namespace

const ModuleInfo& Wake::moduleInfo() { return kInfo; }
const ModuleInfo& Wake::info() const { return kInfo; }

Wake::Wake() {
    ctl_.init(kInfo);
    prepare(kSampleRate);
}

void Wake::prepare(double sampleRate) {
    const double sr = sampleRate > 1000.0 ? sampleRate : (double)kSampleRate;
    blockSeconds_ = (float)((double)kBlock / sr);
    attackFor_ = releaseFor_ = -1.f;
    reset();
}

void Wake::reset() {
    env_ = reading_ = out_ = 0.f;
    holdLeft_ = 0.f;
    history_.clear();
}

void Wake::setParam(int index, float value) { ctl_.set(index, value); }

void Wake::updateTimes() {
    if (ctl_.v[kAttack] != attackFor_) {
        attackFor_ = ctl_.v[kAttack];
        attackCoef_ = modsrc::blockCoef(0.001f * expMap(kMinAttack, kMaxAttack, attackFor_), blockSeconds_);
    }
    if (ctl_.v[kRelease] != releaseFor_) {
        releaseFor_ = ctl_.v[kRelease];
        releaseCoef_ = modsrc::blockCoef(0.001f * expMap(kMinRelease, kMaxRelease, releaseFor_), blockSeconds_);
    }
}

float Wake::tick(const ModInput& in) {
    updateTimes();
    const float* v = ctl_.v;
    const float level = ctl_.step(kListen, 2) == 1 ? in.levelPost : in.levelPre;
    const float floorDb = lerp(kMinFloor, kMaxFloor, v[kFloor]);
    const float db = (level >= 0.f ? gainToDb(level) : -600.f) + lerp(kMinGain, kMaxGain, v[kGain]);
    if (ctl_.step(kMode, 2) == 1) reading_ = db > floorDb ? 1.f : 0.f;
    else reading_ = clamp((db - floorDb) / -floorDb, 0.f, 1.f);

    if (reading_ >= env_) {
        // Rising, or level with the envelope: the hold starts again from here.
        env_ += attackCoef_ * (reading_ - env_);
        holdLeft_ = 0.001f * kMaxHold * v[kHold];
    } else if (holdLeft_ > 0.f) {
        holdLeft_ -= blockSeconds_;
    } else {
        env_ += releaseCoef_ * (reading_ - env_);
    }
    if (!(env_ >= 0.f)) env_ = 0.f;   // also catches NaN
    if (env_ > 1.f) env_ = 1.f;
    out_ = ctl_.step(kPolarity, 2) == 1 ? env_ : 2.f * env_ - 1.f;
    history_.push(out_);
    return out_;
}

void Wake::publish(LiveState& out) const {
    out.v[kLiveOut] = out_;
    out.v[kLiveReading] = reading_;
    out.v[kLiveEnvelope] = env_;
    out.v[kLiveHolding] = holdLeft_ > 0.f ? 1.f : 0.f;
    history_.copyTo(out.scope, out.v[15]);
    out.level = env_;
    out.voices = 0;
    out.lastNote = 0;
}

}  // namespace nr
