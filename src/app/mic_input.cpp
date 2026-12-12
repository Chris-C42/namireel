// SPDX-License-Identifier: GPL-3.0-or-later
#include "app/mic_input.h"

#include <algorithm>
#include <cmath>

#include "core/types.h"
#include "engines/inst/sample_library.h"

namespace nr {

namespace {

constexpr float kNormalPeak = 0.891f;    // -1 dBFS
constexpr float kSilent = 1e-5f;         // a take whose peak is under this heard nothing
constexpr int kTrimFade = 96;            // 2 ms at a trimmed end

int64_t maxTakeFrames() { return int64_t(kMaxSampleSeconds * float(kSampleRate)); }

float dbToLinear(float db) { return std::pow(10.f, db / 20.f); }

}  // namespace

MicInput::MicInput() : preRoll_((size_t)(kPreRollSeconds * float(kSampleRate)), 0.f) {}

void MicInput::reset() {
    state_ = State::Listening;
    dc_ = 0.f;
    level_ = raw_ = 0.f;
    chunkPeak_ = chunkRaw_ = 0.f;
    clipHold_ = 0;
    clippedTake_ = false;
    preRollAt_ = preRollCount_ = 0;
    take_.clear();
    peaks_.clear();
    peakFill_ = 0;
}

void MicInput::setGainDb(float db) { gain_ = dbToLinear(db); }
void MicInput::setThresholdDb(float db) { threshold_ = dbToLinear(db); }

double MicInput::seconds() const { return double(take_.size()) / double(kSampleRate); }
bool MicInput::full() const { return (int64_t)take_.size() >= maxTakeFrames(); }

bool MicInput::arm() {
    if (state_ != State::Listening) return false;
    state_ = State::Armed;
    preRollAt_ = preRollCount_ = 0;
    return true;
}

void MicInput::startTake() {
    take_.clear();
    take_.reserve((size_t)maxTakeFrames());
    peaks_.clear();
    peaks_.reserve((size_t)(maxTakeFrames() / kPeakFrames + 1));
    peakFill_ = 0;
    clippedTake_ = false;
}

bool MicInput::record() {
    if (state_ == State::Recording) return false;
    const bool armed = state_ == State::Armed;
    startTake();
    state_ = State::Recording;
    if (armed) {
        // What was heard just before, oldest first.
        const int n = (int)preRoll_.size();
        for (int i = 0; i < preRollCount_; ++i) keep(preRoll_[(size_t)((preRollAt_ - preRollCount_ + i + n) % n)]);
    }
    preRollAt_ = preRollCount_ = 0;
    return true;
}

void MicInput::stop(std::vector<float>* take, std::vector<float>* peaks) {
    const bool recording = state_ == State::Recording;
    state_ = State::Listening;
    preRollAt_ = preRollCount_ = 0;
    if (!recording) {
        if (take) take->clear();
        if (peaks) peaks->clear();
        return;
    }
    if (take) take->swap(take_);
    if (peaks) peaks->swap(peaks_);
    take_.clear();
    peaks_.clear();
    peakFill_ = 0;
}

void MicInput::keep(float y) {
    if ((int64_t)take_.size() >= maxTakeFrames()) return;
    take_.push_back(y);
    const float a = std::fabs(y);
    if (peakFill_ == 0) peaks_.push_back(a);
    else if (a > peaks_.back()) peaks_.back() = a;
    if (++peakFill_ == kPeakFrames) peakFill_ = 0;
}

void MicInput::feed(const float* in, int n) {
    const int ring = (int)preRoll_.size();
    for (int i = 0; i < n; ++i) {
        // The DC offset, followed slowly (about 20 Hz), is taken off; then the gain, held to full
        // scale as an input stage would.
        const float x = in[i];
        dc_ = kDcCoef * dc_ + (1.f - kDcCoef) * x;
        const float raw = x - dc_;
        float y = raw * gain_;
        if (y > 1.f || y < -1.f) {
            y = y > 1.f ? 1.f : -1.f;
            clipHold_ = kClipHoldFrames;
            if (state_ == State::Recording) clippedTake_ = true;
        }
        chunkRaw_ = std::max(chunkRaw_, std::fabs(raw));
        chunkPeak_ = std::max(chunkPeak_, std::fabs(y));
        if (state_ == State::Armed) {
            if (std::fabs(y) >= threshold_) {
                record();   // the pre-roll goes in first
                if (clipHold_ == kClipHoldFrames) clippedTake_ = true;
            } else {
                preRoll_[(size_t)preRollAt_] = y;
                preRollAt_ = (preRollAt_ + 1) % ring;
                if (preRollCount_ < ring) ++preRollCount_;
                continue;
            }
        }
        if (state_ == State::Recording) keep(y);
    }
}

void MicInput::tick() {
    level_ = std::max(chunkPeak_, level_ * kMeterFall);
    raw_ = std::max(chunkRaw_, raw_ * kMeterFall);
    chunkPeak_ = chunkRaw_ = 0.f;
    if (clipHold_ > 0) --clipHold_;
}

float takeToPcm(const std::vector<float>& take, int64_t from, int64_t to, bool normalise, float maxGain,
                std::vector<int16_t>& pcm) {
    pcm.clear();
    const int64_t size = (int64_t)take.size();
    from = std::max<int64_t>(0, std::min(from, size));
    to = std::max<int64_t>(from, std::min(to, size));
    if (to <= from) return 0.f;
    float peak = 0.f;
    for (int64_t i = from; i < to; ++i) peak = std::max(peak, std::fabs(take[(size_t)i]));
    if (!(peak > kSilent)) return 0.f;
    const float gain = normalise ? std::min(kNormalPeak / peak, maxGain) : 1.f;
    const int64_t n = to - from;
    const int64_t fade = std::min<int64_t>(kTrimFade, n / 2);
    const bool fadeIn = from > 0, fadeOut = to < size;
    pcm.resize((size_t)n);
    for (int64_t i = 0; i < n; ++i) {
        float g = gain;
        if (fadeIn && i < fade) g *= float(i) / float(fade);
        if (fadeOut && n - 1 - i < fade) g *= float(n - 1 - i) / float(fade);
        float x = take[(size_t)(from + i)] * g * 32767.f;
        x = x < -32768.f ? -32768.f : (x > 32767.f ? 32767.f : x);
        pcm[(size_t)i] = int16_t(x < 0.f ? x - 0.5f : x + 0.5f);
    }
    return gain;
}

}  // namespace nr
