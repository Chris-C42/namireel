// SPDX-License-Identifier: GPL-3.0-or-later
#include "fake_ear.h"

#include <cmath>

#include "core/slots.h"

namespace nrtest {

using namespace nr;

namespace {

const PageInfo kEarPages[] = {
    {"ear", {param("level", "level", 0.5f), kNoParam, kNoParam, kNoParam}, {kNoParam, kNoParam, kNoParam, kNoParam}},
};
const ModuleInfo kEarInfo = {"test.ear", "Test Ear", ModuleKind::Synth, 1, kEarPages, "Writes notes down. For tests."};

}  // namespace

const ModuleInfo* FakeEar::moduleInfo() { return &kEarInfo; }

std::vector<EarEvent>& FakeEar::log() {
    static std::vector<EarEvent> list;
    return list;
}

int64_t& FakeEar::clock() {
    static int64_t frames = 0;
    return frames;
}

std::vector<EarEvent> FakeEar::ons(size_t from) {
    std::vector<EarEvent> out;
    for (size_t i = from; i < log().size(); ++i)
        if (log()[i].on) out.push_back(log()[i]);
    return out;
}

std::vector<int> FakeEar::held() {
    bool on[128] = {};
    for (const EarEvent& e : log()) on[e.note & 127] = e.on;
    std::vector<int> out;
    for (int n = 0; n < 128; ++n)
        if (on[n]) out.push_back(n);
    return out;
}

void FakeEar::reset() {
    for (bool& o : on_) o = false;
}

void FakeEar::noteOn(int note, float velocity) {
    note &= 127;
    if (log().size() < 8192) log().push_back({true, note, velocity, clock()});
    on_[note] = true;
    phase_[note] = 0.0;
}

void FakeEar::noteOff(int note) {
    note &= 127;
    if (log().size() < 8192) log().push_back({false, note, 0.f, clock()});
    on_[note] = false;
}

void FakeEar::allNotesOff() {
    for (int n = 0; n < 128; ++n)
        if (on_[n]) noteOff(n);
}

void FakeEar::render(float* left, float* right, int frames, const HostClock&) {
    for (int i = 0; i < frames; ++i) left[i] = 0.f;
    for (int n = 0; n < 128; ++n) {
        if (!on_[n]) continue;
        const double inc = 440.0 * std::exp2((double(n) - 69.0) / 12.0) / rate_;
        for (int i = 0; i < frames; ++i) {
            left[i] += 0.05f * float(std::sin(6.283185307179586 * phase_[n]));
            phase_[n] += inc;
        }
        phase_[n] -= std::floor(phase_[n]);
    }
    for (int i = 0; i < frames; ++i) right[i] = left[i];
    clock() += frames;
}

void addEar(Driver& d, int track) {
    FakeEar::log().reserve(8192);
    d.core().registryForTests().addInstrument(FakeEar::moduleInfo(), FakeEar::make);
    ModuleState m;
    m.id = "test.ear";
    defaultParams(kEarInfo, m.params.data());
    d.doc().setModule(track, kSlotInstrument, m);
    d.frames(2);
    FakeEar::clear();
}

}  // namespace nrtest
