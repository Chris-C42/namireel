// SPDX-License-Identifier: GPL-3.0-or-later
// What the record panel does with what the microphone hears (wave 7): the DC offset taken off,
// the player's gain (digital: the system's mixer is never touched), the meter before and after
// the gain, clipping, waiting for sound with a pre-roll, and the take itself with a coarse
// outline for the trim view. No device and no threads: the app hands it what the capture device
// delivered each frame (app/app_samples.cpp, pollMic), and tests hand it whatever they like.
//
//   listening  -- arm() -->  armed  -- the level passes the threshold -->  recording
//   listening  -- record() ----------------------------------------------> recording
//   recording  -- stop() --> listening, and the take is handed over
//
// Armed, it keeps the last kPreRollSeconds of what it hears; when a sample (after the gain)
// reaches the threshold, recording starts with that pre-roll in front, so the attack is whole.
// A take is at most kMaxSampleSeconds long, pre-roll included: full() says when it is.
//
// UI thread only.
#pragma once

#include <cstdint>
#include <vector>

namespace nr {

class MicInput {
public:
    enum class State : uint8_t { Listening = 0, Armed = 1, Recording = 2 };

    static constexpr float kPreRollSeconds = 0.1f;   // kept in front of a take that starts on sound
    static constexpr int kPeakFrames = 240;          // one outline point per 5 ms of take
    static constexpr float kMeterFall = 0.93f;       // per frame: the meter falls about 20 dB in half a second
    static constexpr int kClipHoldFrames = 60;       // the clip mark stays a second after the last clip
    static constexpr float kDcCoef = 0.9974f;        // the DC follower's pole: about 20 Hz at 48 kHz

    MicInput();

    // A fresh start (the panel opening): listening, the meters at rest, the DC follower at 0.
    void reset();
    void setGainDb(float db);          // applied to everything after the DC is taken off
    void setThresholdDb(float db);     // in dBFS, after the gain
    float gain() const { return gain_; }
    float threshold() const { return threshold_; }

    // Listening -> waiting for sound. False when not listening.
    bool arm();
    // -> recording now. Armed, the pre-roll it holds goes in front. False when recording already.
    bool record();
    // Waiting for sound -> listening; recording -> listening, handing over the take (empty when
    // there was none) and its outline (one peak per kPeakFrames).
    void stop(std::vector<float>* take, std::vector<float>* peaks);
    State state() const { return state_; }

    // The samples the device delivered (mono, kSampleRate).
    void feed(const float* in, int n);
    // Once a frame, after feed(): the meters fall and the clip mark ages.
    void tick();

    float level() const { return level_; }      // recent peak after the gain, 0..1 (the meter)
    float rawLevel() const { return raw_; }     // the same before the gain
    bool clipping() const { return clipHold_ > 0; }
    bool clippedTake() const { return clippedTake_; }
    int64_t frames() const { return (int64_t)take_.size(); }
    double seconds() const;
    bool full() const;
    // The take so far and its outline (while recording, for drawing).
    const std::vector<float>& take() const { return take_; }
    const std::vector<float>& peaks() const { return peaks_; }

private:
    void startTake();
    void keep(float y);

    State state_ = State::Listening;
    float gain_ = 1.f, threshold_ = 0.0316f;
    float dc_ = 0.f;
    float level_ = 0.f, raw_ = 0.f;
    float chunkPeak_ = 0.f, chunkRaw_ = 0.f;
    int clipHold_ = 0;
    bool clippedTake_ = false;
    std::vector<float> preRoll_;   // a ring of the last kPreRollSeconds, while armed
    int preRollAt_ = 0, preRollCount_ = 0;
    std::vector<float> take_, peaks_;
    int peakFill_ = 0;
};

// A take's frames [from, to) as the sample the library will hold and the file will have: mono
// 16-bit values (`pcm`), the DC already off; normalised to -1 dBFS (raised by at most
// `maxGain`) when `normalise`; and faded over 2 ms where it was trimmed (an end that is not
// the take's own), so a cut never clicks. Returns the gain it was given (1 when not
// normalised); 0, with `pcm` empty, when there is nothing to keep (empty, or silent).
float takeToPcm(const std::vector<float>& take, int64_t from, int64_t to, bool normalise, float maxGain,
                std::vector<int16_t>& pcm);

}  // namespace nr
