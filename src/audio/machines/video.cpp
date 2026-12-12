// SPDX-License-Identifier: GPL-3.0-or-later
#include "audio/machines/video.h"

namespace nr {
namespace machines {

namespace {

const double kFieldHz = 59.94;                 // NTSC fields; the drum's heads swap once a field
const float kFieldStep = float(kFieldHz / double(kSampleRate));
const float kBurstDecay = 0.99f;               // each switch rings for about 2 ms
const double kBuzzDcHz = 120.0;                // the burst's thump taken out: what is left buzzes
const double kNoiseSoftHz = 5000.0;            // a soft floor: little hiss at the top
// In silence, over a minute, the buzz makes 30 % of the noise floor's RMS and the noise the
// rest (95 %). The buzz is peaky (its peaks are six times its RMS), and a small share keeps the
// floor's peaks under six times its RMS, where an export decides its tail has ended.
// The shares divide by each part's own RMS: the ringing burst train with its thump taken out,
// 0.155 (times 0.90 for the tracking's average pull), and the softened noise in silence,
// 0.325 times the breathing floor of 0.35.
const float kBuzzShare = 0.30f / (0.155f * 0.904f);
const float kNoiseShare = 0.954f / (0.3246f * 0.35f);
const float kSag = 0.035f;                     // level lost when the tracking is far off (0.3 dB)
const int kTrackMinBlocks = 1500, kTrackSpread = 3000;   // 2 to 6 s between new targets
const float kTrackGlide = 0.0015f;             // per block: about a second to get there
const float kBreathFloor = 0.35f;              // the noise in silence, against loud passages

}  // namespace

void VideoPlay::configure(float noiseRms, float amount) {
    buzzDc_.setCutoff(kBuzzDcHz);
    noiseSoft_.setCutoff(kNoiseSoftHz);
    setCharacter(noiseRms, amount);
    clear();
    track_ = 0.f;
    reset(1);
}

void VideoPlay::setCharacter(float noiseRms, float amount) {
    // The buzz and the noise follow the hiss (noiseRms is already scaled); the tracking's sag
    // scales with the amount.
    level_ = noiseRms > 0.f ? noiseRms : 0.f;
    sag_ = kSag * amount;
}

void VideoPlay::reset(uint32_t seed) {
    rng_.seed(seed, 0x51deu);
    phase_ = 0.f;
    trackTarget_ = rng_.unit() * rng_.unit();   // mostly near the middle of the track
    trackLeft_ = kTrackMinBlocks + int(rng_.bits() % uint32_t(kTrackSpread));
}

void VideoPlay::clear() {
    buzzDc_.clear();
    noiseSoft_.clear();
    burst_ = 0.f;
    programme_ = 0.f;
}

void VideoPlay::process(float* l, float* r, int n, const PlayClock& clock) {
    const bool running = clock.run0 > 0.f || clock.run1 > 0.f;

    // The tracking wanders only while the tape moves.
    if (running) {
        if (--trackLeft_ <= 0) {
            trackTarget_ = rng_.unit() * rng_.unit();
            trackLeft_ = kTrackMinBlocks + int(rng_.bits() % uint32_t(kTrackSpread));
        }
        track_ += (trackTarget_ - track_) * kTrackGlide;
    }

    // The music's level over the last block, for the noise reduction's breathing.
    float peak = 0.f;
    for (int i = 0; i < n; ++i) {
        const float a = std::fabs(l[i]) > std::fabs(r[i]) ? std::fabs(l[i]) : std::fabs(r[i]);
        peak = a > peak ? a : peak;
    }
    programme_ += (peak - programme_) * (peak > programme_ ? 0.5f : 0.05f);
    const float breath = kBreathFloor + (1.f - kBreathFloor) * (programme_ > 0.25f ? 1.f : programme_ * 4.f);

    const float sag = 1.f - sag_ * track_;
    const float buzzAmt = level_ * kBuzzShare * (0.8f + 0.4f * track_);
    const float noiseAmt = level_ * kNoiseShare * breath;
    const float d = 1.f / float(n > 0 ? n : 1);
    for (int i = 0; i < n; ++i) {
        float x0 = l[i] * sag, x1 = r[i] * sag;
        if (running) {
            const float run = clock.run0 + (clock.run1 - clock.run0) * d * float(i);
            // The head switch: a click once a field, ringing briefly, with its thump removed.
            phase_ += kFieldStep;
            float kick = 0.f;
            if (phase_ >= 1.f) {
                phase_ -= 1.f;
                kick = 1.f;
            }
            burst_ = burst_ * kBurstDecay + kick;
            const float buzz = (burst_ - buzzDc_.lowpass(burst_)) * buzzAmt * run;
            const Pair nz = noiseSoft_.lowpass(pair(rng_.bipolar(), rng_.bipolar())) * pair(noiseAmt * run);
            x0 += buzz + nz[0];
            x1 += buzz + nz[1];
        }
        l[i] = x0;
        r[i] = x1;
    }
    burst_ = settled(burst_);
    buzzDc_.settle();
    noiseSoft_.settle();
}

}  // namespace machines
}  // namespace nr
