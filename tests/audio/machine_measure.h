// SPDX-License-Identifier: GPL-3.0-or-later
// Measuring the tape machines: test signals ("ordinary material" is pink noise from 30 Hz to
// 16 kHz at -18 dBFS RMS, the two channels 60 % alike), the machines' stages run on whole
// buffers, and levels.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include "audio/machine.h"
#include "audio/machine_colour.h"

namespace nrtest {

using namespace nr;

struct Stereo {
    std::vector<float> l, r;
    Stereo() {}
    explicit Stereo(size_t frames) : l(frames, 0.f), r(frames, 0.f) {}
    size_t frames() const { return l.size(); }
};

// Pink noise (Paul Kellet's three-pole filter on white noise) between 30 Hz and 16 kHz, where
// music has its energy, scaled to the RMS asked for.
inline std::vector<float> pink(size_t frames, float rms, uint32_t seed) {
    std::vector<float> out(frames);
    float b0 = 0.f, b1 = 0.f, b2 = 0.f;
    machines::Biquad2 low, high;
    low.highpass(30.0, 0.7071);
    high.lowpass(16000.0, 0.7071);
    uint32_t s = seed ? seed : 1u;
    double sq = 0.0;
    for (size_t i = 0; i < frames + 4800; ++i) {   // the first 0.1 s settles the filters
        s ^= s << 13;
        s ^= s >> 17;
        s ^= s << 5;
        const float w = float(int32_t(s)) * (1.f / 2147483648.f);
        b0 = 0.99765f * b0 + w * 0.0990460f;
        b1 = 0.96300f * b1 + w * 0.2965164f;
        b2 = 0.57000f * b2 + w * 1.0526913f;
        const float p = high.run(low.run(machines::pair(b0 + b1 + b2 + w * 0.1848f)))[0];
        if (i >= 4800) {
            out[i - 4800] = p;
            sq += double(p) * p;
        }
    }
    const float k = rms / float(std::sqrt(sq / double(frames)));
    for (float& v : out) v *= k;
    return out;
}

// Ordinary material: pink noise at -18 dBFS RMS in each channel, the channels 60 % alike.
inline Stereo ordinary(size_t frames, uint32_t seed = 7) {
    const float rms = 0.12589f;
    const std::vector<float> c = pink(frames, rms, seed), a = pink(frames, rms, seed * 31u + 5u),
                             b = pink(frames, rms, seed * 77u + 9u);
    Stereo s(frames);
    const float kc = std::sqrt(0.6f), ku = std::sqrt(0.4f);
    for (size_t i = 0; i < frames; ++i) {
        s.l[i] = kc * c[i] + ku * a[i];
        s.r[i] = kc * c[i] + ku * b[i];
    }
    return s;
}

inline Stereo sine(size_t frames, double hz, float amp) {
    Stereo s(frames);
    for (size_t i = 0; i < frames; ++i) s.l[i] = s.r[i] = amp * float(std::sin(6.283185307179586 * hz * double(i) / kSampleRate));
    return s;
}

inline double rmsOf(const std::vector<float>& v, size_t from = 0, size_t to = 0) {
    if (to == 0 || to > v.size()) to = v.size();
    double sq = 0.0;
    for (size_t i = from; i < to; ++i) sq += double(v[i]) * v[i];
    return to > from ? std::sqrt(sq / double(to - from)) : 0.0;
}
inline double rmsOf(const Stereo& s, size_t from = 0, size_t to = 0) {
    const double a = rmsOf(s.l, from, to), b = rmsOf(s.r, from, to);
    return std::sqrt(0.5 * (a * a + b * b));
}
inline double db(double ratio) { return ratio > 0.0 ? 20.0 * std::log10(ratio) : -999.0; }

// The amplitude of one frequency in a stretch, by Goertzel's method.
inline double toneAmp(const std::vector<float>& x, size_t from, size_t to, double hz) {
    const double w = 6.283185307179586 * hz / kSampleRate, c = 2.0 * std::cos(w);
    double s1 = 0.0, s2 = 0.0;
    for (size_t i = from; i < to; ++i) {
        const double s0 = double(x[i]) + c * s1 - s2;
        s2 = s1;
        s1 = s0;
    }
    const double re = s1 - s2 * std::cos(w), im = s2 * std::sin(w);
    return 2.0 * std::sqrt(re * re + im * im) / double(to - from);
}

// The record stage over a whole buffer, in blocks of `block` frames.
inline void runRecord(const MachineSpec& m, Stereo& s, int block = 64) {
    TapeRecordStage rec;
    rec.configure(m);
    for (size_t at = 0; at < s.frames(); at += size_t(block)) {
        const int n = int(std::min<size_t>(size_t(block), s.frames() - at));
        rec.process(s.l.data() + at, s.r.data() + at, n);
    }
}

// The record stage with its latency taken out: out[i] is what came of in[i].
inline Stereo recorded(const MachineSpec& m, const Stereo& in) {
    TapeRecordStage rec;
    rec.configure(m);
    const size_t lat = size_t(rec.latency());
    Stereo s(in.frames() + lat);
    std::copy(in.l.begin(), in.l.end(), s.l.begin());
    std::copy(in.r.begin(), in.r.end(), s.r.begin());
    for (size_t at = 0; at < s.frames(); at += 64) {
        const int n = int(std::min<size_t>(64, s.frames() - at));
        rec.process(s.l.data() + at, s.r.data() + at, n);
    }
    Stereo out(in.frames());
    std::copy(s.l.begin() + long(lat), s.l.end(), out.l.begin());
    std::copy(s.r.begin() + long(lat), s.r.end(), out.r.begin());
    return out;
}

// The live stage over a whole buffer, one engine block at a time, with the tape at `rate`
// and playing (run 1) or standing (run 0).
inline void runLive(TapeColour& colour, Stereo& s, float rate, float run) {
    for (size_t at = 0; at < s.frames(); at += size_t(kBlock)) {
        const int n = int(std::min<size_t>(size_t(kBlock), s.frames() - at));
        colour.process(s.l.data() + at, s.r.data() + at, n, rate, run, run);
    }
}
inline void runLive(const MachineSpec& m, Stereo& s, float rate, float run) {
    TapeColour colour;
    colour.configure(m, false);
    runLive(colour, s, rate, run);
}

// The machines that have a character of their own.
inline std::vector<const MachineSpec*> newMachines() {
    std::vector<const MachineSpec*> out;
    for (int i = 0; i < machineCount(); ++i)
        if (machineAt(i).kind != MachineKind::Plain) out.push_back(&machineAt(i));
    return out;
}

}  // namespace nrtest
