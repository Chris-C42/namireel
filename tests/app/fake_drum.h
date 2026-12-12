// SPDX-License-Identifier: GPL-3.0-or-later
// "test.drum": a stand-in drum module (ModuleKind::Drum) for the pads surface, and
// "test.reed": a second synth, so swapping the instrument has somewhere to go. Every hit on
// the drum is a short burst whose pitch tells the pads apart, and is written down.
#pragma once

#include <vector>

#include "engines/module.h"
#include "harness.h"

namespace nrtest {

class FakeDrum : public nr::Instrument {
public:
    static const nr::ModuleInfo* moduleInfo();
    static nr::Instrument* make() { return new FakeDrum; }
    // Every note-on any instance has been given since clearHits(), in order.
    static std::vector<int>& hits();
    static void clearHits() { hits().clear(); }
    // The burst's frequency for a note: 200 Hz for note 36, 25 Hz more per note.
    static double hz(int note) { return 200.0 + 25.0 * double(note - 36); }

    const nr::ModuleInfo& info() const override { return *moduleInfo(); }
    void prepare(double sampleRate) override { rate_ = sampleRate; }
    void reset() override;
    void setParam(int index, float value) override;
    void noteOn(int note, float velocity) override;
    void noteOff(int) override {}
    void allNotesOff() override {}
    void render(float* left, float* right, int frames, const nr::HostClock& clock) override;

private:
    struct Voice {
        int note = -1;
        double phase = 0.0;
        float level = 0.f;
    };
    Voice voices_[4];
    int next_ = 0;
    float gain_ = 0.5f;
    double rate_ = 48000.0;
};

// A second synth ("test.reed"): a plain held tone with one page of two parameters.
class FakeReed : public nr::Instrument {
public:
    static const nr::ModuleInfo* moduleInfo();
    static nr::Instrument* make() { return new FakeReed; }

    const nr::ModuleInfo& info() const override { return *moduleInfo(); }
    void prepare(double sampleRate) override { rate_ = sampleRate; }
    void reset() override { note_ = -1; }
    void setParam(int index, float value) override {
        if (index == 0) level_ = value;
    }
    void noteOn(int note, float) override {
        note_ = note;
        phase_ = 0.0;
    }
    void noteOff(int note) override {
        if (note == note_) note_ = -1;
    }
    void allNotesOff() override { note_ = -1; }
    void render(float* left, float* right, int frames, const nr::HostClock& clock) override;

private:
    int note_ = -1;
    double phase_ = 0.0;
    float level_ = 0.5f;
    double rate_ = 48000.0;
};

// Adds both fakes to the app's registry. Call before anything uses them.
void addFakes(Driver& d);

}  // namespace nrtest
