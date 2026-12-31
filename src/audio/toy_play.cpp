// SPDX-License-Identifier: GPL-3.0-or-later
#include "audio/toy_play.h"

#include <algorithm>
#include <atomic>
#include <mutex>
#include <unordered_map>
#include <utility>
#include <vector>

#include "engines/registry.h"
#include "model/compare.h"
#include "model/toy_clip.h"

namespace nr {

namespace {

// Past either of these, the toys unused for longest are let go. A tape's worth fits many times
// over; what goes first is what a dial being turned left behind.
constexpr size_t kMostKept = 1024;
constexpr size_t kMostNotes = 600000;

struct Kept {
    std::weak_ptr<const Clip> clip;
    uint8_t root = 0, scale = 0;
    bool pads = false;
    std::vector<ChordEvent> chords;   // those that touch the clip
    ToyPlayPtr play;
    uint64_t used = 0;
};

struct Shelf {
    std::mutex lock;
    std::unordered_map<const Clip*, Kept> kept;
    size_t notes = 0;
    uint64_t clock = 0;
};

Shelf& shelf() {
    static Shelf s;
    return s;
}

std::atomic<uint64_t> workedOut{0};

struct Span {
    size_t from = 0, to = 0;
};

Span chordsOver(const Arrangement& a, const Clip& c) {
    Span s;
    while (s.from < a.chords.size() && a.chords[s.from].start + a.chords[s.from].length <= c.start) ++s.from;
    s.to = s.from;
    while (s.to < a.chords.size() && a.chords[s.to].start < c.start + c.length) ++s.to;
    return s;
}

bool sameChords(const std::vector<ChordEvent>& kept, const Arrangement& a, const Span& s) {
    if (kept.size() != s.to - s.from) return false;
    for (size_t i = 0; i < kept.size(); ++i)
        if (!equal(kept[i], a.chords[s.from + i])) return false;
    return true;
}

void drop(Shelf& s, std::unordered_map<const Clip*, Kept>::iterator it) {
    s.notes -= it->second.play->clip.notes.size();
    s.kept.erase(it);
}

void tidy(Shelf& s) {
    if (s.kept.size() <= kMostKept && s.notes <= kMostNotes) return;
    for (auto it = s.kept.begin(); it != s.kept.end();) {
        const auto here = it++;
        if (here->second.clip.expired()) drop(s, here);
    }
    if (s.kept.size() <= kMostKept && s.notes <= kMostNotes) return;
    std::vector<std::pair<uint64_t, const Clip*>> byAge;
    byAge.reserve(s.kept.size());
    for (const auto& k : s.kept) byAge.push_back({k.second.used, k.first});
    std::sort(byAge.begin(), byAge.end());
    // Down to three quarters, so this does not happen again at once. Never the newest.
    for (size_t i = 0; i + 1 < byAge.size() && (s.kept.size() > kMostKept * 3 / 4 || s.notes > kMostNotes * 3 / 4); ++i)
        drop(s, s.kept.find(byAge[i].second));
}

}  // namespace

bool playsPads(const Sound& sound) {
    if (sound.instrument.id.empty()) return false;
    static const ModuleRegistry registry = [] {
        ModuleRegistry r;
        registerBuiltinModules(r);
        return r;
    }();
    const ModuleInfo* info = registry.find(sound.instrument.id.c_str());
    return info && info->kind == ModuleKind::Drum;
}

ToyPlayPtr toyPlay(const std::shared_ptr<const Clip>& clip, const Arrangement& a, bool pads) {
    if (!clip || !isToy(*clip)) return nullptr;
    const Span over = chordsOver(a, *clip);
    Shelf& s = shelf();
    {
        const std::lock_guard<std::mutex> hold(s.lock);
        const auto it = s.kept.find(clip.get());
        if (it != s.kept.end()) {
            Kept& k = it->second;
            // The address alone is not enough: a clip that is gone may have left it to another.
            if (k.clip.lock() == clip && k.root == a.root && k.scale == a.scale && k.pads == pads &&
                sameChords(k.chords, a, over)) {
                k.used = ++s.clock;
                return k.play;
            }
        }
    }
    auto play = std::make_shared<ToyPlay>();
    play->clip = playedToy(*clip, a, pads);
    if (!play->clip.notes.empty()) {
        play->low = 127;
        play->high = 0;
        for (const Note& n : play->clip.notes) {
            play->low = std::min(play->low, n.pitch);
            play->high = std::max(play->high, n.pitch);
        }
    }
    workedOut.fetch_add(1, std::memory_order_relaxed);

    Kept k;
    k.clip = clip;
    k.root = a.root;
    k.scale = a.scale;
    k.pads = pads;
    k.chords.assign(a.chords.begin() + long(over.from), a.chords.begin() + long(over.to));
    k.play = play;
    const std::lock_guard<std::mutex> hold(s.lock);
    k.used = ++s.clock;
    const auto old = s.kept.find(clip.get());
    if (old != s.kept.end()) drop(s, old);
    s.notes += play->clip.notes.size();
    s.kept.emplace(clip.get(), std::move(k));
    tidy(s);
    return play;
}

std::shared_ptr<const TrackLane> laneAsPlayed(const std::shared_ptr<const TrackLane>& lane, const Arrangement& a,
                                              const Sound& sound) {
    bool any = false;
    for (const std::shared_ptr<const Clip>& c : lane->clips) any = any || isToy(*c);
    if (!any) return lane;
    const bool pads = playsPads(sound);
    auto out = std::make_shared<TrackLane>(*lane);
    for (std::shared_ptr<const Clip>& c : out->clips) {
        if (!isToy(*c)) continue;
        const ToyPlayPtr play = toyPlay(c, a, pads);
        c = std::shared_ptr<const Clip>(play, &play->clip);
    }
    return out;
}

uint64_t toysWorkedOut() { return workedOut.load(std::memory_order_relaxed); }

}  // namespace nr
