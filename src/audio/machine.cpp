// SPDX-License-Identifier: GPL-3.0-or-later
#include "audio/machine.h"

#include <cmath>
#include <cstring>

namespace nr {

namespace {

const MachineSpec kMachines[] = {
    {"nami.clean", "Clean", "Adds nothing and takes nothing away.",
     // record: drive, low cut, high cut, comp, bits, sample rate
     0.f, 0.f, 0.f, 0.f, 0, 0.f,
     // transport: wow depth, wow rate, flutter depth, flutter rate, drift, dropouts
     0.f, 0.f, 0.f, 0.f, 0.f, 0.f,
     // playback: high cut, hiss
     0.f, 0.f},
    {"nami.pocket", "Pocket", "A cassette multitrack that has been left in a warm car.",
     1.5f, 35.f, 12000.f, 0.3f, 0, 0.f,
     0.0035f, 0.6f, 0.0010f, 7.3f, 0.0015f, 0.15f,
     14000.f, 0.0006f},
    // The machines with a character of their own: each file in audio/machines/ says what its
    // stages do beyond these numbers. Their dropouts and high-frequency loss happen in that
    // live stage, on everything the machine plays, not in the per-track stages here.
    {"nami.worn", "Worn", "An open-reel deck that has seen better decades: soft, drifting, and given to dropouts.",
     2.2f, 25.f, 11000.f, 0.f, 0, 0.f,
     0.0016f, 0.5f, 0.0005f, 6.2f, 0.0035f, 0.f,
     0.f, 0.0005f, MachineKind::Worn, false},
    {"nami.memo", "Memo", "A pocket voice recorder on a microcassette: narrow, nasal, wobbly, and noisy.",
     2.6f, 150.f, 6500.f, 0.f, 0, 0.f,
     0.0065f, 1.2f, 0.0028f, 10.5f, 0.003f, 0.f,
     0.f, 0.0035f, MachineKind::Memo, true},
    {"nami.video", "Video", "The hi-fi sound track of a video recorder: clean, with a faint buzz and a slow drift.",
     1.15f, 18.f, 19000.f, 0.12f, 0, 0.f,
     0.f, 0.f, 0.00025f, 29.97f, 0.0007f, 0.f,
     0.f, 0.0005f, MachineKind::Video, true},
    {"nami.twelve", "Twelve", "An early 12-bit sampler: hard steps, no wobble, and grit that grows as the tape slows.",
     0.f, 0.f, 0.f, 0.f, 12, 26040.f,
     0.f, 0.f, 0.f, 0.f, 0.f, 0.f,
     0.f, 0.f, MachineKind::Twelve, false},
    {"nami.disc", "Disc", "A magneto-optical disc recorder: steady and clean, with a hint of its data compression.",
     0.f, 0.f, 0.f, 0.f, 0, 0.f,
     0.f, 0.f, 0.f, 0.f, 0.f, 0.f,
     0.f, 0.f, MachineKind::Disc, false},
};
const int kMachineCount = int(sizeof kMachines / sizeof kMachines[0]);

const float kTwoPi = 6.28318530718f;
const float kBlockSeconds = float(kBlock) / float(kSampleRate);

// A tanh-shaped curve from a rational approximation. It meets +-1 with zero slope at |x| = 3.
inline float softSat(float x) {
    if (x >= 3.f) return 1.f;
    if (x <= -3.f) return -1.f;
    const float x2 = x * x;
    return x * (27.f + x2) / (27.f + 9.f * x2);
}

inline float onePoleCoef(float hz) { return 1.f - std::exp(-kTwoPi * hz / float(kSampleRate)); }

// xorshift32: small, fast, and the same on every platform.
inline uint32_t nextRand(uint32_t& s) {
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    return s;
}
inline float randUnit(uint32_t& s) { return float(nextRand(s) >> 8) * (1.f / 16777216.f); }   // 0..1
inline float randBipolar(uint32_t& s) { return randUnit(s) * 2.f - 1.f; }                      // -1..1
inline uint32_t seedFrom(uint32_t seed, uint32_t salt) {
    uint32_t s = seed * 2654435761u + salt;
    if (s == 0) s = 0x6d2b79f5u;
    for (int i = 0; i < 4; ++i) nextRand(s);
    return s;
}

inline float wrapPhase(float p) { return p >= 1.f ? p - 1.f : p; }

}  // namespace

int machineCount() { return kMachineCount; }

const MachineSpec& machineAt(int index) {
    return kMachines[index < 0 ? 0 : (index >= kMachineCount ? kMachineCount - 1 : index)];
}

const MachineSpec* findMachine(const char* id) {
    if (!id) return nullptr;
    for (const MachineSpec& m : kMachines)
        if (std::strcmp(m.id, id) == 0) return &m;
    return nullptr;
}

// ---- the character amount ----

double bandAtCharacter(double hz, float amount, double open) {
    if (!(hz > 0.0) || !(amount > 0.f)) return 0.0;
    if (amount == 1.f) return hz;
    if (amount < 1.f) return hz * std::pow(open / hz, double(1.f - amount));
    // Past the machine's own: an octave further from where it opens for each 100 %.
    const double octaves = double(amount - 1.f);
    return open > hz ? hz * std::exp2(-octaves) : hz * std::exp2(octaves);
}

namespace {

// Level trims at 200 %, in dB, after the record stage and after the live stage: what keeps a
// machine turned up near its own level (measured on ordinary material by
// tests/audio/test_machine_character.cpp). Between 100 and 200 % they move in a straight line
// in dB; below 100 % the level falls naturally between the machine's own and clean's.
struct Trim {
    const char* id;
    float recDb, playDb;
};
const Trim kTrims[] = {
    {"nami.pocket", 2.0f, 0.f},   {"nami.worn", 2.9f, 0.f},     {"nami.memo", -3.7f, -3.3f},
    {"nami.video", 1.2f, 0.f},    {"nami.twelve", 0.5f, 0.f},   {"nami.disc", -1.0f, -0.45f},
};

float dbGain(float db) { return float(std::pow(10.0, double(db) / 20.0)); }

}  // namespace

MachineSpec withCharacter(const MachineSpec& spec, float amount) {
    if (!(amount == amount)) amount = 1.f;
    amount = clamp(amount, 0.f, 2.f);
    if (amount == 1.f) return spec;
    MachineSpec m = spec;
    m.character = amount;
    if (amount > 1.f) {
        for (const Trim& t : kTrims) {
            if (std::strcmp(t.id, spec.id) != 0) continue;
            m.recTrim = dbGain(t.recDb * (amount - 1.f));
            m.playTrim = dbGain(t.playDb * (amount - 1.f));
        }
    }
    const float top = 0.49f * float(kSampleRate);   // a band limit here or above is none
    // Record stage.
    m.recDrive = spec.recDrive * amount;
    m.recLowCutHz = spec.recLowCutHz * amount;
    m.recHighCutHz = float(bandAtCharacter(spec.recHighCutHz, amount, top));
    m.recComp = clamp(spec.recComp * amount, 0.f, 1.f);
    if (spec.recBits > 0 && amount > 0.f)
        m.recBits = clamp(int(std::lround(16.f - float(16 - spec.recBits) * amount)), 4, 16);
    else
        m.recBits = 0;
    m.recSampleRate = float(bandAtCharacter(spec.recSampleRate, amount, double(kSampleRate)));
    // Transport.
    m.wowDepth = spec.wowDepth * amount;
    m.flutterDepth = spec.flutterDepth * amount;
    m.drift = spec.drift * amount;
    m.dropouts = clamp(spec.dropouts * amount, 0.f, 1.f);
    // Playback.
    m.playHighCutHz = float(bandAtCharacter(spec.playHighCutHz, amount, top));
    m.hissLevel = spec.hissLevel * amount;
    return m;
}

// ---- record stage ----

TapeRecordStage::TapeRecordStage() {}

void TapeRecordStage::configure(const MachineSpec& spec) {
    drive_ = spec.recDrive > 0.f ? spec.recDrive : 0.f;
    invDrive_ = drive_ > 0.f ? 1.f / drive_ : 1.f;

    lowCut_ = spec.recLowCutHz > 0.f;
    hpCoef_ = lowCut_ ? onePoleCoef(spec.recLowCutHz) : 0.f;

    comp_ = spec.recComp > 0.f;
    compAmount_ = 0.8f * clamp(spec.recComp, 0.f, 1.f);
    envAttack_ = onePoleCoef(1.f / (kTwoPi * 0.005f));     // 5 ms
    envRelease_ = onePoleCoef(1.f / (kTwoPi * 0.120f));    // 120 ms

    quant_ = spec.recBits > 0 ? float(1 << (clamp(spec.recBits, 2, 16) - 1)) : 0.f;
    holdStep_ = (spec.recSampleRate > 0.f && spec.recSampleRate < float(kSampleRate))
                    ? spec.recSampleRate / float(kSampleRate) : 0.f;

    highCut_ = spec.recHighCutHz > 0.f && spec.recHighCutHz < 0.49f * float(kSampleRate);
    if (highCut_) {
        // Second-order Butterworth low-pass from the usual bilinear-transform formulas.
        const float w0 = kTwoPi * spec.recHighCutHz / float(kSampleRate);
        const float cs = std::cos(w0), sn = std::sin(w0);
        const float alpha = sn / (2.f * 0.70710678f);
        const float a0 = 1.f + alpha;
        b0_ = (1.f - cs) * 0.5f / a0;
        b1_ = (1.f - cs) / a0;
        b2_ = b0_;
        a1_ = -2.f * cs / a0;
        a2_ = (1.f - alpha) / a0;
    }

    generic_ = drive_ > 0.f || lowCut_ || comp_ || quant_ > 0.f || holdStep_ > 0.f || highCut_;

    // The machine's own steps around the generic ones, at the machine's character amount. At
    // none they are left out altogether (the disc's look-ahead too).
    const float amount = spec.character;
    kind_ = amount > 0.f ? spec.kind : MachineKind::Plain;
    switch (kind_) {
    case MachineKind::Worn: worn_.configure(amount); break;
    case MachineKind::Memo: memo_.configure(amount); break;
    case MachineKind::Twelve: twelve_.configure(amount); break;
    case MachineKind::Disc: disc_.configure(amount); break;
    default: break;
    }
    const bool own = kind_ == MachineKind::Worn || kind_ == MachineKind::Memo || kind_ == MachineKind::Twelve ||
                     kind_ == MachineKind::Disc;
    trim_ = spec.recTrim > 0.f ? spec.recTrim : 1.f;
    active_ = generic_ || own || trim_ != 1.f;
    reset();
}

void TapeRecordStage::reset() {
    hp_[0] = hp_[1] = 0.f;
    env_ = 0.f;
    holdPhase_ = 1.f;
    held_[0] = held_[1] = 0.f;
    z1_[0] = z1_[1] = z2_[0] = z2_[1] = 0.f;
    switch (kind_) {
    case MachineKind::Worn: worn_.reset(); break;
    case MachineKind::Memo: memo_.reset(); break;
    case MachineKind::Twelve: twelve_.reset(); break;
    case MachineKind::Disc: disc_.reset(); break;
    default: break;
    }
}

void TapeRecordStage::process(float* left, float* right, int frames) {
    if (!active_) return;
    switch (kind_) {
    case MachineKind::Worn: worn_.pre(left, right, frames); break;
    case MachineKind::Memo: memo_.pre(left, right, frames); break;
    case MachineKind::Twelve: twelve_.pre(left, right, frames); break;
    default: break;
    }
    if (generic_) processGeneric(left, right, frames);
    switch (kind_) {
    case MachineKind::Worn: worn_.post(left, right, frames); break;
    case MachineKind::Memo: memo_.post(left, right, frames); break;
    case MachineKind::Disc: disc_.process(left, right, frames); break;
    default: break;
    }
    if (trim_ != 1.f) {
        for (int i = 0; i < frames; ++i) {
            left[i] *= trim_;
            right[i] *= trim_;
        }
    }
}

void TapeRecordStage::processGeneric(float* left, float* right, int frames) {
    for (int i = 0; i < frames; ++i) {
        float x[2] = {left[i], right[i]};

        if (lowCut_) {
            for (int c = 0; c < 2; ++c) {
                hp_[c] += hpCoef_ * (x[c] - hp_[c]);
                x[c] -= hp_[c];
            }
        }
        if (comp_) {
            const float al = std::fabs(x[0]), ar = std::fabs(x[1]);
            const float peak = al > ar ? al : ar;
            env_ += (peak > env_ ? envAttack_ : envRelease_) * (peak - env_);
            const float g = 1.f / (1.f + compAmount_ * env_);
            x[0] *= g;
            x[1] *= g;
        }
        if (drive_ > 0.f) {
            x[0] = softSat(x[0] * drive_) * invDrive_;
            x[1] = softSat(x[1] * drive_) * invDrive_;
        }
        if (holdStep_ > 0.f) {
            holdPhase_ += holdStep_;
            if (holdPhase_ >= 1.f) {
                holdPhase_ -= 1.f;
                held_[0] = x[0];
                held_[1] = x[1];
            }
            x[0] = held_[0];
            x[1] = held_[1];
        }
        if (quant_ > 0.f) {
            x[0] = std::floor(x[0] * quant_ + 0.5f) / quant_;
            x[1] = std::floor(x[1] * quant_ + 0.5f) / quant_;
        }
        if (highCut_) {
            for (int c = 0; c < 2; ++c) {
                const float y = b0_ * x[c] + z1_[c];
                z1_[c] = b1_ * x[c] - a1_ * y + z2_[c];
                z2_[c] = b2_ * x[c] - a2_ * y;
                x[c] = y;
            }
        }
        left[i] = x[0];
        right[i] = x[1];
    }
}

// ---- transport ----

TapeWobble::TapeWobble() {}

void TapeWobble::configure(const MachineSpec& spec, bool glide) {
    // A glide starts from what the last machine's transport was doing.
    glideLeft_ = glide ? kGlideBlocks : 0;
    glideDev_ = lastDev_;
    glideGain_ = gainOut_;
    // The same machine at another character amount, on a running tape: the transport keeps its
    // place and only its depths change (and the glide smooths the step), through the reset
    // that the renderer makes after this as well.
    const bool same = glide && machine_ && std::strcmp(machine_, spec.id) == 0 && active_;
    machine_ = spec.id;
    wowDepth_ = spec.wowDepth > 0.f ? spec.wowDepth : 0.f;
    wowInc_ = spec.wowRateHz * kBlockSeconds;
    flutterDepth_ = spec.flutterDepth > 0.f ? spec.flutterDepth : 0.f;
    flutterInc_ = spec.flutterRateHz * kBlockSeconds;
    driftDepth_ = spec.drift > 0.f ? spec.drift : 0.f;
    dropouts_ = clamp(spec.dropouts, 0.f, 1.f);
    active_ = wowDepth_ > 0.f || flutterDepth_ > 0.f || driftDepth_ > 0.f || dropouts_ > 0.f;
    if (same && active_) {
        keepPlace_ = true;
        return;
    }
    keepPlace_ = false;
    reset(1);
}

void TapeWobble::reset(uint32_t seed) {
    if (keepPlace_) {
        keepPlace_ = false;
        return;
    }
    rng_ = seedFrom(seed, 0x77a9e5u);
    wowPhase_ = flutterPhase_ = flutterPhase2_ = 0.f;
    wander_ = wanderTarget_ = 0.f;
    wanderLeft_ = 0;
    drift_ = driftTarget_ = 0.f;
    driftLeft_ = 0;
    dropGain_ = dropTarget_ = 1.f;
    dropLeft_ = 0;
    if (active_) {
        // Start each part somewhere in its cycle so a tape does not always open on a rising wow.
        wowPhase_ = randUnit(rng_);
        flutterPhase_ = randUnit(rng_);
        flutterPhase2_ = randUnit(rng_);
        drift_ = 0.5f * randBipolar(rng_);
        driftTarget_ = drift_;
    }
    if (glideLeft_ == 0) gainOut_ = dropGain_;
}

float TapeWobble::next() {
    float dev = active_ ? step() : 0.f;
    float gain = dropGain_;
    if (glideLeft_ > 0) {
        const float k = float(glideLeft_) / float(kGlideBlocks);
        dev += (glideDev_ - dev) * k;
        gain += (glideGain_ - gain) * k;
        --glideLeft_;
    }
    lastDev_ = dev;
    gainOut_ = gain;
    return dev;
}

float TapeWobble::step() {
    // Wow: a slow sine whose own speed wanders, so it never settles into a plain vibrato.
    if (--wanderLeft_ <= 0) {
        wanderTarget_ = randBipolar(rng_);
        wanderLeft_ = 150 + int(nextRand(rng_) & 255u);        // every 0.2 to 0.5 s
    }
    wander_ += (wanderTarget_ - wander_) * 0.01f;
    wowPhase_ = wrapPhase(wowPhase_ + wowInc_ * (1.f + 0.25f * wander_));

    // Flutter: two faster sines at an awkward ratio.
    flutterPhase_ = wrapPhase(flutterPhase_ + flutterInc_);
    flutterPhase2_ = wrapPhase(flutterPhase2_ + flutterInc_ * 1.71f);

    // Drift: a very slow slide between random speeds.
    if (--driftLeft_ <= 0) {
        driftTarget_ = randBipolar(rng_);
        driftLeft_ = 1500 + int(nextRand(rng_) & 2047u);       // every 2 to 5 s
    }
    drift_ += (driftTarget_ - drift_) * 0.0008f;

    // Dropouts: now and then the level dips for a few hundredths of a second.
    if (dropouts_ > 0.f) {
        if (dropLeft_ > 0) {
            if (--dropLeft_ == 0) dropTarget_ = 1.f;
        } else if (randUnit(rng_) < dropouts_ * 0.0006f) {
            dropTarget_ = 1.f - dropouts_ * (0.3f + 0.7f * randUnit(rng_));
            dropLeft_ = 15 + int(nextRand(rng_) % 45u);        // 20 to 80 ms
        }
        dropGain_ += (dropTarget_ - dropGain_) * 0.2f;
    }

    float dev = driftDepth_ * drift_;
    if (wowDepth_ > 0.f) dev += wowDepth_ * std::sin(kTwoPi * wowPhase_);
    if (flutterDepth_ > 0.f)
        dev += flutterDepth_ * (0.7f * std::sin(kTwoPi * flutterPhase_) + 0.3f * std::sin(kTwoPi * flutterPhase2_));
    return dev;
}

// ---- playback ----

namespace {
float playbackCoef(const MachineSpec& spec) {
    return (spec.playHighCutHz > 0.f && spec.playHighCutHz < 0.49f * float(kSampleRate))
               ? onePoleCoef(spec.playHighCutHz) : 0.f;
}
}  // namespace

void TapePlaybackStage::configure(const MachineSpec& spec) {
    coef_ = playbackCoef(spec);
    glideLeft_ = 0;
    reset();
}

void TapePlaybackStage::retune(const MachineSpec& spec) {
    // A coefficient of 1 lets the input through as it is, which is what "off" sounds like; the
    // glide runs between the two in those terms and lands on the new value at the end.
    glideTarget_ = playbackCoef(spec);
    glideFrom_ = coef_ > 0.f ? coef_ : 1.f;
    glideTo_ = glideTarget_ > 0.f ? glideTarget_ : 1.f;
    glideLeft_ = TapeWobble::kGlideBlocks;
    coef_ = glideFrom_;
}

void TapePlaybackStage::reset() { state_[0] = state_[1] = 0.f; }

void TapePlaybackStage::process(float* left, float* right, int frames) {
    if (glideLeft_ > 0) {
        --glideLeft_;
        coef_ = glideLeft_ == 0 ? glideTarget_
                                : glideTo_ + (glideFrom_ - glideTo_) * (float(glideLeft_) / float(TapeWobble::kGlideBlocks));
    }
    if (coef_ <= 0.f) return;
    float l = state_[0], r = state_[1];
    for (int i = 0; i < frames; ++i) {
        l += coef_ * (left[i] - l);
        r += coef_ * (right[i] - r);
        left[i] = l;
        right[i] = r;
    }
    // Stop the filter from idling on vanishingly small numbers.
    state_[0] = std::fabs(l) < 1e-20f ? 0.f : l;
    state_[1] = std::fabs(r) < 1e-20f ? 0.f : r;
}

void TapeHiss::configure(const MachineSpec& spec) {
    // White noise in -1..1 has an RMS of 0.577; the tilt below raises it by sqrt(1.36). A machine
    // whose live stage makes its own noise has none here.
    level_ = spec.hissLevel > 0.f && !spec.ownNoise ? spec.hissLevel / 0.673f : 0.f;
    reset(1);
}

void TapeHiss::reset(uint32_t seed) {
    rng_ = seedFrom(seed, 0x51ed27u);
    last_[0] = last_[1] = 0.f;
}

void TapeHiss::process(float* left, float* right, int frames, float gainFrom, float gainTo) {
    if (level_ <= 0.f || (gainFrom <= 0.f && gainTo <= 0.f) || frames <= 0) return;
    const float g0 = gainFrom * level_;
    const float dg = (gainTo - gainFrom) * level_ / float(frames);
    uint32_t s = rng_;
    float pl = last_[0], pr = last_[1];
    for (int i = 0; i < frames; ++i) {
        const float g = g0 + dg * float(i);
        const float wl = float(int32_t(nextRand(s))) * (1.f / 2147483648.f);
        const float wr = float(int32_t(nextRand(s))) * (1.f / 2147483648.f);
        // Take away some of the previous sample: tape hiss leans towards the top end.
        left[i] += (wl - 0.6f * pl) * g;
        right[i] += (wr - 0.6f * pr) * g;
        pl = wl;
        pr = wr;
    }
    rng_ = s;
    last_[0] = pl;
    last_[1] = pr;
}

}  // namespace nr
