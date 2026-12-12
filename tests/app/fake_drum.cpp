// SPDX-License-Identifier: GPL-3.0-or-later
#include "fake_drum.h"

#include <cmath>

namespace nrtest {

using namespace nr;

namespace {

const PageInfo kDrumPages[] = {
    {"kit",
     {param("level", "level", 0.5f), param("tone", "tone", 0.3f), kNoParam, kNoParam},
     {param("snap", "snap", 0.2f), kNoParam, kNoParam, kNoParam}},
};
// Pad names that follow the "tone" knob, as a kit would: pad 1 is a boom when the tone is low
// and a bap when it is high. Pads 3 and up have no name, so the host shows their numbers.
const char* drumPadName(int pad, const float* params) {
    if (pad == 0) return params[1] < 0.5f ? "boom" : "bap";
    if (pad == 1) return "tss";
    return nullptr;
}
const ModuleInfo kDrumInfo = {"test.drum", "Test Drum", ModuleKind::Drum, 1, kDrumPages, "Eight bursts. For tests.", drumPadName};

const PageInfo kReedPages[] = {
    {"reed",
     {param("level", "level", 0.5f), param("breath", "breath", 0.25f), kNoParam, kNoParam},
     {kNoParam, kNoParam, kNoParam, kNoParam}},
};
const ModuleInfo kReedInfo = {"test.reed", "Test Reed", ModuleKind::Synth, 1, kReedPages, "A held tone. For tests."};

const double kTau = 6.283185307179586;

}  // namespace

const ModuleInfo* FakeDrum::moduleInfo() { return &kDrumInfo; }

std::vector<int>& FakeDrum::hits() {
    static std::vector<int> list;
    return list;
}

void FakeDrum::reset() {
    for (Voice& v : voices_) v = Voice();
}

void FakeDrum::setParam(int index, float value) {
    if (index == 0) gain_ = value;
}

void FakeDrum::noteOn(int note, float velocity) {
    if (hits().size() < 4096) hits().push_back(note);   // the tests reserve room first: see addFakes()
    Voice& v = voices_[next_];
    next_ = (next_ + 1) % 4;
    v.note = note;
    v.phase = 0.0;
    v.level = velocity;
}

void FakeDrum::render(float* left, float* right, int frames, const HostClock&) {
    for (int i = 0; i < frames; ++i) left[i] = 0.f;
    for (Voice& v : voices_) {
        if (v.note < 0) continue;
        const double inc = hz(v.note) / rate_;
        for (int i = 0; i < frames; ++i) {
            left[i] += float(std::sin(kTau * v.phase)) * v.level * gain_;
            v.phase += inc;
            v.level *= 0.9997f;   // about 150 ms to fall away
        }
        if (v.level < 0.001f) v.note = -1;
    }
    for (int i = 0; i < frames; ++i) right[i] = left[i];
}

const ModuleInfo* FakeReed::moduleInfo() { return &kReedInfo; }

void FakeReed::render(float* left, float* right, int frames, const HostClock&) {
    const double inc = note_ >= 0 ? 440.0 * std::exp2((double(note_) - 69.0) / 12.0) / rate_ : 0.0;
    for (int i = 0; i < frames; ++i) {
        const float v = note_ >= 0 ? float(std::sin(kTau * phase_)) * level_ * 0.5f : 0.f;
        left[i] = right[i] = v;
        phase_ += inc;
    }
}

void addFakes(Driver& d) {
    FakeDrum::hits().reserve(4096);
    d.core().registryForTests().addInstrument(FakeReed::moduleInfo(), FakeReed::make);
    d.core().registryForTests().addInstrument(FakeDrum::moduleInfo(), FakeDrum::make);
}

}  // namespace nrtest
