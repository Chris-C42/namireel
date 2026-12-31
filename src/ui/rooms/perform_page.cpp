// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/rooms/perform_page.h"

#include <cmath>
#include <cstdio>

#include "audio/engine.h"
#include "model/phrase.h"

namespace nr {

namespace {

struct Range {
    const char* name;
    int lo, hi;      // the values a cell can take
    int steps;       // 0: continuous (moved at a rate); otherwise a selector of hi - lo + 1
    int def;
};

// [page][row][hue], in the order of the header.
const Range kCells[PerformPage::kPages][2][4] = {
    {{{"strum", 0, kStrumModes - 1, kStrumModes, 0},
      {"speed", kMinStrumMs, kMaxStrumMs, 0, 30},
      {"slop", 0, kMaxSlop, 0, 0},
      {"octave", -PerformPage::kMaxOctave, PerformPage::kMaxOctave, 2 * PerformPage::kMaxOctave + 1, 0}},
     {{"arp", 0, kArpModes - 1, kArpModes, 0},
      {"rate", 0, kArpRates - 1, kArpRates, 3},
      {"octaves", 1, kMaxArpOctaves, kMaxArpOctaves, 1},
      {"gate", kMinArpGate, kMaxArpGate, 0, 50}}},
    {{{"phrase", 0, 2, 3, 0}, {"let go", 0, 1, 2, 0}, {"lane", 0, 1, 2, 0}, {"marks", 0, 1, 2, 1}},
     {{"take", 0, 1, 2, 0},
      {"length", 0, kPhraseLengths - 1, kPhraseLengths, 0},
      {"snap", 0, kPhraseSnaps - 1, kPhraseSnaps, 3},
      {nullptr, 0, 0, 2, 0}}},
};

const Range& rangeOf(int page, int row, int hue) { return kCells[page & 1][row & 1][hue & 3]; }

const PerformSettings& settingsOf(const Studio& s) { return s.doc.project().sounds[size_t(s.focus())].perform; }

}  // namespace

int PerformPage::value(const Studio& s, int page, int row, int hue) const {
    const Sound& sound = s.doc.project().sounds[size_t(s.focus())];
    const PerformSettings& p = sound.perform;
    if (page == 1) {
        const PhraseTakes& takes = s.doc.project().phrases[size_t(s.focus())];
        if (row == 0) {
            switch (hue) {
            case 0:
                if (recTrack_ == s.focus()) return kPhraseRecord;
                return p.phrase && takes.current() ? kPhraseOn : kPhraseOff;
            case 1: return p.phraseFinish ? 1 : 0;
            case 2: return p.playLane ? 1 : 0;
            default: return p.marks ? 1 : 0;
            }
        }
        switch (hue) {
        case 0: return takes.now & 1;
        case 1: return p.phraseLength;
        case 2: return p.phraseSnap;
        default: return 0;
        }
    }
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

bool PerformPage::setValue(Studio& s, int page, int row, int hue, int v) {
    const Range& r = rangeOf(page, row, hue);
    if (!r.name) return false;
    v = clamp(v, r.lo, r.hi);
    if (v == value(s, page, row, hue)) return false;
    if (page == 0 && row == 0 && hue == 3) {
        // The track's octave is the sound's, as L1 / R1 on the keys set it (and a patch keeps).
        s.doc.setSoundOctave(s.focus(), v);
        return true;
    }
    if (page == 1 && row == 0 && hue == 0) return setPhraseCell(s, v);
    if (page == 1 && row == 1 && hue == 0) {
        PhraseTakes takes = s.doc.project().phrases[size_t(s.focus())];
        if (!takes.take[v]) {
            s.say("only one phrase recorded yet");
            return false;
        }
        takes.now = uint8_t(v);
        s.doc.setPhrases(s.focus(), takes);
        return true;
    }
    PerformSettings p = settingsOf(s);
    if (page == 1) {
        if (row == 0) {
            switch (hue) {
            case 1: p.phraseFinish = v == 1; break;
            case 2:
                p.playLane = v == 1;
                if (p.playLane && s.arr().chords.empty()) s.say("no chords on the lane yet");
                break;
            default: p.marks = v == 1; break;
            }
        } else if (hue == 1) {
            p.phraseLength = uint8_t(v);
        } else {
            p.phraseSnap = uint8_t(v);
        }
    } else if (row == 0) {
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

// ---- the phrase ----

bool PerformPage::setPhraseCell(Studio& s, int v) {
    const int was = value(s, 1, 0, 0);
    const bool have = bool(s.doc.project().phrases[size_t(s.focus())].current());
    if (v == kPhraseOn && was == kPhraseOff && !have) v = kPhraseRecord;   // nothing to turn on yet
    PerformSettings p = settingsOf(s);
    if (v == kPhraseRecord) {
        if (recTrack_ >= 0) stopListening(s, false);
        if (p.arp != ArpMode::Off) {   // its steps are not what the player plays
            p.arpLast = p.arp;
            p.arp = ArpMode::Off;
            s.doc.setSoundPerform(s.focus(), p);
        }
        recId_ = (recId_ + 1) % 30000;
        wanted_ = recId_;
        s.engine.recordPhrase(s.focus(), recId_);
        recTrack_ = s.focus();
        s.say("play the phrase: a bar's rest ends it");
        return true;
    }
    if (was == kPhraseRecord) {
        stopListening(s, v == kPhraseOn);
        if (v == kPhraseOn) return true;   // on when what was played comes in
    }
    p = settingsOf(s);
    if (v == kPhraseOn && p.arp != ArpMode::Off) {
        p.arpLast = p.arp;
        p.arp = ArpMode::Off;
    }
    p.phrase = v == kPhraseOn;
    s.doc.setSoundPerform(s.focus(), p);
    return true;
}

void PerformPage::stopListening(Studio& s, bool keep) {
    if (recTrack_ < 0) return;
    if (!keep) wanted_ = -1;
    s.engine.recordPhrase(-1);
    recTrack_ = -1;
}

void PerformPage::phrasePlayed(Studio& s, const PlayedPhrase& played) {
    if (played.id != wanted_) return;   // thrown away, or another tape's
    wanted_ = -1;
    if (recTrack_ == played.track) recTrack_ = -1;
    if (played.track < 0 || played.track >= kTracks) return;
    const Arrangement& a = s.arr();
    const Phrase made = makePhrase(played, a.root, a.scale, int32_t(s.ticksPerBar()));
    if (made.count == 0) {
        s.say("no phrase: nothing was played");
        return;
    }
    // Into the take not in use, so the phrase before it stays one step away.
    PhraseTakes takes = s.doc.project().phrases[size_t(played.track)];
    if (takes.current()) takes.now ^= 1u;
    takes.take[takes.now & 1] = std::make_shared<const Phrase>(made);
    s.doc.setPhrases(played.track, takes);
    PerformSettings p = s.doc.project().sounds[size_t(played.track)].perform;
    p.arp = ArpMode::Off;
    p.phrase = true;
    s.doc.setSoundPerform(played.track, p);
    const int bars = int(made.length / s.ticksPerBar());
    char buf[64];
    std::snprintf(buf, sizeof buf, "phrase %c: %d %s, %d %s", 'A' + (takes.now & 1), bars, bars == 1 ? "bar" : "bars",
                  int(made.count), made.count == 1 ? "note" : "notes");
    s.say(buf);
}

void PerformPage::forget(Studio& s) {
    valid_ = false;
    page_ = 0;
    stopListening(s, false);
}

// ---- the cells ----

CellInfo PerformPage::cell(const Studio& s, int page, int row, int hue) const {
    CellInfo c;
    const Range& r = rangeOf(page, row, hue);
    c.name = r.name;
    c.steps = r.steps;
    // What does nothing as things stand is drawn without its colour: with the arpeggio off,
    // its rate, octaves, and gate; with it on, the strum it wins over; the phrase's own settings
    // while it is off.
    const bool arp = settingsOf(s).arp != ArpMode::Off;
    if (page == 1) {
        if (row == 1 || hue == 1) c.inactive = value(s, 1, 0, 0) != kPhraseOn;
        return c;
    }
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

float PerformPage::norm(const Studio& s, int page, int row, int hue) const {
    const Range& r = rangeOf(page, row, hue);
    return r.hi > r.lo ? float(value(s, page, row, hue) - r.lo) / float(r.hi - r.lo) : 0.f;
}

std::string PerformPage::text(const Studio& s, int page, int row, int hue) const {
    const int v = value(s, page, row, hue);
    char buf[24];
    if (page == 1) {
        if (row == 0) {
            switch (hue) {
            case 0: return v == kPhraseRecord ? "record" : (v == kPhraseOn ? "on" : "off");
            case 1: return v ? "finishes" : "stops";
            case 2: return v ? "plays" : "off";
            default: return v ? "on" : "off";
            }
        }
        switch (hue) {
        case 0: return v ? "B" : "A";
        case 1: return phraseLengthName(v);
        case 2: return phraseSnapName(v);
        default: return "";
        }
    }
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

bool PerformPage::nudge(Studio& s, int page, int row, int hue, float delta) {
    const Range& r = rangeOf(page, row, hue);
    if (r.steps > 0) return false;
    // A slow push adds less than one whole millisecond or per cent a frame: keep the rest.
    float& carry = carry_[page & 1][row & 1][hue & 3];
    carry += delta * float(r.hi - r.lo);
    const int whole = int(carry);   // towards zero
    if (whole == 0) return false;
    carry -= float(whole);
    return setValue(s, page, row, hue, value(s, page, row, hue) + whole);
}

bool PerformPage::step(Studio& s, int page, int row, int hue, int steps) {
    return setValue(s, page, row, hue, value(s, page, row, hue) + steps);
}

bool PerformPage::reset(Studio& s, int page, int row, int hue) {
    return setValue(s, page, row, hue, rangeOf(page, row, hue).def);
}

void PerformPage::sync(Studio& s) {
    for (int t = 0; t < kTracks; ++t) {
        const PerformSettings& p = s.doc.project().sounds[size_t(t)].perform;
        if (valid_ && samePerform(p, sent_[t])) continue;
        s.engine.setPerform(t, p);
        sent_[t] = p;
    }
    valid_ = true;
    // The phrase: what was played has come in, or the hands went to another track, which ends it.
    PlayedPhrase played;
    while (s.engine.pollPhrase(played)) phrasePlayed(s, played);
    if (recTrack_ >= 0 && s.focus() != recTrack_) stopListening(s, true);
}

}  // namespace nr
