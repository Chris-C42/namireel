// SPDX-License-Identifier: GPL-3.0-or-later
// The overload warning: when a callback runs late or the sound output runs dry, the load
// figure in the status strip flashes in the warning colour for two seconds, and nothing that
// plays is changed. Also the figure itself: the longest recent callback, not the average.
#include <chrono>
#include <cmath>
#include <string>
#include <thread>
#include <vector>

#include "doctest.h"

#include "core/slots.h"
#include "engines/registry.h"
#include "harness.h"
#include "ui/kit/chrome.h"
#include "ui/theme.h"

using namespace nr;
using namespace nrtest;

namespace {

// Keeps every text drawn, with its colour.
class TextCanvas : public NullCanvas {
public:
    struct Text {
        std::string s;
        Color color;
    };
    std::vector<Text> texts;
    void text(float, float, const char* s, Font, float, Color c, int, float) override { texts.push_back(Text{s ? s : "", c}); }
    const Text* find(const char* start) const {
        for (const Text& t : texts)
            if (t.s.compare(0, std::string(start).size(), start) == 0) return &t;
        return nullptr;
    }
};

bool sameColor(Color a, Color b) { return a.r == b.r && a.g == b.g && a.b == b.b; }

// "test.slow": an instrument whose held note makes every engine block take longer than it
// lasts, so every callback is late.
class Slow : public Instrument {
public:
    static Instrument* make() { return new Slow; }
    static const ModuleInfo* moduleInfo() {
        static const PageInfo pages[] = {
            {"slow", {param("level", "level", 0.5f), kNoParam, kNoParam, kNoParam}, {kNoParam, kNoParam, kNoParam, kNoParam}}};
        static const ModuleInfo info = {"test.slow", "Slow", ModuleKind::Synth, 1, pages, "takes its time", nullptr};
        return &info;
    }
    const ModuleInfo& info() const override { return *moduleInfo(); }
    void prepare(double) override {}
    void reset() override { held_ = 0; }
    void setParam(int, float) override {}
    void noteOn(int, float) override { ++held_; }
    void noteOff(int) override {
        if (held_ > 0) --held_;
    }
    void allNotesOff() override { held_ = 0; }
    void render(float* l, float* r, int frames, const HostClock&) override {
        if (held_ > 0) std::this_thread::sleep_for(std::chrono::microseconds(1500));   // a block lasts 1333
        for (int i = 0; i < frames; ++i) l[i] = r[i] = held_ > 0 ? 0.1f : 0.f;
    }

private:
    int held_ = 0;
};

}  // namespace

TEST_CASE("overload: the status strip's figure is drawn plainly, brightly, or as a warning") {
    kit::StatusInfo st;
    st.tape = "jetty shoal";
    st.machine = "Clean";

    TextCanvas quiet;
    st.load = 0.3f;
    kit::drawStatus(quiet, st);
    CHECK(quiet.find("LOAD") == nullptr);   // nothing to say below half

    TextCanvas busy;
    st.load = 0.62f;
    kit::drawStatus(busy, st);
    REQUIRE(busy.find("LOAD 62%") != nullptr);
    CHECK_FALSE(sameColor(busy.find("LOAD")->color, theme().warn));

    // The warning shows whatever the figure, in the warning colour, flashing between a plain
    // figure and one on a block of that colour.
    st.load = 1.07f;
    st.overload = true;
    st.overloadPulse = 0.2f;
    TextCanvas dark;
    kit::drawStatus(dark, st);
    REQUIRE(dark.find("LOAD 107%") != nullptr);
    CHECK(sameColor(dark.find("LOAD")->color, theme().warn));
    st.overloadPulse = 0.8f;
    TextCanvas lit;
    kit::drawStatus(lit, st);
    REQUIRE(lit.find("LOAD 107%") != nullptr);
    CHECK(sameColor(lit.find("LOAD")->color, theme().background));
    CHECK(lit.fills == dark.fills + 1);   // the block behind it

    st.load = 0.2f;   // an underrun on a light tape still warns
    TextCanvas light;
    kit::drawStatus(light, st);
    CHECK(light.find("LOAD 20%") != nullptr);
}

TEST_CASE("overload: an underrun reported by the sound device warns for two seconds") {
    TempDir dir;
    Driver d(dir.path);
    d.frames(5);
    CHECK(d.studio().overloadUntil < d.studio().time);

    AudioHealth health;
    health.underruns = 3;
    d.app().setAudioHealth(health);
    d.frame();
    CHECK(d.studio().overloadUntil == doctest::Approx(d.studio().time + Studio::kOverloadShowSeconds).epsilon(0.02));
    TextCanvas shown;
    d.target = &shown;
    d.frame();
    d.target = &d.canvas;
    REQUIRE(shown.find("LOAD") != nullptr);
    const Color c = shown.find("LOAD")->color;
    CHECK((sameColor(c, theme().warn) || sameColor(c, theme().background)));

    // The same count again is no news; after two seconds the warning has gone.
    d.app().setAudioHealth(health);
    d.frames(60);
    CHECK(d.studio().time < d.studio().overloadUntil);
    d.frames(70);
    CHECK(d.studio().time > d.studio().overloadUntil);
    TextCanvas after;
    d.target = &after;
    d.frame();
    d.target = &d.canvas;
    CHECK(after.find("LOAD") == nullptr);

    // One more underrun starts it again.
    health.underruns = 4;
    d.app().setAudioHealth(health);
    d.frame();
    CHECK(d.studio().time < d.studio().overloadUntil);
}

TEST_CASE("overload: late callbacks warn, the figure is the longest callback, and the note plays on") {
    TempDir dir;
    Driver d(dir.path);
    d.core().registryForTests().addInstrument(Slow::moduleInfo(), Slow::make);
    ModuleState m;
    m.id = "test.slow";
    defaultParams(*Slow::moduleInfo(), m.params.data());
    d.doc().setModule(0, kSlotInstrument, m);
    d.frames(3);
    CHECK(d.studio().overloadUntil < d.studio().time);
    CHECK(d.studio().live.callbacksLate == 0);

    d.core().engine().noteOn(0, 60, 1.f);
    d.frames(3);
    const LiveView& live = d.studio().live;
    CHECK(live.callbacksLate > 0);
    CHECK(live.loadWorst > 1.f);
    CHECK(d.studio().time < d.studio().overloadUntil);
    TextCanvas shown;
    d.target = &shown;
    d.frame();
    d.target = &d.canvas;
    REQUIRE(shown.find("LOAD") != nullptr);
    CHECK(shown.find("LOAD")->s != "LOAD 0%");
    // Nothing was taken away: the note still sounds at its level.
    const std::vector<float>& a = d.audio();
    float peak = 0.f;
    for (size_t i = a.size() - 1600; i < a.size(); ++i) peak = std::max(peak, std::fabs(a[i]));
    CHECK(peak == doctest::Approx(0.1f).epsilon(0.05));

    // Let go: no more late callbacks, and two seconds later the warning is gone.
    d.core().engine().noteOff(0, 60);
    d.frames(3);
    const uint32_t late = d.studio().live.callbacksLate;
    d.frames(130);
    CHECK(d.studio().live.callbacksLate == late);
    CHECK(d.studio().time > d.studio().overloadUntil);
}
