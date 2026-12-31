// SPDX-License-Identifier: GPL-3.0-or-later
// nr::App: a thin shell over AppCore (app/app_core.h).
#include "app/app.h"

#include <algorithm>
#include <utility>
#include <vector>

#include "app/app_core.h"
#include "app/app_debug.h"
#include "app/bench.h"
#include "app/update_tool.h"
#include "model/edit.h"

namespace nr {

struct App::Impl : public AppCore {
    explicit Impl(const AppConfig& config) : AppCore(config) {}
};

namespace {

// Every live App and its core, for app_debug.h. UI thread only.
std::vector<std::pair<const App*, AppCore*>>& liveApps() {
    static std::vector<std::pair<const App*, AppCore*>> v;
    return v;
}

}  // namespace

AppCore* debugCore(const App& app) {
    for (const std::pair<const App*, AppCore*>& p : liveApps())
        if (p.first == &app) return p.second;
    return nullptr;
}

App::App(const AppConfig& config) : impl_(new Impl(config)) { liveApps().push_back(std::make_pair(this, impl_.get())); }

App::~App() {
    std::vector<std::pair<const App*, AppCore*>>& v = liveApps();
    v.erase(std::remove_if(v.begin(), v.end(),
                           [this](const std::pair<const App*, AppCore*>& p) { return p.first == this; }),
            v.end());
}

void App::input(const InputFrame& frame) { impl_->input(frame); }
void App::update(double dt) { impl_->update(dt); }
void App::draw(Canvas& canvas) { impl_->draw(canvas); }
void App::renderAudio(float* out, int frames, const float* in) { impl_->renderAudio(out, frames, in); }
void App::setOutputLatency(int frames) { impl_->setOutputLatency(frames); }
void App::setAudioHealth(const AudioHealth& health) { impl_->setAudioHealth(health); }
uint64_t App::audioCpus() const { return impl_->audioCpus(); }

int App::runTool(const AppConfig& config, const std::vector<std::string>& args) {
    if (!args.empty() && args[0] == "--bench") return runBench(config, std::vector<std::string>(args.begin() + 1, args.end()));
    if (!args.empty() && args[0] == "--update-tool")
        return runUpdateTool(config, std::vector<std::string>(args.begin() + 1, args.end()));
    return -1;
}
void App::setCapture(CaptureDevice* device) { impl_->setCapture(device); }
bool App::wantsQuit() const { return impl_->wantsQuit(); }
int App::exitCode() const { return impl_->exitCode(); }
void App::saveNow() { impl_->saveNow(); }
bool App::selectSheetRow(const std::string& label) {
    return impl_->desk().sheet().selectRow(impl_->studio(), label);
}
void App::showWelcome(const std::string& text) { impl_->showWelcome(parseWelcome(text)); }

void App::putChords(const std::vector<int>& degrees) {
    Document& doc = impl_->doc();
    ArrangementPtr a = doc.project().arrangement;
    const int64_t bar = int64_t(kPPQ) * 4 * a->sigNum / (a->sigDen > 0 ? a->sigDen : 4);
    for (size_t i = 0; i < degrees.size(); ++i) {
        ChordEvent e;
        e.start = int64_t(i) * bar;
        e.length = bar;
        e.chord.degree = int8_t(degrees[i] - 1);
        a = insertChordEvent(*a, e);
    }
    doc.commit("chords", a);
}

}  // namespace nr
