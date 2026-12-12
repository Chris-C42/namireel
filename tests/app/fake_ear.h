// SPDX-License-Identifier: GPL-3.0-or-later
// "test.ear": a stand-in synth that writes down every note-on and note-off it is given, with
// the frame it came on (counted in the frames it has rendered), and sounds a quiet sine for
// each held note so there is something to hear. For the chord surface and the performer.
#pragma once

#include <vector>

#include "engines/module.h"
#include "harness.h"

namespace nrtest {

struct EarEvent {
    bool on = false;
    int note = 0;
    float velocity = 0.f;
    int64_t frame = 0;   // frames the ear had rendered when it came
};

class FakeEar : public nr::Instrument {
public:
    static const nr::ModuleInfo* moduleInfo();
    static nr::Instrument* make() { return new FakeEar; }
    static std::vector<EarEvent>& log();
    static int64_t& clock();             // frames rendered by any ear
    static void clear() { log().clear(); }
    // The note-ons since `from` (an index into log()), in order.
    static std::vector<EarEvent> ons(size_t from = 0);
    // The notes held now, ascending.
    static std::vector<int> held();

    const nr::ModuleInfo& info() const override { return *moduleInfo(); }
    void prepare(double sampleRate) override { rate_ = sampleRate; }
    void reset() override;
    void setParam(int, float) override {}
    void noteOn(int note, float velocity) override;
    void noteOff(int note) override;
    void allNotesOff() override;
    void render(float* left, float* right, int frames, const nr::HostClock& clock) override;

private:
    double phase_[128] = {};
    bool on_[128] = {};
    double rate_ = 48000.0;
};

// Adds the ear to the app's registry and puts it on `track` (with its default values).
void addEar(Driver& d, int track);

}  // namespace nrtest
