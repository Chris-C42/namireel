// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/sound/randomise.h"

#include <cmath>
#include <cstring>

#include "model/document.h"

namespace nr {

namespace {

// What a roll may do with one parameter.
struct Limit {
    const char* module;    // "" any module
    const char* param;
    float lo, hi;          // an amount: the range it is drawn from. lo > hi: left alone.
    float lean;            // 1 evenly; 2 leans to lo
    float chance;          // a selector: how often it changes
    uint32_t choices;      // ... and a bit for each choice it may take; 0 any
};

constexpr Limit keep(const char* module, const char* param) { return {module, param, 1.f, 0.f, 1.f, 0.f, 0u}; }
constexpr Limit amount(const char* module, const char* param, float lo, float hi, float lean = 1.f) {
    return {module, param, lo, hi, lean, 0.f, 0u};
}
constexpr Limit choice(const char* module, const char* param, float chance, uint32_t choices = 0u) {
    return {module, param, 0.f, 1.f, 1.f, chance, choices};
}

// A module's own limits come first; the general ones ("") after them.
const Limit kLimits[] = {
    amount("nami.tide", "cutoff", 0.32f, 0.9f), amount("nami.tide", "resonance", 0.f, 0.65f),
    amount("nami.tide", "sweep", 0.f, 0.85f), amount("nami.tide", "detune", 0.f, 0.6f),
    amount("nami.tide", "sub", 0.f, 0.7f), amount("nami.tide", "contour", 0.15f, 0.85f),
    amount("nami.tide", "drive", 0.f, 0.6f),

    amount("nami.halyard", "pluck", 0.1f, 0.95f), amount("nami.halyard", "ring", 0.42f, 0.92f),
    amount("nami.halyard", "tone", 0.2f, 0.9f), amount("nami.halyard", "body", 0.f, 0.9f),
    amount("nami.halyard", "strings", 0.f, 0.7f), amount("nami.halyard", "stretch", 0.f, 0.3f),
    amount("nami.halyard", "mute", 0.1f, 0.7f), amount("nami.halyard", "drive", 0.f, 0.5f),

    amount("nami.drift", "start", 0.f, 0.3f, 2.f), amount("nami.drift", "length", 0.35f, 1.f),
    amount("nami.drift", "tone", 0.45f, 1.f), choice("nami.drift", "loop", 0.25f),
    choice("nami.drift", "reverse", 0.15f), amount("nami.drift", "fade", 0.f, 0.6f),
    amount("nami.drift", "loopfrom", 0.f, 0.7f), choice("nami.drift", "letgo", 0.3f),
    amount("nami.drift", "rate", 0.f, 0.6f, 2.f), choice("nami.drift", "bits", 0.3f, 0x3Fu),   // off .. 5 bits

    // The ratios in tune with the note: 1, 2, 3, 4, 5, 7, 9, 11, 14.
    choice("nami.beacon", "ratio", 0.5f, 0xEB52u), amount("nami.beacon", "depth", 0.05f, 0.7f),
    amount("nami.beacon", "strike", 0.f, 0.8f), amount("nami.beacon", "fade", 0.2f, 0.85f),
    choice("nami.beacon", "algorithm", 0.4f), amount("nami.beacon", "feedback", 0.f, 0.45f, 2.f),
    amount("nami.beacon", "detune", 0.f, 0.5f), amount("nami.beacon", "blend", 0.f, 0.8f),
    amount("nami.beacon", "touch", 0.2f, 0.8f), amount("nami.beacon", "taper", 0.2f, 0.8f),
    amount("nami.beacon", "swell", 0.f, 0.6f, 2.f), amount("nami.beacon", "fine", 0.44f, 0.56f),

    choice("nami.arcade", "wave", 0.5f, 0x1Fu),   // not the two noises: they have no note
    choice("nami.arcade", "arp", 0.25f), choice("nami.arcade", "speed", 0.4f), keep("nami.arcade", "slide"),
    amount("nami.arcade", "raw", 0.f, 1.f), amount("nami.arcade", "sweep", 0.f, 0.6f),
    amount("nami.arcade", "time", 0.2f, 0.6f), amount("nami.arcade", "detune", 0.f, 0.5f),
    amount("nami.arcade", "vibrato", 0.f, 0.4f, 2.f), amount("nami.arcade", "delay", 0.f, 0.8f),
    amount("nami.arcade", "rate", 0.3f, 0.8f), keep("nami.arcade", "frame"),

    amount("nami.shingle", "tune", 0.36f, 0.64f), amount("nami.shingle", "decay", 0.3f, 0.75f),
    amount("nami.shingle", "tone", 0.2f, 0.85f), amount("nami.shingle", "punch", 0.15f, 0.9f),
    choice("nami.shingle", "kit", 0.4f), amount("nami.shingle", "snap", 0.1f, 0.9f),

    amount("nami.flotsam", "tone", 0.55f, 1.f), amount("nami.flotsam", "pitch", 0.36f, 0.64f),
    amount("nami.flotsam", "drive", 0.f, 0.5f), keep("nami.flotsam", "choke"),

    amount("nami.cove", "time", 0.35f, 0.85f), amount("nami.cove", "feedback", 0.1f, 0.68f),
    amount("nami.cove", "age", 0.f, 0.8f), choice("nami.cove", "sync", 0.4f),
    amount("nami.cove", "lowcut", 0.1f, 0.6f),

    amount("nami.grotto", "size", 0.1f, 0.95f), amount("nami.grotto", "decay", 0.25f, 0.8f),
    choice("nami.grotto", "kind", 0.5f), amount("nami.grotto", "predelay", 0.f, 0.4f, 2.f),
    amount("nami.grotto", "motion", 0.f, 0.7f),

    amount("nami.sluice", "cutoff", 0.4f, 0.9f), amount("nami.sluice", "resonance", 0.f, 0.65f),
    amount("nami.sluice", "follow", 0.35f, 0.85f), amount("nami.sluice", "drive", 0.f, 0.6f),
    choice("nami.sluice", "kind", 0.25f, 0xBu),   // not high-pass: it can take a bass away whole
    amount("nami.sluice", "wobble", 0.f, 0.5f, 2.f), amount("nami.sluice", "mix", 0.5f, 1.f),

    amount("nami.swell", "rate", 0.15f, 0.7f), amount("nami.swell", "depth", 0.2f, 0.85f),
    amount("nami.swell", "colour", 0.f, 0.6f), amount("nami.swell", "mix", 0.25f, 0.7f),
    choice("nami.swell", "kind", 0.5f), choice("nami.swell", "sync", 0.2f),

    amount("nami.barnacle", "rate", 0.4f, 0.95f), amount("nami.barnacle", "bits", 0.3f, 0.95f),
    amount("nami.barnacle", "wear", 0.f, 0.7f), amount("nami.barnacle", "mix", 0.4f, 1.f),
    choice("nami.barnacle", "kind", 0.4f), amount("nami.barnacle", "jitter", 0.f, 0.5f, 2.f),
    amount("nami.barnacle", "filter", 0.6f, 1.f), keep("nami.barnacle", "gate"),

    amount("nami.breaker", "drive", 0.1f, 0.7f), amount("nami.breaker", "tone", 0.3f, 0.7f),
    amount("nami.breaker", "mix", 0.4f, 1.f), choice("nami.breaker", "kind", 0.4f),
    amount("nami.breaker", "tight", 0.1f, 0.55f), amount("nami.breaker", "bias", 0.f, 0.5f),

    choice("nami.spindrift", "interval", 0.35f, 0xF02u),   // an octave down; a fifth, octave, and more up
    amount("nami.spindrift", "detune", 0.f, 0.6f), amount("nami.spindrift", "shimmer", 0.1f, 0.8f),
    amount("nami.spindrift", "decay", 0.3f, 0.75f), amount("nami.spindrift", "mix", 0.15f, 0.5f),

    // An echo that stays an echo: not frozen, never at the edge of feeding back for good, its
    // grains mostly on their own pitch. "sync" and "clock" change on some rolls.
    keep("nami.eddy", "freeze"), amount("nami.eddy", "time", 0.35f, 0.85f),
    amount("nami.eddy", "feedback", 0.1f, 0.8f), amount("nami.eddy", "size", 0.25f, 1.f),
    amount("nami.eddy", "density", 0.35f, 1.f), choice("nami.eddy", "sync", 0.5f),
    amount("nami.eddy", "tone", 0.45f, 1.f), choice("nami.eddy", "interval", 0.4f),
    amount("nami.eddy", "share", 0.1f, 0.7f), amount("nami.eddy", "reverse", 0.f, 0.7f, 2.f),
    choice("nami.eddy", "clock", 0.25f), amount("nami.eddy", "scatter", 0.f, 0.6f),
    amount("nami.eddy", "gaps", 0.f, 0.5f, 2.f), amount("nami.eddy", "mix", 0.15f, 0.55f),

    amount("nami.buoy", "rate", 0.15f, 0.8f), choice("nami.buoy", "shape", 0.5f),
    amount("nami.buoy", "phase", 0.f, 1.f), amount("nami.buoy", "fade", 0.f, 0.4f, 2.f),
    choice("nami.buoy", "sync", 0.25f), choice("nami.buoy", "trigger", 0.2f),
    amount("nami.gull", "rate", 0.2f, 0.8f), amount("nami.gull", "glide", 0.f, 1.f),
    amount("nami.gull", "chance", 0.3f, 1.f), choice("nami.gull", "loop", 0.4f),
    choice("nami.gull", "sync", 0.25f), choice("nami.gull", "seed", 1.f),
    amount("nami.wake", "attack", 0.1f, 0.7f), amount("nami.wake", "release", 0.2f, 0.8f),
    amount("nami.wake", "gain", 0.15f, 0.5f), amount("nami.wake", "floor", 0.2f, 0.6f),
    choice("nami.wake", "listen", 0.3f), choice("nami.wake", "mode", 0.2f),
    // A gesture keeps its length and its start: a roll rounds it off, steps it, or turns it.
    keep("nami.tiller", "length"), keep("nami.tiller", "start"), amount("nami.tiller", "smooth", 0.f, 0.5f),
    choice("nami.tiller", "steps", 0.25f), choice("nami.tiller", "axis", 0.3f), choice("nami.tiller", "way", 0.3f),

    // A cloud stays a cloud: grains long and thick enough to hold a note, a slow crawl or none,
    // and seldom on the clock, which makes it a rhythm.
    amount("nami.silt", "size", 0.35f, 0.9f), amount("nami.silt", "density", 0.5f, 1.f),
    amount("nami.silt", "scan", 0.35f, 0.65f), amount("nami.silt", "scatter", 0.2f, 0.8f),
    amount("nami.silt", "spread", 0.3f, 1.f), amount("nami.silt", "waver", 0.f, 0.25f, 2.f),
    amount("nami.silt", "reverse", 0.f, 0.6f), amount("nami.silt", "shape", 0.2f, 0.8f),
    amount("nami.silt", "tone", 0.55f, 1.f), choice("nami.silt", "interval", 0.3f),
    amount("nami.silt", "share", 0.1f, 0.6f), amount("nami.silt", "timing", 0.f, 0.8f),
    choice("nami.silt", "clock", 0.15f),

    // Any module: the AMP page every synth has, and ids that mean the same everywhere.
    amount("", "attack", 0.f, 0.62f, 2.f), amount("", "decay", 0.3f, 0.85f), amount("", "sustain", 0.3f, 1.f),
    amount("", "release", 0.15f, 0.8f), keep("", "mode"), keep("", "glide"), keep("", "velocity"),
    keep("", "volume"), keep("", "level"), keep("", "gain"), keep("", "sample"), keep("", "tune"), keep("", "pitch"),
    keep("", "hold"), keep("", "polarity"), keep("", "trigger"), amount("", "mix", 0.15f, 0.55f),
    amount("", "feedback", 0.f, 0.65f), amount("", "cutoff", 0.35f, 0.9f), amount("", "tone", 0.2f, 0.85f),
};

const Limit* limitOf(const ModuleInfo& info, const ParamInfo& p) {
    for (const Limit& l : kLimits)
        if ((!l.module[0] || std::strcmp(l.module, info.id) == 0) && std::strcmp(l.param, p.id) == 0) return &l;
    return nullptr;
}

struct Dice {
    uint32_t x;
    explicit Dice(uint32_t seed) : x((seed ^ 0x9E3779B9u) | 1u) {
        for (int i = 0; i < 4; ++i) next();
    }
    float next() {   // 0..1
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        return float(x >> 8) / 16777216.f;
    }
};

}  // namespace

int rollPage(const ModuleInfo& info, int page, uint32_t seed, float* params) {
    if (page < 0 || page >= info.pageCount) return 0;
    Dice dice(seed);
    int movable = 0;
    for (int i = page * kParamsPerPage; i < (page + 1) * kParamsPerPage; ++i) {
        const ParamInfo* p = paramAt(info, i);
        if (!p || hostCell(info, i)) continue;
        const float a = dice.next(), b = dice.next();   // drawn for every cell, so a kept one shifts no other
        const Limit* l = limitOf(info, *p);
        if (p->curve == ParamCurve::Stepped) {
            if (p->steps < 2 || (l && l->lo > l->hi)) continue;
            ++movable;
            if (a >= (l ? l->chance : 0.3f)) continue;
            const int now = stepOf(params[i], p->steps);
            const uint32_t good = l ? l->choices : 0u;
            auto allowed = [&](int k) { return k != now && (good == 0u || (k < 32 && (good >> k & 1u))); };
            int n = 0;
            for (int k = 0; k < p->steps; ++k) n += allowed(k) ? 1 : 0;
            if (n == 0) continue;
            int pick = clamp(int(b * float(n)), 0, n - 1);
            for (int k = 0; k < p->steps; ++k) {
                if (!allowed(k) || pick-- > 0) continue;
                params[i] = float(k) / float(p->steps - 1);
                break;
            }
            continue;
        }
        const float lo = l ? l->lo : 0.05f, hi = l ? l->hi : 0.9f;
        if (lo > hi) continue;
        ++movable;
        // Whole two hundredths, the D-pad's steps, so a rolled value can be stepped back to by hand.
        const float v = lo + (hi - lo) * (l && l->lean > 1.f ? a * a : a);
        params[i] = float(std::lround(v * 200.f)) / 200.f;
    }
    return movable;
}

bool Roller::here(const Studio& s, int slot, int page) const {
    return track_ == s.focus() && slot_ == slot && page_ == page && swaps_ == s.doc.soundSwaps(track_);
}

int Roller::depth(const Studio& s, int slot, int page) const { return here(s, slot, page) ? (int)back_.size() : 0; }

void Roller::put(Studio& s, const float* values, const char* label) {
    Sound snd = s.doc.project().sounds[(size_t)track_];
    ModuleState& ms = moduleSlot(snd, slot_);
    for (int i = 0; i < kParamsPerPage; ++i) ms.params[(size_t)(page_ * kParamsPerPage + i)] = values[i];
    s.doc.setSoundInRun(track_, snd, label, run_);
    swaps_ = s.doc.soundSwaps(track_);
}

void Roller::roll(Studio& s, int slot, int page, const ModuleInfo& info) {
    const ModuleState& ms = moduleSlot(s.doc.project().sounds[(size_t)s.focus()], slot);
    std::array<float, kParamsPerModule> next = ms.params;
    // A seed from the clock and a count: scripted runs, whose clock is their own, roll the same.
    const uint32_t seed = uint32_t(s.time * 1000.0) * 2654435761u + ++count_ * 40503u;
    if (rollPage(info, page, seed, next.data()) == 0) {
        s.say("nothing to roll on this page");
        return;
    }
    if (!here(s, slot, page) || back_.empty()) {
        track_ = s.focus();
        slot_ = slot;
        page_ = page;
        run_ = s.doc.newRun();
        back_.clear();
    }
    Values was;
    for (int i = 0; i < kParamsPerPage; ++i) was[(size_t)i] = ms.params[(size_t)(page * kParamsPerPage + i)];
    if ((int)back_.size() == kMaxBack) back_.erase(back_.begin() + 1);   // the first is kept: the way home
    back_.push_back(was);
    put(s, next.data() + page * kParamsPerPage, "roll");
    s.say("roll " + std::to_string(back_.size()));
}

void Roller::back(Studio& s, int slot, int page) {
    if (depth(s, slot, page) == 0) {
        s.say("no roll to go back from");
        return;
    }
    const Values was = back_.back();
    back_.pop_back();
    put(s, was.data(), "roll");
    s.say(back_.empty() ? std::string("before the rolls") : "back to roll " + std::to_string(back_.size()));
}

}  // namespace nr
