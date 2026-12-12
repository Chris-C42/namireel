// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/rooms/perform_page.h"

#include <cmath>
#include <cstdio>

#include "audio/engine.h"

namespace nr {

namespace {

struct Range {
    const char* name;
    int lo, hi;      // the values a cell can take
    int steps;       // 0: continuous (moved at a rate); otherwise a selector of hi - lo + 1
    int def;
};

// [row][hue], in the order of the header.
const Range kCells[2][4] = {
    {{"strum", 0, kStrumModes - 1, kStrumModes, 0},
     {"speed", kMinStrumMs, kMaxStrumMs, 0, 30},
     {"slop", 0, kMaxSlop, 0, 0},
     {"octave", -PerformPage::kMaxOctave, PerformPage::kMaxOctave, 2 * PerformPage::kMaxOctave + 1, 0}},
    {{"arp", 0, kArpModes - 1, kArpModes, 0},
     {"rate", 0, kArpRates - 1, kArpRates, 3},
     {"octaves", 1, kMaxArpOctaves, kMaxArpOctaves, 1},
     {"gate", kMinArpGate, kMaxArpGate, 0, 50}},
};

const Range& rangeOf(int row, int hue) { return kCells[row & 1][hue & 3]; }

}  // namespace

int PerformPage::value(const Studio& s, int row, int hue) const {
    const Sound& sound = s.doc.project().sounds[size_t(s.focus())];
    const PerformSettings& p = sound.perform;
    if (row == 0) {
        switch (hue) {
        case 0: return int(p.strum);
        case 1: return p.strumMs;
        case 2: return p.slop;
        default: return sound.octave;
        }
    }
    switch (hue) {
    case 0: return int(p.arp);
    case 1: return p.arpRate;
    case 2: return p.arpOctaves;
    default: return p.arpGate;
    }
}

bool PerformPage::setValue(Studio& s, int row, int hue, int v) {
    const Range& r = rangeOf(row, hue);
    v = clamp(v, r.lo, r.hi);
    if (v == value(s, row, hue)) return false;
    if (row == 0 && hue == 3) {
        // The track's octave is the sound's, as L1 / R1 on the keys set it (and a patch keeps).
        s.doc.setSoundOctave(s.focus(), v);
        return true;
    }
    PerformSettings p = s.doc.project().sounds[size_t(s.focus())].perform;
    if (row == 0) {
        switch (hue) {
        case 0: p.strum = StrumMode(v); break;
        case 1: p.strumMs = uint8_t(v); break;
        default: p.slop = uint8_t(v); break;
        }
    } else {
        switch (hue) {
        case 0: p.arp = ArpMode(v); break;
        case 1: p.arpRate = uint8_t(v); break;
        case 2: p.arpOctaves = uint8_t(v); break;
        default: p.arpGate = uint8_t(v); break;
        }
    }
    s.doc.setSoundPerform(s.focus(), p);
    return true;
}

CellInfo PerformPage::cell(const Studio& s, int, int row, int hue) const {
    CellInfo c;
    const Range& r = rangeOf(row, hue);
    c.name = r.name;
    c.steps = r.steps;
    // What does nothing as things stand is drawn without its colour: with the arpeggio off,
    // its rate, octaves, and gate; with it on, the strum it wins over.
    const bool arp = s.doc.project().sounds[size_t(s.focus())].perform.arp != ArpMode::Off;
    if (row == 1 && hue > 0) c.inactive = !arp;
    if (row == 0 && hue < 2) c.inactive = arp;
    return c;
}

void PerformPage::toggleArp(Studio& s) {
    PerformSettings p = s.doc.project().sounds[size_t(s.focus())].perform;
    const ArpMode back = arpComesBack(p);
    p.arp = p.arp == ArpMode::Off ? back : ArpMode::Off;
    p.arpLast = back;
    s.doc.setSoundPerform(s.focus(), p);
    char buf[32];
    std::snprintf(buf, sizeof buf, "arp %s", arpModeName(s.doc.project().sounds[size_t(s.focus())].perform.arp));
    s.say(buf);
}

float PerformPage::norm(const Studio& s, int, int row, int hue) const {
    const Range& r = rangeOf(row, hue);
    return r.hi > r.lo ? float(value(s, row, hue) - r.lo) / float(r.hi - r.lo) : 0.f;
}

std::string PerformPage::text(const Studio& s, int, int row, int hue) const {
    const int v = value(s, row, hue);
    char buf[24];
    if (row == 0) {
        switch (hue) {
        case 0: return strumModeName(StrumMode(v));
        case 1: std::snprintf(buf, sizeof buf, "%d ms", v); return buf;
        case 2: std::snprintf(buf, sizeof buf, "%d %%", v); return buf;
        default:
            if (v == 0) return "0";
            std::snprintf(buf, sizeof buf, "%+d", v);
            return buf;
        }
    }
    switch (hue) {
    case 0: return arpModeName(ArpMode(v));
    case 1: return arpRateName(v);
    case 2: std::snprintf(buf, sizeof buf, "%d", v); return buf;
    default: std::snprintf(buf, sizeof buf, "%d %%", v); return buf;
    }
}

bool PerformPage::nudge(Studio& s, int, int row, int hue, float delta) {
    const Range& r = rangeOf(row, hue);
    if (r.steps > 0) return false;
    // A slow push adds less than one whole millisecond or per cent a frame: keep the rest.
    float& carry = carry_[row & 1][hue & 3];
    carry += delta * float(r.hi - r.lo);
    const int whole = int(carry);   // towards zero
    if (whole == 0) return false;
    carry -= float(whole);
    return setValue(s, row, hue, value(s, row, hue) + whole);
}

bool PerformPage::step(Studio& s, int, int row, int hue, int steps) {
    return setValue(s, row, hue, value(s, row, hue) + steps);
}

bool PerformPage::reset(Studio& s, int, int row, int hue) {
    return setValue(s, row, hue, rangeOf(row, hue).def);
}

void PerformPage::sync(Studio& s) {
    for (int t = 0; t < kTracks; ++t) {
        const PerformSettings& p = s.doc.project().sounds[size_t(t)].perform;
        if (valid_ && samePerform(p, sent_[t])) continue;
        s.engine.setPerform(t, p);
        sent_[t] = p;
    }
    valid_ = true;
}

}  // namespace nr
