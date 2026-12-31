// SPDX-License-Identifier: GPL-3.0-or-later
// SOUND: the focused track's sound. Pages: the instrument's own (for Tide: ENGINE, AMP), then
// FX 1, then FX 2, then MOD A and MOD B (the two modulation sources), then PATCH. The scene is
// the module's illustration; on a MOD page it is the source's picture beside the list of what
// that source moves (ui/sound/mod_view.h); on PATCH it is the patch list
// (ui/sound/patch_browser.h).
//
// Here R2 toggles the second row and the D-pad nudges the last-touched parameter (the Desk
// does both). Select + D-pad up / down changes the module in the page's slot, as one undo
// step: every synth, then every drum module, for the instrument; nothing, then every effect,
// for an effect slot; nothing, then every source, for MOD A and MOD B. A module that comes back
// to a slot comes back as it was set when it left (Studio::shelf). Select + D-pad left / right
// loads the previous or next patch.
//
// Modulation depths: L3 is source A, R3 is source B. A tap of L3 latches depth mode for A, a
// tap of R3 for B: the page's cells become the depths of their parameters, how far that
// source moves each one, -100 % to +100 %, and everything that moves a value moves the depth
// instead: both sticks, fine adjust, the D-pad nudge, and Select + a colour (back to 0).
// Another tap of the same click leaves; a tap of the other click switches to the other source.
// Holding a click instead is a momentary depth mode for its source while it is down; the
// clicked stick's own thumb is on it, so that stick's two cells are left alone: hold L3 and
// push the right stick for white and orange, hold R3 and push the left stick for blue and
// green. Depth mode belongs to the page it was latched on. It works on instrument and effect
// pages for either source, and on MOD A for source B only (how far B moves A); nothing moves B.
// Selectors have no depth. A depth is set like a knob: no undo step. Every modulated parameter
// wears its sweep in the parameter band at all times (kit::CellView): what the two sources
// reach together, each source's own strip, and a ring where it is now.
//
// Two lists come up over the scene:
//   - the pick list, while Select is held: the slot's modules, the one in the slot marked,
//     and the track's patch. It shows once Select has been held alone for kPickDelay, or at
//     once with the first Select + D-pad press; a press of anything else during the hold
//     (F2 for redo, a colour for reset, Start) keeps it away, so those chords never flash it;
//   - on Drift's engine page (and Silt's), the sample list, while the SAMPLE cell is being changed
//     and for kSampleLinger after. A tap of Y while it is up opens the record panel.
//
// Wave 11: Select + R1 rolls the page's parameters and Select + L1 goes back through the rolls
// (ui/sound/randomise.h). On PATCH the white cell picks one of the track's quick slots, Select
// shows them, Select + A keeps the track's sound in it, and Select + B held empties it
// (ui/sound/quick_slots.h).
//
// On the MOD page of a Tiller, the stick motion source, a click of L3 records a gesture
// (ui/sound/motion_record.h): while it is armed or recording the sticks are the gesture's.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

#include "engines/inst/drift.h"
#include "engines/inst/flotsam.h"
#include "engines/inst/sample_library.h"
#include "ui/kit/draw.h"
#include "ui/kit/keyboard.h"
#include "ui/rooms/desk.h"
#include "ui/rooms/moves.h"
#include "ui/scene.h"
#include "ui/sound/kit_ui.h"
#include "ui/sound/mod_view.h"
#include "ui/sound/motion_record.h"
#include "ui/sound/patch_browser.h"
#include "ui/sound/quick_slots.h"
#include "ui/sound/randomise.h"
#include "ui/sound/record_panel.h"
#include "ui/sound/sound_lists.h"

namespace nr {

namespace {

constexpr float kFineStep = 0.005f;
constexpr double kPickDelay = 0.4;      // Select held alone this long shows the pick list
constexpr double kPickFade = 0.1;       // ... and it fades in over this
constexpr double kSampleLinger = 1.2;   // the sample list stays this long after the last change
constexpr double kSampleFade = 0.25;    // ... fading out over the end of it
constexpr double kHearAfter = 0.15;     // a highlighted sample is heard once it has rested this long
constexpr double kClickTap = 0.3;       // L3 or R3 let go within this, nothing else done: a tap (latch)
constexpr double kClickQuiet = 0.25;    // after a stick click is let go, its stick leaves the cells alone this long
constexpr float kDepthStick = 2.f;      // a depth's whole range (-1..1) is twice a value's (0..1)
constexpr int kMaxPages = kSoundSlots * kPagesPerModule + 1;
constexpr int kPatchSlot = -1;

bool isModSlot(int slot) { return slot == kSlotMod || slot == kSlotModB; }

struct SoundPage {
    int slot = 0;                       // kSlotInstrument .. kSlotModB, or kPatchSlot
    int modPage = 0;                    // page within the module
    const ModuleInfo* info = nullptr;   // nullptr: empty slot, unknown module, or PATCH
    bool patch() const { return slot == kPatchSlot; }
    // Whether this page's parameters can carry depths for a source (kModA, kModB): the
    // instrument's and the effects' for either, source A's own for B only, B's for neither.
    bool takesDepth(int source) const {
        if (!info) return false;
        if (slot >= kSlotInstrument && slot <= kSlotFx2) return source == kModA || source == kModB;
        return slot == kSlotMod && source == kModB;
    }
};

const char* slotLabel(int slot) {
    switch (slot) {
    case kSlotInstrument: return "instrument";
    case kSlotFx1: return "fx 1";
    case kSlotFx2: return "fx 2";
    case kSlotModB: return "mod b";
    default: return "mod a";
    }
}

// Depth editing: L3 (source A) or R3 (source B) held, or latched by a tap of either
// (SoundRoom::stickClick).
struct DepthKeys {
    int latched = -1;                      // the source a tap latched (kModA, kModB), or -1
    int latchPage = -1;
    double downAt[2] = {-1.0, -1.0};       // when L3 and R3 last went down
    double quietUntil[2] = {-1.0, -1.0};   // left stick, right stick: see kClickQuiet
    double changedAt = -1.0;               // when a depth last changed
    // The source whose depths are being set now, or -1: a held click's own (the later one if
    // both are down), otherwise the latched one.
    int source(const Studio& s) const {
        // L2 borrowing PLAY to try the sound: a latched depth mode stays in sight.
        if (s.play) return s.in.play ? -1 : latched;
        const bool l = s.isHeld(Btn::L3), r = s.isHeld(Btn::R3);
        if (l && r) return downAt[1] > downAt[0] ? kModB : kModA;
        if (l) return kModA;
        if (r) return kModB;
        return latched;
    }
    bool held(const Studio& s) const { return s.isHeld(Btn::L3) || s.isHeld(Btn::R3); }
    // The stick under a held (or just let go) click moves none of its two cells.
    bool stickResting(const Studio& s, int hue) const {
        const int stick = hue < 2 ? 0 : 1;
        return s.isHeld(stick == 0 ? Btn::L3 : Btn::R3) || s.time < quietUntil[stick];
    }
};

// Drift or Silt: one sample across the keys, chosen in the same cell the same way.
bool isSampler(const ModuleInfo* m) {
    return m && (std::strcmp(m->id, "nami.drift") == 0 || std::strcmp(m->id, "nami.silt") == 0);
}
bool isFlotsam(const ModuleInfo* m) { return m && std::strcmp(m->id, "nami.flotsam") == 0; }

bool isDpad(Btn b) { return b == Btn::Up || b == Btn::Down || b == Btn::Left || b == Btn::Right; }

// The cell that picks a sample from the library (wave 6): Drift's SAMPLE, and the sample kit's
// pad page's. Either steps through every sample in the library, then a "record" row.
bool sampleCell(const SoundPage& p, int index) {
    return p.slot == 0 && ((isSampler(p.info) && index == Drift::kSample) || (isFlotsam(p.info) && index == Flotsam::kSample));
}
// A cell of the sample kit that the host keeps (ModuleInfo::hostCells): the pad cells, which
// show the pad the pages are on, and the kit page's kit and chop.
bool kitCell(const SoundPage& p, int index) { return p.slot == 0 && isFlotsam(p.info) && hostCell(*p.info, index); }
// Whether a cell can carry a modulation depth: not a selector, and not a cell the host keeps.
bool depthable(const SoundPage& p, const ParamInfo* pi, int index) {
    return soundui::modulatable(pi) && !(p.info && hostCell(*p.info, index));
}

// The pages of the focused track's sound, in order: the five slots' pages, then PATCH.
int soundPages(const Studio& s, SoundPage* out) {
    const Sound& snd = s.doc.project().sounds[(size_t)s.focus()];
    int n = 0;
    for (int slot = 0; slot < kSoundSlots; ++slot) {
        const ModuleState& ms = moduleSlot(snd, slot);
        const ModuleInfo* info = ms.id.empty() ? nullptr : s.registry.find(ms.id.c_str());
        const int pages = info ? clamp(info->pageCount, 1, kPagesPerModule) : 1;
        for (int p = 0; p < pages; ++p) {
            out[n].slot = slot;
            out[n].modPage = p;
            out[n].info = info;
            ++n;
        }
    }
    out[n] = SoundPage();
    out[n].slot = kPatchSlot;
    return n + 1;
}

// The modules that can go in a slot, in the order Select + D-pad steps through them: every
// synth, then every drum module, for the instrument; nothing, then every effect, for FX;
// nothing, then every source, for MOD A and MOD B. Returns the index of the first drum module
// (where the list's divider goes), or -1.
int slotChoices(const Studio& s, int slot, std::vector<const ModuleInfo*>& out) {
    out.clear();
    if (slot == 0) {
        for (int i = 0; i < s.registry.count(ModuleKind::Synth); ++i) out.push_back(s.registry.at(ModuleKind::Synth, i));
        const int drums = (int)out.size();
        for (int i = 0; i < s.registry.count(ModuleKind::Drum); ++i) out.push_back(s.registry.at(ModuleKind::Drum, i));
        return drums < (int)out.size() ? drums : -1;
    }
    const ModuleKind kind = isModSlot(slot) ? ModuleKind::Mod : ModuleKind::Effect;
    out.push_back(nullptr);
    for (int i = 0; i < s.registry.count(kind); ++i) out.push_back(s.registry.at(kind, i));
    return -1;
}

int choiceOf(const std::vector<const ModuleInfo*>& choices, const std::string& id) {
    for (size_t i = 0; i < choices.size(); ++i) {
        if (!choices[i] && id.empty()) return (int)i;
        if (choices[i] && id == choices[i]->id) return (int)i;
    }
    return -1;
}

class SoundPages : public PageModel {
public:
    PatchBrowser* browser = nullptr;
    SlotKeeper* slots = nullptr;
    DepthKeys* keys = nullptr;
    bool took_[4] = {false, false, false, false};   // the stick is (or was) recording a move

    // The source whose depths are being set on this page now, or -1.
    int depthSource(const Studio& s, int page) const {
        const int src = keys ? keys->source(s) : -1;
        return src >= 0 && at(s, page).takesDepth(src) ? src : -1;
    }
    bool depthOn(const Studio& s, int page) const { return depthSource(s, page) >= 0; }

    float depth(const Studio& s, int slot, int index, int source) const {
        const ModuleState& m = moduleSlot(s.doc.project().sounds[(size_t)s.focus()], slot);
        return (source == kModB ? m.depthB : m.depth)[(size_t)index];
    }

    // Sets a depth. Whole per cents from the D-pad (`round`), anything from a stick.
    bool setDepth(Studio& s, int slot, int index, float d, bool round, int source) {
        d = clamp(d, -1.f, 1.f);
        if (round) d = float(std::lround(d * 100.f)) / 100.f;
        if (d > -0.0005f && d < 0.0005f) d = 0.f;
        const float before = depth(s, slot, index, source);
        s.doc.setDepth(s.focus(), slot, index, d, source);
        const bool changed = depth(s, slot, index, source) != before;
        if (changed && keys) keys->changedAt = s.time;
        return changed;
    }

    SoundPage at(const Studio& s, int page) const {
        SoundPage pages[kMaxPages];
        const int n = soundPages(s, pages);
        return pages[clamp(page, 0, n - 1)];
    }

    const ParamInfo* param(const Studio& s, int page, int row, int hue, int* index, int* slot) const {
        const SoundPage p = at(s, page);
        if (!p.info) return nullptr;
        const PageInfo& pi = p.info->pages[p.modPage];
        const ParamInfo* info = row == 0 ? &pi.main[hue & 3] : &pi.alt[hue & 3];
        if (!info->id) return nullptr;
        if (index) *index = paramIndex(p.modPage, row, hue & 3);
        if (slot) *slot = p.slot;
        return info;
    }

    // The sound's own value. While F1 records what the hand does, the value played: a move is
    // taken up from what is heard.
    float value(const Studio& s, int slot, int index) const {
        float played = 0.f;
        if (takingMoves(s, s.focus()) && playedValue(s, s.focus(), slot, index, &played)) return played;
        return moduleSlot(s.doc.project().sounds[(size_t)s.focus()], slot).params[(size_t)index];
    }

    int pageCount(const Studio& s) const override {
        SoundPage pages[kMaxPages];
        return soundPages(s, pages);
    }

    std::string pageName(const Studio& s, int page) const override {
        const SoundPage p = at(s, page);
        if (p.patch()) return "patch";
        if (p.slot == 0) return p.info ? p.info->pages[p.modPage].name : "instrument";
        std::string name = slotLabel(p.slot);
        if (p.info && p.info->pageCount > 1) name += std::string(" ") + p.info->pages[p.modPage].name;
        return name;
    }

    CellInfo cell(const Studio& s, int page, int row, int hue) const override {
        CellInfo c;
        if (at(s, page).patch()) {
            // PATCH: blue picks the patch, green the filter, white the quick slot.
            if (row != 0 || !browser) return c;
            if (hue == 0) {
                const int n = (int)browser->shown().size();
                c.name = "patch";
                c.steps = n > 2 ? n : 2;
            } else if (hue == 1) {
                c.name = "filter";
                c.steps = kPatchFilters;
            } else if (hue == 2 && slots) {
                c.name = "slot";
                c.steps = kQuickSlots;
            }
            return c;
        }
        int index = 0;
        const ParamInfo* p = param(s, page, row, hue, &index, nullptr);
        if (!p) return c;
        c.name = p->name;
        c.steps = p->curve == ParamCurve::Stepped ? p->steps : 0;
        c.bipolar = p->bipolar;
        const SoundPage sp = at(s, page);
        if (sampleCell(sp, index)) c.steps = (int)listed().size() + 1;   // and the "record" row
        else if (kitCell(sp, index) && index == Flotsam::kKit) c.steps = std::max(2, (int)sampleLibrary().kits().size());
        return c;
    }

    // ---- the samplers' cells (wave 6) ----

    const ModuleState& instrument(const Studio& s) const { return s.doc.project().sounds[(size_t)s.focus()].instrument; }

    // ---- choosing a sample (wave 7) ----
    // The sample list's highlight, which the cell moves: the sound changes only when A chooses
    // it. kNoCandidate: none (the highlight is the sound's own sample); kRecordRow: the "record"
    // row past the last sample.
    static constexpr int kNoCandidate = -1000, kRecordRow = -2;
    int candidate = kNoCandidate;
    double candidateAt = -1.0;   // when it last moved
    bool heard = true;           // it has been played since it moved
    bool recordArmed() const { return candidate == kRecordRow; }
    bool choosing() const { return candidate >= 0; }
    void forgetCandidate() {
        candidate = kNoCandidate;
        heard = true;
    }
    mutable std::vector<int> listed_;   // listed(), kept until the library changes
    mutable uint32_t listedRev_ = 0xFFFFFFFFu;
    mutable int listedCount_ = -1;

    // The samples the list shows, in library order: every one that is not gone.
    const std::vector<int>& listed() const {
        const SampleLibrary& lib = sampleLibrary();
        if (listedRev_ != lib.revision() || listedCount_ != lib.count()) {
            listed_.clear();
            for (int i = 0; i < lib.count(); ++i)
                if (!lib.gone(i)) listed_.push_back(i);
            listedRev_ = lib.revision();
            listedCount_ = lib.count();
        }
        return listed_;
    }
    int listPosition(int index) const {
        const std::vector<int>& l = listed();
        for (size_t i = 0; i < l.size(); ++i)
            if (l[i] == index) return int(i);
        return -1;
    }
    // What the cell and the list show: the highlight, or the sound's own sample.
    int shownSample(const Studio& s, const SoundPage& p) const { return candidate >= 0 ? candidate : sampleNow(s, p); }

    // A chooses the highlighted sample: the sound takes it (like a knob, no undo step).
    bool choose(Studio& s, const SoundPage& p) {
        if (candidate < 0) return false;
        const SampleLibrary& lib = sampleLibrary();
        if (!lib.raw(candidate)) {
            forgetCandidate();
            return false;
        }
        ModuleState ms = instrument(s);
        if (isSampler(p.info)) kitui::pinDrift(ms, candidate);
        else kitui::putKit(ms, kitui::withSample(kitui::kitRef(ms), kitui::shownPad(ms), lib.name(candidate)));
        s.doc.setModule(s.focus(), kSlotInstrument, ms);
        forgetCandidate();
        return true;
    }

    // The library index the page's sample cell shows, or -1 (with the name of a sample the sound
    // names that is not here in `missing`).
    int sampleNow(const Studio& s, const SoundPage& p, const char** missing = nullptr) const {
        const ModuleState& ms = instrument(s);
        if (missing) *missing = "";
        if (isSampler(p.info)) {
            const int k = kitui::driftSample(ms);
            if (k < 0 && missing && !ms.sample.empty()) *missing = ms.sample.c_str();
            return k;
        }
        const KitPad& pad = kitui::kitRef(ms).pads[(size_t)kitui::shownPad(ms)];
        const int k = sampleLibrary().find(pad.sample);
        if (k < 0 && missing && !pad.sample.empty()) *missing = pad.sample.c_str();
        return k;
    }

    // The cell moves the highlight through the list (wave 7): nothing changes in the sound until
    // A chooses. Past the last sample is the "record" row.
    bool stepSample(Studio& s, const SoundPage& p, int steps) {
        const std::vector<int>& l = listed();
        const int n = (int)l.size();
        const int own = sampleNow(s, p);
        const int cur = recordArmed() ? n : listPosition(candidate >= 0 ? candidate : own);
        const int next = cur < 0 ? (steps > 0 ? 0 : n) : clamp(cur + steps, 0, n);
        if (next == cur) return false;
        if (next == n) candidate = kRecordRow;
        else candidate = l[(size_t)next] == own ? kNoCandidate : l[(size_t)next];
        candidateAt = s.time;
        heard = candidate < 0;   // the sound's own sample, or the record row: nothing to hear
        return true;
    }

    // A pad cell: the shown pad's value in the kit (and the cells' copy of it); the blue cell
    // shows another pad.
    bool setKitCell(Studio& s, int index, float v) {
        ModuleState ms = instrument(s);
        if (index == Flotsam::kPad) {
            const int pad = stepOf(v, Flotsam::kPads);
            if (pad == kitui::shownPad(ms)) return false;
            kitui::showPad(ms, pad);
            s.doc.setModule(s.focus(), kSlotInstrument, ms);
            return true;
        }
        const int kv = kitui::valueOfCell(index);
        if (kv < 0) return false;
        KitState k = kitui::kitRef(ms);
        float& slotValue = k.pads[(size_t)kitui::shownPad(ms)].v[(size_t)kv];
        if (slotValue == v) return false;
        slotValue = v;
        kitui::putKit(ms, k);
        s.doc.setModule(s.focus(), kSlotInstrument, ms);
        return true;
    }

    // The kit cell: a kit folder onto the pads, one undo step each.
    bool stepKit(Studio& s, int steps) {
        const int kits = (int)sampleLibrary().kits().size();
        if (kits == 0) {
            s.say("no kit folders: a folder of wavs in samples is a kit");
            return false;
        }
        const ModuleState& ms = instrument(s);
        const int cur = kitui::kitFolderOf(kitui::kitRef(ms));
        const int next = cur < 0 ? (steps > 0 ? 0 : kits - 1) : clamp(cur + steps, 0, kits - 1);
        if (next == cur) return false;
        Sound snd = s.doc.project().sounds[(size_t)s.focus()];
        const int pad = kitui::shownPad(snd.instrument);
        kitui::putKit(snd.instrument, kitui::kitFromFolder(next));
        kitui::showPad(snd.instrument, pad);
        s.doc.setSound(s.focus(), snd, "kit");
        s.say("kit: " + sampleLibrary().kits()[(size_t)next].name);
        return true;
    }

    // The chop cell: off, 8, 16. Chopping cuts the shown pad's sample into that many even
    // slices across the first pads, one undo step.
    bool stepChop(Studio& s, int steps) {
        const ModuleState& ms0 = instrument(s);
        const KitState& kit = kitui::kitRef(ms0);
        const int cur = kit.chop >= 16 ? 2 : (kit.chop >= 8 ? 1 : 0);
        const int next = clamp(cur + steps, 0, 2);
        if (next == cur) return false;
        Sound snd = s.doc.project().sounds[(size_t)s.focus()];
        ModuleState& ms = snd.instrument;
        if (next == 0) {
            KitState k = kit;
            k.chop = 0;
            kitui::putKit(ms, k);
            s.doc.setModule(s.focus(), kSlotInstrument, ms);
            return true;
        }
        // The sample to chop: the shown pad's, or, when the kit is chopped already, the one it was.
        std::string sample = kit.chop > 0 ? kit.source : kit.pads[(size_t)kitui::shownPad(ms)].sample;
        if (sample.empty() || sampleLibrary().find(sample) < 0) {
            s.say("chop: put a sample on this pad first");
            return false;
        }
        const int slices = next == 2 ? 16 : 8;
        kitui::putKit(ms, kitui::chopped(kit, sample, slices));
        s.doc.setSound(s.focus(), snd, slices == 16 ? "chop 16" : "chop 8");
        s.say(std::string("chop: ") + kitui::shortName(sample) + (slices == 16 ? " in 16" : " in 8"));
        return true;
    }

    float norm(const Studio& s, int page, int row, int hue) const override {
        if (at(s, page).patch()) {
            if (row != 0 || !browser) return 0.f;
            if (hue == 0) {
                const int n = (int)browser->shown().size(), pos = browser->position();
                return n > 1 && pos >= 0 ? float(pos) / float(n - 1) : 0.f;
            }
            if (hue == 2 && slots) return float(slots->slot()) / float(kQuickSlots - 1);
            return hue == 1 ? float(browser->filter()) / float(kPatchFilters - 1) : 0.f;
        }
        // With depths showing too: the underline keeps the value, and the sweep band around it
        // (dressCells) shows what the depth does to it.
        int index = 0, slot = 0;
        if (!param(s, page, row, hue, &index, &slot)) return 0.f;
        const SoundPage sp = at(s, page);
        if (sampleCell(sp, index)) {
            const int n = (int)listed().size();
            const int k = recordArmed() ? n : listPosition(shownSample(s, sp));
            return n > 0 && k >= 0 ? float(k) / float(n) : 0.f;
        }
        if (kitCell(sp, index) && (index == Flotsam::kKit || index == Flotsam::kChop)) {
            const KitState& kit = kitui::kitRef(instrument(s));
            if (index == Flotsam::kChop) return kit.chop >= 16 ? 1.f : (kit.chop >= 8 ? 0.5f : 0.f);
            const int kits = (int)sampleLibrary().kits().size(), k = kitui::kitFolderOf(kit);
            return kits > 1 && k >= 0 ? float(k) / float(kits - 1) : 0.f;
        }
        return value(s, slot, index);
    }

    std::string text(const Studio& s, int page, int row, int hue) const override {
        const SoundPage sp = at(s, page);
        if (sp.patch()) {
            if (row != 0 || !browser) return "";
            if (hue == 0) {
                const PatchEntry* e = browser->highlighted();
                return e ? e->patch.name : "none";
            }
            if (hue == 2 && slots) return std::to_string(slots->slot() + 1);
            return hue == 1 ? browser->filterLabel(s, browser->filter()) : "";
        }
        int index = 0, slot = 0;
        const ParamInfo* p = param(s, page, row, hue, &index, &slot);
        if (!p) return "";
        const int src = depthSource(s, page);
        if (src >= 0) {
            if (!depthable(sp, p, index)) return "fixed";   // a selector, or a pad cell, has no depth
            char buf[16];
            soundui::depthText(depth(s, slot, index, src), buf, sizeof buf);
            return buf;
        }
        const float v = value(s, slot, index);
        if (sampleCell(sp, index)) {
            // The sample's name, not its slot number: the highlighted one while choosing.
            if (recordArmed()) return "record";
            const char* missing = "";
            const int k = candidate >= 0 ? candidate : sampleNow(s, sp, &missing);
            if (sampleLibrary().raw(k)) return soundui::sampleDisplayName(sampleLibrary().name(k).c_str());
            return missing[0] ? "missing" : "empty";
        }
        if (kitCell(sp, index)) {
            const KitState& kit = kitui::kitRef(instrument(s));
            switch (index) {
            case Flotsam::kKit: {
                const int k = kitui::kitFolderOf(kit);
                if (k >= 0) return sampleLibrary().kits()[(size_t)k].name;
                return kit.chop > 0 ? "chopped" : "own";
            }
            case Flotsam::kChop: return kit.chop >= 16 ? "16" : (kit.chop >= 8 ? "8" : "off");
            case Flotsam::kRate:
                if (v <= 0.0005f) return "off";
                break;
            case Flotsam::kDecay:
                if (v >= 0.999f) return "off";
                break;
            default: break;
            }
        }
        char buf[48];
        formatParam(*p, v, buf, sizeof buf);
        return buf;
    }

    bool set(Studio& s, int page, int row, int hue, float v) {
        int index = 0, slot = 0;
        if (!param(s, page, row, hue, &index, &slot)) return false;
        if (kitCell(at(s, page), index)) return setKitCell(s, index, clamp(v, 0.f, 1.f));
        const float before = value(s, slot, index);
        const ParamInfo* p = param(s, page, row, hue, &index, &slot);
        if (takingMoves(s, s.focus())) {
            // F1 is recording: a move, into the clip. The sound's own setting stays.
            v = clamp(v, 0.f, 1.f);
            s.moves->moveParam(s, slot, index, v, p && p->curve == ParamCurve::Stepped, false);
            return v != before;
        }
        float now = 0.f;
        if (p && clipValue(s, s.focus(), slot, index, &now)) {
            // Turned while a move plays it: the sound's own value, heard again when the clip ends.
            char buf[64];
            std::snprintf(buf, sizeof buf, "%s moves in the clip: f1 records over it", p->name);
            s.say(buf);
        }
        s.doc.setParam(s.focus(), slot, index, clamp(v, 0.f, 1.f));
        return value(s, slot, index) != before;
    }

    bool nudge(Studio& s, int page, int row, int hue, float delta) override {
        int index = 0, slot = 0;
        const ParamInfo* p = param(s, page, row, hue, &index, &slot);
        if (!p) return false;
        // The stick under a held stick click is the thumb's resting place, not a control.
        if (keys && keys->stickResting(s, hue)) return false;
        // A stick that was recording a move when F1 stopped does nothing more until it is let go, so
        // the sound's own setting does not run off with the end of the sweep.
        if (takingMoves(s, s.focus())) took_[hue & 3] = true;
        else if (took_[hue & 3]) return false;
        const int src = depthSource(s, page);
        if (src >= 0)
            return depthable(at(s, page), p, index) &&
                   setDepth(s, slot, index, depth(s, slot, index, src) + kDepthStick * delta, false, src);
        return set(s, page, row, hue, value(s, slot, index) + delta);
    }

    void released(Studio&, int, int, int hue) override { took_[hue & 3] = false; }

    bool step(Studio& s, int page, int row, int hue, int steps) override {
        if (at(s, page).patch()) {
            if (row != 0 || !browser || steps == 0) return false;
            if (hue == 0) return browser->move(s, steps);
            if (hue == 1) return browser->setFilter(s, browser->filter() + (steps > 0 ? 1 : -1));
            if (hue == 2 && slots) return slots->pick(s, slots->slot() + steps);
            return false;
        }
        int index = 0, slot = 0;
        const ParamInfo* p = param(s, page, row, hue, &index, &slot);
        if (!p) return false;
        const SoundPage sp = at(s, page);
        const int src = depthSource(s, page);
        if (src >= 0) {
            // One per cent a step, ten for D-pad up and down.
            return depthable(sp, p, index) &&
                   setDepth(s, slot, index, depth(s, slot, index, src) + 0.01f * float(steps), true, src);
        }
        if (steps == 0) return false;
        if (sampleCell(sp, index)) return stepSample(s, sp, steps);
        if (kitCell(sp, index) && index == Flotsam::kKit) return stepKit(s, steps);
        if (kitCell(sp, index) && index == Flotsam::kChop) return stepChop(s, steps);
        const float v = value(s, slot, index);
        if (p->curve != ParamCurve::Stepped) return set(s, page, row, hue, v + kFineStep * float(steps));
        const int n = p->steps;
        int pos = stepOf(v, n) + steps;
        if (p->wrap) pos = ((pos % n) + n) % n;
        else pos = clamp(pos, 0, n - 1);
        return set(s, page, row, hue, n > 1 ? float(pos) / float(n - 1) : 0.f);
    }

    bool reset(Studio& s, int page, int row, int hue) override {
        if (at(s, page).patch()) {
            if (row != 0 || !browser) return false;
            if (hue == 0) return browser->moveTo(s, 0);
            if (hue == 1) return browser->setFilter(s, kFilterAll);
            return false;
        }
        int index = 0, slot = 0;
        const ParamInfo* p = param(s, page, row, hue, &index, &slot);
        if (!p) return false;
        const SoundPage sp = at(s, page);
        const int src = depthSource(s, page);
        if (src >= 0) return depthable(sp, p, index) && setDepth(s, slot, index, 0.f, false, src);
        // The sample, the kit, and the chop are choices, not settings: nothing to put back.
        if (sampleCell(sp, index) || (kitCell(sp, index) && (index == Flotsam::kKit || index == Flotsam::kChop)))
            return false;
        return set(s, page, row, hue, p->def);
    }
};

class SoundRoom : public Room {
public:
    SoundRoom() {
        pages_.browser = &browser_;
        pages_.slots = &slots_;
        pages_.keys = &depth_;
        choices_.reserve(16);
    }

    RoomId id() const override { return RoomId::Sound; }
    // While the record panel is up, the band is its four cells (ui/sound/record_panel.h).
    PageModel* model() override {
        if (mic_.isOpen() && !mic_.naming()) return mic_.model(pageCountSeen_ > 0 ? pageCountSeen_ : 1);
        return &pages_;
    }
    bool rowToggles() const override { return true; }
    bool dpadNudges() const override { return true; }

    // Select is watched here (and passed on), and so are the stick clicks (depths). On PATCH,
    // A loads, X saves, B held deletes, Select + X renames, and the D-pad moves the highlight
    // (up / down) and the filter (left / right), unless Select is held (its own layer) or Y is
    // (fine adjust of the blue cell). While the rename keyboard is up it has every button that
    // reaches the room, so nothing under it reacts.
    bool button(Studio& s, const BtnEvent& e) override {
        const Btn b = e.button;
        // The record panel, and the keyboard naming its recording, have the buttons; the cells'
        // own go on to the Desk.
        if (mic_.isOpen()) {
            if (!e.down && taken_[(int)b]) {
                taken_[(int)b] = false;   // the press that opened the panel ends here
                return true;
            }
            return mic_.button(s, e);
        }
        // While a sample list is up (wave 7): A chooses the highlighted sample (on the "record"
        // row, opens the record panel), X hears it, B goes back to the sound's own.
        if (e.down && !s.altRow && !s.isHeld(Btn::Select) && sampleSeen_ != kNoSample && sampleListUp_ &&
            (b == Btn::A || b == Btn::X || (b == Btn::B && pages_.candidate != SoundPages::kNoCandidate))) {
            const SoundPage p = pages_.at(s, page);
            if (b == Btn::A) {
                if (pages_.recordArmed()) {
                    if (mic_.open(s)) s.host.stopAudition();
                } else if (pages_.choosing()) {
                    const int chosen = pages_.candidate;
                    pages_.choose(s, p);
                    s.say(std::string("sample: ") + soundui::sampleDisplayName(sampleLibrary().name(chosen).c_str()));
                } else {
                    // The sound's own already: A is the orange cell's, as ever.
                    return false;
                }
            } else if (b == Btn::X) {
                const int k = pages_.shownSample(s, p);
                if (k < 0) return false;   // nothing to hear: X is the green cell's, as ever
                if (s.host.auditioning() == k) s.host.stopAudition();
                else s.host.auditionSample(k, true);
            } else {
                pages_.forgetCandidate();
                s.host.stopAudition();
            }
            taken_[(int)b] = true;
            return true;
        }
        if (e.down && b != Btn::B) browser_.cancelDelete();   // one thing at a time
        if (b == Btn::L3 || b == Btn::R3) {
            stickClick(s, b == Btn::L3 ? 0 : 1, e);
            return false;
        }
        if (e.down)
            for (Click& c : click_) c.used = c.used || c.down;   // a chord, not a tap
        if (b == Btn::Select) {
            if (e.down) {
                sel_ = SelectHold();
                sel_.down = true;
                sel_.at = s.time;
            } else {
                sel_ = SelectHold();
            }
            return false;
        }
        if (!e.down) {
            if (!taken_[(int)b]) return false;
            taken_[(int)b] = false;   // the room kept the press, so it keeps the release
            if (browser_.typing()) browser_.keyButton(s, b, false);   // ends a held key's repeat
            else if (slotKey_ == b) {
                if (b == Btn::A) slots_.releaseKeep(s);
                else slots_.releaseEmpty(s);
                slotKey_ = Btn::Count;
            } else if (b == Btn::B) browser_.releaseDelete(s);
            return true;
        }
        if (sel_.down && !isDpad(b)) sel_.other = true;
        if (browser_.typing()) {
            browser_.keyButton(s, b, true);
            taken_[(int)b] = true;
            return true;
        }
        if (s.isHeld(Btn::Select) && (b == Btn::R1 || b == Btn::L1)) {
            // Select + R1 rolls the page's values, Select + L1 goes back a roll.
            const SoundPage p = pages_.at(s, page);
            if (pages_.depthOn(s, page)) s.say("leave the depths first: a roll is for values");
            else if (!p.info) s.say("nothing to roll on this page");
            else if (b == Btn::R1) roller_.roll(s, p.slot, p.modPage, *p.info);
            else roller_.back(s, p.slot, p.modPage);
            taken_[(int)b] = true;
            return true;
        }
        if (!pages_.at(s, page).patch()) return false;
        if (s.isHeld(Btn::Select)) {
            // Select + X renames, Select + A and B look after the quick slot; the rest of the
            // Select layer (Y: the highlight to the top, the D-pad: the quick step) is the Desk's.
            if (b == Btn::X) browser_.startRename(s);
            else if (b == Btn::A) slots_.pressKeep(s);
            else if (b == Btn::B) slots_.pressEmpty(s);
            else return false;
            if (b != Btn::X) slotKey_ = b;
            taken_[(int)b] = true;
            return true;
        }
        switch (b) {
        case Btn::A: browser_.loadHighlighted(s); break;
        case Btn::X: browser_.save(s); break;
        case Btn::B: browser_.pressDelete(s); break;
        case Btn::Up:
        case Btn::Down:
            if (s.isHeld(Btn::Y)) return false;
            browser_.move(s, b == Btn::Up ? -1 : 1);
            break;
        case Btn::Left:
        case Btn::Right:
            if (s.isHeld(Btn::Y)) return false;
            browser_.setFilter(s, browser_.filter() + (b == Btn::Left ? -1 : 1));
            break;
        default: return false;
        }
        taken_[(int)b] = true;
        return true;
    }

    // A tap of Y while a sample list is up: the record panel at once, however long the list
    // (its last row is still "record"). Held with the D-pad, Y is the blue cell's as ever.
    void tap(Studio& s, int hue, bool select) override {
        if (hue != 0 || select || !sampleListUp_ || mic_.isOpen()) return;
        pages_.forgetCandidate();
        if (mic_.open(s)) s.host.stopAudition();
    }

    bool selectDpad(Studio& s, Btn b) override {
        if (!sel_.down) {
            sel_ = SelectHold();
            sel_.down = true;
            sel_.at = s.time;
        }
        sel_.forced = true;
        if (b == Btn::Left || b == Btn::Right) {
            browser_.step(s, b == Btn::Right ? 1 : -1);
            return true;
        }
        if (b != Btn::Up && b != Btn::Down) return false;
        if (pages_.at(s, page).patch()) {
            slots_.pick(s, slots_.slot() + (b == Btn::Down ? 1 : -1));   // the quick slots' list
            return true;
        }
        changeModule(s, b == Btn::Up ? 1 : -1);
        return true;
    }

    void update(Studio& s) override {
        browser_.ensure(s);
        mic_.update(s);
        if (mic_.takeKept()) pages_.forgetCandidate();   // the new sample is the sampler's now
        pageCountSeen_ = pages_.pageCount(s);

        // Select: a release the room did not see (the slider moved meanwhile) ends the hold
        // too, and any other button pressed during it keeps the pick list away.
        if (!s.isHeld(Btn::Select) || s.play) sel_ = SelectHold();
        else if (sel_.down && (s.in.pressed & ~(bit(Btn::Select) | bit(Btn::Up) | bit(Btn::Down) | bit(Btn::Left) |
                                                bit(Btn::Right))))
            sel_.other = true;
        const bool pick = pickListUp(s);
        if (pick && pickAt_ < 0.0) pickAt_ = s.time;
        if (!pick) pickAt_ = -1.0;

        followPages(s);

        // The patch list follows the focused track, and puts its highlight on the track's
        // patch when the track changes or the page is entered.
        const bool onPatch = pages_.at(s, page).patch();
        browser_.refresh(s);
        if (s.focus() != lastFocus_ || (onPatch && !wasOnPatch_)) browser_.follow(s);
        if (!onPatch) browser_.letGo();   // the ring and the keyboard belong to the PATCH page
        motion_.update(s, isModSlot(pages_.at(s, page).slot) ? pages_.at(s, page).slot : -1);
        browser_.update(s);
        if (!onPatch || !s.isHeld(Btn::Select)) slots_.letGo();   // Select let go first: no slot changes
        slots_.update(s);
        lastFocus_ = s.focus();
        wasOnPatch_ = onPatch;

        // A sampler's sample cell (Drift's, or the kit's pad page): a change of the sample
        // (stick, fine adjust, D-pad, undo) keeps the sample list up for a moment. The same for
        // the kit's kit cell and its list of kit folders. Another pad shown is not a change.
        const SoundPage p = pages_.at(s, page);
        int key = kNoSample, kitKey = kNoSample;
        const ModuleState& inst = s.doc.project().sounds[(size_t)s.focus()].instrument;
        const int pad = isFlotsam(p.info) ? kitui::shownPad(inst) : -1;
        if (p.slot == 0 && p.modPage == 0 && (isSampler(p.info) || isFlotsam(p.info)))
            key = pages_.recordArmed() ? -2 : pages_.shownSample(s, p);
        if (p.slot == 0 && p.modPage == 2 && isFlotsam(p.info)) kitKey = kitui::kitFolderOf(kitui::kitRef(inst));
        if (key != kNoSample && s.focus() == sampleTrack_ && sampleSeen_ != kNoSample && key != sampleSeen_ &&
            pad == samplePad_)
            sampleUntil_ = s.time + kSampleLinger;
        if (key == kNoSample) sampleUntil_ = -1.0;
        if (kitKey != kNoSample && s.focus() == sampleTrack_ && kitSeen_ != kNoSample && kitKey != kitSeen_)
            kitUntil_ = s.time + kSampleLinger;
        if (kitKey == kNoSample) kitUntil_ = -1.0;
        // Coming to a page with a sample list or the kit list, the samples folder is looked at
        // again in the background (wave 7): files and kit folders copied to the card meanwhile
        // are in the lists by the time they are opened.
        if ((key != kNoSample && sampleSeen_ == kNoSample) || (kitKey != kNoSample && kitSeen_ == kNoSample))
            s.host.rescanSamples();
        // The highlight and the "record" row are places on the list, not settings: they go with
        // the page, the track, and the pad.
        if (key == kNoSample || s.focus() != sampleTrack_ || pad != samplePad_) {
            if (pages_.choosing() && s.host.auditioning() == pages_.candidate) s.host.stopAudition();
            pages_.forgetCandidate();
        }
        // While a sample is being chosen the list stays up; the highlight is heard once it has
        // rested a moment, so a quick sweep does not set off every sample on the way.
        if (pages_.candidate != SoundPages::kNoCandidate) sampleUntil_ = s.time + kSampleLinger;
        if (pages_.choosing() && !pages_.heard && s.time - pages_.candidateAt >= kHearAfter && !s.play) {
            pages_.heard = true;
            s.host.auditionSample(pages_.candidate, true);
        }
        sampleSeen_ = key;
        kitSeen_ = kitKey;
        samplePad_ = pad;
        sampleTrack_ = s.focus();
        sampleListUp_ = key != kNoSample && !s.altRow && !s.play && (s.time < sampleUntil_ || pages_.recordArmed());
        kitListUp_ = kitKey != kNoSample && !s.altRow && !s.play && s.time < kitUntil_;

        // Latched depths belong to the page they were latched on.
        if (depth_.latched >= 0 && (page != depth_.latchPage || (s.play && s.in.play) || !p.takesDepth(depth_.latched)))
            depth_.latched = -1;
    }

    void enter(Studio& s) override {
        // Coming back to the room is coming to its page: on PATCH, the highlight goes to the
        // track's own patch (the next update sees the page as newly entered).
        (void)s;
        wasOnPatch_ = false;
        depth_.latched = -1;
    }

    void letGo(Studio& s) override {
        mic_.close(s, true);
        motion_.letGo(s);
        if (pages_.choosing() && s.host.auditioning() == pages_.candidate) s.host.stopAudition();
        pages_.forgetCandidate();
        // L2 held to try the sound, and let go again, leaves a latched depth mode as it was.
        const bool borrowed = s.play && !s.in.play && s.room == RoomId::Sound && s.focus() == lastFocus_;
        if (!borrowed && !tryingOut_) depth_.latched = -1;
        tryingOut_ = borrowed;
        slots_.letGo();
        slotKey_ = Btn::Count;
        for (Click& c : click_) c = Click();
        // Leaving EDIT here (the slider, L2, Menu, another track or room) gives up a rename
        // as L1 would, and a delete as letting go of B would.
        browser_.letGo();
        // A kept press whose release now goes elsewhere must not leave its flag behind to
        // swallow a later, unrelated release.
        for (bool& t : taken_) t = false;
    }

    // The rename keyboard has no use for the sticks; they must not move the list under it. Nor
    // has the record panel. While a gesture is recorded the stick is its.
    bool ownsSticks(const Studio& s) const override { return browser_.typing() || mic_.naming() || motion_.holdsStick(); }

    // PLAY: a pad hit on a sample kit is the pad its pages show from now on ("the pad last
    // hit"), as a knob is: no undo step.
    void played(Studio& s, int key, int note, bool down) override {
        if (!down) return;
        const int track = s.focus();
        const ModuleState& ms = s.doc.project().sounds[(size_t)track].instrument;
        if (!kitui::isKit(ms)) return;
        const int pad = note - Flotsam::kFirstNote;
        if (pad < 0 || pad >= Flotsam::kPads || pad == kitui::shownPad(ms)) return;
        ModuleState next = ms;
        kitui::showPad(next, pad);
        s.doc.setModule(track, kSlotInstrument, next);
    }

    // The colour of the page's sample cell: blue on Drift, green on the kit's pad page.
    static int sampleHue(const SoundPage& p) { return isFlotsam(p.info) ? 1 : 0; }

    // On PATCH, Select + X renames, so the hint bar does not offer the colours as resets.
    // Asked without a Studio: the answer is the page as last seen (update()).
    bool selectResets() const override { return !wasOnPatch_; }

    void dressCells(const Studio& s, int row, kit::CellView cells[4]) const override {
        if (mic_.isOpen()) return;   // the record panel's cells are its own
        const SoundPage p = pages_.at(s, page);
        if (p.patch() || !p.info) return;
        const Sound& snd = s.doc.project().sounds[(size_t)s.focus()];
        const ModuleState& ms = moduleSlot(snd, p.slot);
        const int depthSrc = pages_.depthSource(s, page);
        const bool depths = depthSrc >= 0;
        const int track = s.focus();
        const ModuleState& now = playedState(s, track, p.slot, ms, played_);
        if (isModSlot(p.slot) && !depths) {
            // A synced source's rate cell says the length it follows instead of a rate it ignores.
            const int sync = paramIndex(p.modPage, 1, 0);
            const ParamInfo* sp = paramAt(*p.info, sync);
            if (sp && std::strcmp(sp->id, "sync") == 0 && stepOf(ms.params[(size_t)sync], sp->steps) != 0) {
                for (int h = 0; h < 4; ++h) {
                    const ParamInfo* rp = paramAt(*p.info, paramIndex(p.modPage, row, h));
                    if (!rp || std::strcmp(rp->id, "rate") != 0 || !cells[h].used) continue;
                    char buf[32];
                    formatParam(*sp, ms.params[(size_t)sync], buf, sizeof buf);
                    cells[h].value = buf;
                    cells[h].neutral = true;
                }
            }
        }
        // Source A's own parameters are moved by B alone, and B's by neither; the rest by both.
        const soundui::ModNow modA = isModSlot(p.slot) ? soundui::ModNow() : soundui::modNow(s, track, kModA);
        const soundui::ModNow modB = p.slot == kSlotModB ? soundui::ModNow() : soundui::modNow(s, track, kModB);
        for (int h = 0; h < 4; ++h) {
            kit::CellView& v = cells[h];
            if (!v.used) continue;
            const int index = paramIndex(p.modPage, row, h);
            const ParamInfo* pi = paramAt(*p.info, index);
            const soundui::Sweep w = soundui::sweepOf(now, pi, index, modA, modB);
            v.sweep = w.on;
            v.sweepLo = w.lo;
            v.sweepHi = w.hi;
            v.sweepNow = w.now;
            // Each source's own strip once there are two sources on the track (or the second
            // alone), so which one moves what can be told apart.
            if (w.on && (modB.active() || w.b)) {
                v.sweepA = w.a;
                v.sweepB = w.b;
                v.aLo = w.aLo;
                v.aHi = w.aHi;
                v.bLo = w.bLo;
                v.bHi = w.bHi;
            }
            // A move in the clip under the playhead: the band is how far it goes, the ring where it is.
            if (const AutoLane* move = moveUnderPlayhead(s, track, p.slot, index)) {
                float lo = 1.f, hi = 0.f;
                for (const AutoPoint& q : move->points) {
                    if (q.value < 0.f) continue;
                    lo = std::fmin(lo, q.value);
                    hi = std::fmax(hi, q.value);
                }
                if (hi >= lo) {
                    v.sweepLo = w.on ? std::fmin(w.lo, lo) : lo;
                    v.sweepHi = w.on ? std::fmax(w.hi, hi) : hi;
                    v.sweepNow = w.on ? w.now : now.params[(size_t)index];
                    v.sweep = true;
                }
            }
            float held = 0.f;
            v.recording = s.rec.on && s.moves && s.moves->heldValue(track, p.slot, index, &held);
            v.sweepFocus = depths ? depthSrc + 1 : 0;
            if (depths && !depthable(p, pi, index)) v.neutral = true;
            // The stick under a held click moves nothing, so its cells do not light up.
            if (depth_.stickResting(s, h) && s.time - depth_.changedAt > 0.05) v.glow = 0.f;
        }
    }

    void draw(Canvas& c, Studio& s, int touched) override {
        const SoundPage p = pages_.at(s, page);
        const int track = s.focus();
        const Sound& snd = s.doc.project().sounds[(size_t)track];
        char trackName[16];
        std::snprintf(trackName, sizeof trackName, "t%d", (track & 7) + 1);
        if (touched >= 0 && depth_.stickResting(s, touched)) touched = -1;

        if (p.patch()) {
            const bool slots = slots_.showing(s);
            browser_.draw(c, s, !slots);
            if (slots) slots_.draw(c, s, PatchBrowser::infoArea());
            const ModuleInfo* inst = snd.instrument.id.empty() ? nullptr : s.registry.find(snd.instrument.id.c_str());
            const std::string title =
                std::string(trackName) + "  " + (!snd.name.empty() ? snd.name : (inst ? inst->name : "empty"));
            drawRoomCaption(c, "sound", title, "patch", page, pages_.pageCount(s));
            if (browser_.typing()) browser_.drawKeyboard(c);
            return;
        }

        const ModuleState& ms = moduleSlot(snd, p.slot);
        const Rect area = layout::kScene;
        const soundui::ModNow modA = soundui::modNow(s, track, kModA), modB = soundui::modNow(s, track, kModB);
        const int depthSrc = pages_.depthSource(s, page);
        std::string title;
        if (ms.id.empty()) {
            title = "empty";
            drawEmpty(c, p.slot);
            if (isModSlot(p.slot)) drawModList(c, s, snd, p.slot, depthSrc >= 0);
        } else if (isModSlot(p.slot) && p.info) {
            drawMod(c, s, snd, p, touched, depthSrc >= 0 || motion_.on());
            title = p.info->name;
        } else {
            // Scenes are given the values as they are played, so they move with the clip's moves
            // and with the sources.
            soundui::modulatedParams(playedState(s, track, p.slot, ms, played_), p.info, modA, modB, modded_);
            SceneInput si;
            si.area = area;
            si.info = p.info;
            si.params = isModSlot(p.slot) ? ms.params.data() : modded_;
            si.live = p.slot == 0 ? &s.live.instrument[track]
                                  : (isModSlot(p.slot) ? &s.live.mod[track] : &s.live.fx[track][p.slot - 1]);
            si.page = p.modPage;
            si.altRow = s.altRow;
            si.touched = touched;
            si.time = s.time;
            si.dt = s.dt;
            si.beat = s.tapePos() / (s.framesPerTick() * double(kPPQ));
            si.playing = s.live.playing;
            if (p.info) {
                drawScene(c, ms.id.c_str(), si);
                title = p.info->name;
            } else {
                // A module this build does not have: the generic scene with its saved values.
                static const PageInfo kBlank[1] = {{"", {kNoParam, kNoParam, kNoParam, kNoParam},
                                                    {kNoParam, kNoParam, kNoParam, kNoParam}}};
                static const ModuleInfo kMissing = {"", "missing", ModuleKind::Synth, 1, kBlank, ""};
                si.info = &kMissing;
                drawScene(c, "", si);
                title = ms.id + " (missing)";
            }
        }

        // The lists go over the scene; the caption goes over them, so it stays readable.
        if (mic_.isOpen()) {
            // Drawn after the caption, below.
        } else if (pickAt_ >= 0.0) {
            const int divider = slotChoices(s, p.slot, choices_);
            soundui::PickList v;
            v.title = slotLabel(p.slot);
            v.choices = choices_.data();
            v.count = (int)choices_.size();
            v.current = choiceOf(choices_, ms.id);
            v.divider = divider;
            v.patch = snd.name.c_str();
            v.alpha = sel_.forced ? 1.f : clamp(float((s.time - pickAt_) / kPickFade) + 0.25f, 0.f, 1.f);
            if (isModSlot(p.slot)) v.empty = "Nothing here. Every setting stays where it is put.";
            soundui::drawPickList(c, v);
        } else if (sampleSeen_ != kNoSample && !s.altRow && !s.play &&
                   (touched == sampleHue(p) || s.time < sampleUntil_ || pages_.recordArmed())) {
            soundui::SampleList v;
            const char* missing = "";
            const int own = pages_.sampleNow(s, p, &missing);
            const std::vector<int>& rows = pages_.listed();
            v.rows = rows.data();
            v.rowCount = (int)rows.size();
            v.current = pages_.recordArmed() ? -1 : pages_.shownSample(s, p);
            v.own = own;
            v.missing = pages_.choosing() ? "" : missing;
            v.record = pages_.recordArmed();
            v.choosing = pages_.choosing();
            v.hearing = v.current >= 0 && s.host.auditioning() == v.current ? s.host.auditionPosition() : -1.f;
            v.hue = sampleHue(p);
            v.title = isFlotsam(p.info) ? "pad samples" : "samples";   // short: no heap while drawn
            v.alpha = touched == sampleHue(p) || pages_.recordArmed() || pages_.choosing()
                          ? 1.f
                          : clamp(float((sampleUntil_ - s.time) / kSampleFade), 0.f, 1.f);
            soundui::drawSampleList(c, v);
        } else if (kitSeen_ != kNoSample && !s.altRow && !s.play && (touched == 0 || s.time < kitUntil_)) {
            soundui::KitList v;
            v.current = kitSeen_ >= 0 ? kitSeen_ : -1;
            v.alpha = touched == 0 ? 1.f : clamp(float((kitUntil_ - s.time) / kSampleFade), 0.f, 1.f);
            soundui::drawKitList(c, v);
        } else if (motion_.on()) {
            soundui::drawMotionBanner(c, motion_, s.in.lx, s.in.ly);
        } else if (depthSrc >= 0) {
            const soundui::ModNow& mod = depthSrc == kModB ? modB : modA;
            soundui::DepthBanner v;
            v.source = depthSrc;
            v.name = mod.active() ? mod.info->name : nullptr;
            v.latched = depth_.latched == depthSrc && !depth_.held(s);
            v.onSourceA = p.slot == kSlotMod;
            v.value = mod.value;
            v.lo = mod.lo;
            v.hi = mod.hi;
            soundui::drawDepthBanner(c, v);
        }
        drawRoomCaption(c, "sound", std::string(trackName) + "  " + title, pages_.pageName(s, page), page,
                        pages_.pageCount(s));
        mic_.draw(c, s);   // over everything, the keyboard naming its recording included
    }

    void hints(const Studio& s, std::vector<kit::Hint>& out) const override {
        if (mic_.isOpen()) {
            mic_.hints(s, out);
            return;
        }
        const SoundPage p = pages_.at(s, page);
        if (sampleListUp_ && sampleSeen_ != kNoSample && !s.altRow && !s.isHeld(Btn::Select)) {
            // Choosing a sample: what A, X, and B do while the list is up.
            if (pages_.recordArmed()) {
                out.push_back(kit::capHint("A", "record"));
            } else {
                if (pages_.choosing()) out.push_back(kit::capHint("A", "use it"));
                const int shown = pages_.shownSample(s, p);
                const bool hearing = shown >= 0 && s.host.auditioning() == shown;
                if (shown >= 0) out.push_back(kit::capHint("X", hearing ? "stop" : "hear", hearing));
                if (pages_.choosing()) out.push_back(kit::capHint("B", "back"));
                out.push_back(kit::capHint("Y", "record"));
            }
        }
        if (p.patch() && (browser_.typing() || browser_.deleting())) {
            // The keyboard's own keys, or the ring's "keep holding", whatever else is held.
            browser_.hints(s, out);
            return;
        }
        if (s.isHeld(Btn::Select)) {
            if (p.patch()) {
                const Sound* q = s.doc.project().quick[(size_t)s.focus()][(size_t)slots_.slot()].get();
                if (q) out.push_back(kit::holdHint("A", "", "replace", slotKey_ == Btn::A));
                else out.push_back(kit::capHint("A", "keep in slot"));
                if (q) out.push_back(kit::holdHint("B", "", "empty", slotKey_ == Btn::B));
                out.push_back(kit::dpadHint(kit::kArmUp | kit::kArmDown, "slot"));
            } else if (p.info && !pages_.depthOn(s, page)) {
                out.push_back(kit::capHint("R1", "roll"));
                if (roller_.depth(s, p.slot, p.modPage) > 0) out.push_back(kit::capHint("L1", "back"));
            }
            if (!p.patch()) {
                const char* what = p.slot == 0 ? "instrument" : (isModSlot(p.slot) ? "source" : "effect");
                out.push_back(kit::dpadHint(kit::kArmUp | kit::kArmDown, what, true));
            }
            out.push_back(kit::dpadHint(kit::kArmLeft | kit::kArmRight, "patch", true));
            if (p.patch()) {
                const PatchEntry* e = browser_.highlighted();
                if (e && e->mine) out.push_back(kit::capHint("X", "rename"));
                out.push_back(kit::capHint("Y", "top"));
            }
            return;
        }
        if (p.patch()) {
            browser_.hints(s, out);
            return;
        }
        bool alt = false;
        if (p.info) {
            const PageInfo& pi = p.info->pages[p.modPage];
            for (int h = 0; h < 4; ++h) alt = alt || pi.alt[h].id;
        }
        const int depthSrc = pages_.depthSource(s, page);
        if (depthSrc >= 0) {
            // How to leave first, then how to switch: the two things a player could not find at first.
            const bool held = depth_.held(s);
            const char* key = depthSrc == kModB ? "R3" : "L3";
            out.push_back(kit::capHint(key, held ? "let go: done" : "tap: done", true));
            const int other = depthSrc == kModB ? kModA : kModB;
            if (!held && p.takesDepth(other)) out.push_back(kit::capHint(other == kModB ? "R3" : "L3", other == kModB ? "depth b" : "depth a"));
            out.push_back(kit::dpadHint(kit::kArmLeft | kit::kArmRight, "depth"));
            out.push_back(kit::dpadHint(kit::kArmUp | kit::kArmDown, "x10"));
            if (alt) out.push_back(kit::capHint("R2", s.altRow ? "row 1" : "row 2", s.altRow));
            return;
        }
        if (motion_.on()) {
            const bool rec = motion_.phase() == soundui::MotionRecorder::Phase::Recording;
            out.push_back(kit::capHint("L3", rec ? "stop" : "leave it", true));
            return;
        }
        if (tillerPage(s)) out.push_back(kit::capHint("L3", "record motion"));
        if (p.info) {
            out.push_back(kit::dpadHint(kit::kArmLeft | kit::kArmRight, "step"));
            out.push_back(kit::dpadHint(kit::kArmUp | kit::kArmDown, "x10"));
        }
        // Depths, for each source the track has (a tap latches them; the MOD pages say so too).
        // Before the page and row keys, so they are never the ones a full bar drops.
        if (p.takesDepth(kModA) && soundui::modNow(s, s.focus(), kModA).active()) out.push_back(kit::capHint("L3", "depth a"));
        if (p.takesDepth(kModB) && soundui::modNow(s, s.focus(), kModB).active()) out.push_back(kit::capHint("R3", "depth b"));
        out.push_back(kit::capHint2("L1", "R1", "page"));
        if (alt) out.push_back(kit::capHint("R2", s.altRow ? "row 1" : "row 2", s.altRow));
        out.push_back(kit::capHint("SELECT", "pick"));   // held: the pick list
    }

private:
    struct SelectHold {
        bool down = false;     // Select is held, as far as the room has seen
        double at = 0.0;       // since when
        bool other = false;    // another button went down during the hold
        bool forced = false;   // Select + D-pad: the list shows at once
    };

    // A stick click, followed from press to release to tell a tap (latch) from a hold.
    struct Click {
        bool down = false;
        double at = 0.0;
        bool used = false;     // another button went down while it was held
    };

    // L3 (which 0) is source A, R3 (which 1) source B. A tap latches that source's depth mode,
    // leaves it when it is already latched, or switches to it from the other source's.
    void stickClick(Studio& s, int which, const BtnEvent& e) {
        Click& c = click_[which];
        if (e.down) {
            c.down = true;
            c.at = e.time;
            c.used = false;
            depth_.downAt[which] = e.time;
            // A gesture ends at the press: pressing on rocks the stick.
            if (which == 0 && motion_.phase() == soundui::MotionRecorder::Phase::Recording) {
                motion_.click(s, motion_.slot());
                c.used = true;
            }
            return;
        }
        if (!c.down) return;
        c.down = false;
        depth_.quietUntil[which] = s.time + kClickQuiet;
        const bool tap = e.time - c.at < kClickTap && !c.used && depth_.changedAt < c.at;
        if (!tap) return;
        if (which == 0 && tillerPage(s)) {
            depth_.latched = -1;
            motion_.click(s, pages_.at(s, page).slot);
            return;
        }
        const int src = which == 0 ? kModA : kModB;
        const SoundPage p = pages_.at(s, page);
        if (!p.takesDepth(src)) {
            if (p.slot == kSlotMod && p.info) s.say("source a cannot move itself: r3 sets how far b moves it");
            else if (p.slot == kSlotModB && p.info) s.say("nothing moves source b");
            else if (!p.patch()) s.say("depths: on an instrument, effect, or mod a page");
            return;
        }
        if (depth_.latched == src) {
            depth_.latched = -1;
        } else {
            depth_.latched = src;
            depth_.latchPage = page;
        }
    }

    // The page is a Tiller's own: L3 records.
    bool tillerPage(const Studio& s) const {
        const SoundPage p = pages_.at(s, page);
        return isModSlot(p.slot) && p.info && std::strcmp(p.info->id, "nami.tiller") == 0;
    }

    // What a source moves, for its MOD page: the instrument's and the effects' parameters it
    // has a depth on, and for B also A's own. Pointers into the module tables: no allocation.
    int collectTargets(const Studio& s, const Sound& snd, int source) {
        int n = 0;
        const int last = source == kModB ? kSlotMod : kSlotFx2;
        for (int slot = kSlotInstrument; slot <= last; ++slot) {
            const ModuleState& ms = moduleSlot(snd, slot);
            const ModuleInfo* info = ms.id.empty() ? nullptr : s.registry.find(ms.id.c_str());
            if (!info) continue;
            for (int i = 0; i < kParamsPerModule && n < kMaxTargetLines; ++i) {
                const ParamInfo* pi = paramAt(*info, i);
                const float d = (source == kModB ? ms.depthB : ms.depth)[(size_t)i];
                if (!soundui::modulatable(pi) || d == 0.f) continue;
                targets_[n].slot = slot == kSlotMod ? "source a" : slotLabel(slot);
                targets_[n].module = info->name;
                targets_[n].param = pi->name;
                targets_[n].depth = d;
                ++n;
            }
        }
        return n;
    }

    void drawModList(Canvas& c, const Studio& s, const Sound& snd, int slot, bool banner) {
        soundui::ModList v;
        v.source = slot == kSlotModB ? kModB : kModA;
        v.sourceEmpty = moduleSlot(snd, slot).id.empty();
        v.count = collectTargets(s, snd, v.source);
        v.targets = targets_;
        v.banner = banner;
        soundui::drawModList(c, v);
    }

    // A MOD page: the source's picture (ui/scenes, registered under its id) on the left, given
    // its values after B has moved them (for A), and the list of what it moves on the right.
    void drawMod(Canvas& c, const Studio& s, const Sound& snd, const SoundPage& p, int touched, bool banner) {
        const int track = s.focus();
        const ModuleState& ms = moduleSlot(snd, p.slot);
        const bool b = p.slot == kSlotModB;
        if (b) {
            const ModuleState& now = playedState(s, track, p.slot, ms, played_);
            for (int i = 0; i < kParamsPerModule; ++i) modded_[i] = now.params[(size_t)i];
        } else {
            soundui::modulatedParams(playedState(s, track, p.slot, ms, played_), p.info, soundui::ModNow(), soundui::modNow(s, track, kModB), modded_);
        }
        SceneInput si;
        si.area = soundui::kModSceneArea;
        si.info = p.info;
        si.params = modded_;
        si.live = b ? &s.live.modB[track] : &s.live.mod[track];
        si.page = p.modPage;
        si.altRow = s.altRow;
        si.touched = touched;
        si.time = s.time;
        si.dt = s.dt;
        si.beat = s.tapePos() / (s.framesPerTick() * double(kPPQ));
        si.playing = s.live.playing;
        c.save();
        c.clip(si.area.x, si.area.y, si.area.w, si.area.h);
        drawScene(c, ms.id.c_str(), si);
        c.restore();
        drawModList(c, s, snd, p.slot, banner);
    }

    bool pickListUp(const Studio& s) const {
        if (!sel_.down || s.play || pages_.at(s, page).patch()) return false;
        return sel_.forced || (!sel_.other && s.time - sel_.at >= kPickDelay);
    }

    // When the list of pages changes under the room (a module with more or fewer pages came in
    // by a swap, a patch, an undo), stay on the same page of the same slot, or on PATCH.
    void followPages(Studio& s) {
        SoundPage now[kMaxPages];
        const int n = soundPages(s, now);
        bool changed = n != lastCount_;
        for (int i = 0; i < n && !changed; ++i)
            changed = now[i].slot != lastPages_[i].slot || now[i].modPage != lastPages_[i].modPage;
        if (changed && lastCount_ > 0 && page == clamp(lastPage_, 0, n - 1)) {
            const SoundPage was = lastPages_[clamp(lastPage_, 0, lastCount_ - 1)];
            int to = -1;
            for (int i = 0; i < n && to < 0; ++i)
                if (now[i].slot == was.slot && now[i].modPage == was.modPage) to = i;
            for (int i = 0; i < n && to < 0; ++i)
                if (now[i].slot == was.slot) to = i;
            if (to >= 0) page = to;
        }
        for (int i = 0; i < n; ++i) lastPages_[i] = now[i];
        lastCount_ = n;
        lastPage_ = page;
    }

    void drawEmpty(Canvas& c, int slot) {
        const Theme& t = theme();
        // A MOD page keeps its list on the right, so its empty socket sits in the picture's place.
        const Rect a = isModSlot(slot) ? soundui::kModSceneArea : layout::kScene;
        const float w = 360.f, h = 150.f;
        const float x = a.cx() - w * 0.5f, y = a.cy() - h * 0.5f - 10.f;
        // A dashed outline: an empty socket.
        const float dash = 10.f, gap = 8.f;
        for (float d = x + 12.f; d < x + w - 12.f; d += dash + gap) {
            const float e = d + dash < x + w - 12.f ? d + dash : x + w - 12.f;
            c.line(d, y, e, y, t.body, 2.f, Cap::Butt);
            c.line(d, y + h, e, y + h, t.body, 2.f, Cap::Butt);
        }
        for (float d = y + 12.f; d < y + h - 12.f; d += dash + gap) {
            const float e = d + dash < y + h - 12.f ? d + dash : y + h - 12.f;
            c.line(x, d, x, e, t.body, 2.f, Cap::Butt);
            c.line(x + w, d, x + w, e, t.body, 2.f, Cap::Butt);
        }
        const char* what = slot == 1 ? "fx 1 is empty"
                                     : (slot == 2 ? "fx 2 is empty" : (slot == kSlotModB ? "mod b is empty" : "mod a is empty"));
        kit::caps(c, a.cx(), y + h * 0.5f - 4.f, what, 16.f, kit::dim(), AlignCenter | AlignBaseline);
        kit::caps(c, a.cx(), y + h * 0.5f + 24.f,
                  isModSlot(slot) ? "hold select: pick a source" : "hold select: pick an effect", 12.f, kit::faint(),
                  AlignCenter | AlignBaseline);
    }

    void changeModule(Studio& s, int dir) {
        const SoundPage p = pages_.at(s, page);
        if (p.patch()) return;
        const int track = s.focus();
        Sound snd = s.doc.project().sounds[(size_t)track];
        ModuleState& ms = moduleSlot(snd, p.slot);

        slotChoices(s, p.slot, choices_);
        if (choices_.empty()) return;
        const int at = choiceOf(choices_, ms.id);
        const int n = (int)choices_.size();
        const int next = at < 0 ? 0 : ((at + dir) % n + n) % n;
        if (next == at) {
            s.say(p.slot == 0 ? "the only instrument so far" : (isModSlot(p.slot) ? "the only source so far" : "the only effect so far"));
            return;
        }
        // What is leaving goes on the shelf as it is set now; what arrives comes off it as it
        // was set when it left, or at its defaults the first time.
        s.shelf.watch(s.doc.project());
        const ModuleInfo* info = choices_[(size_t)next];
        ModuleState fresh;
        if (info) {
            fresh.id = info->id;
            defaultParams(*info, fresh.params.data());
            ModuleState kept;
            if (s.shelf.recall(track, p.slot, fresh.id, &kept)) fresh = kept;
            // A new sample kit gets the default kit as its own, so it keeps it.
            if (kitui::isKit(fresh) && !fresh.kit) kitui::putKit(fresh, kitui::defaultKit());
        }
        ms = fresh;
        s.doc.setSound(track, snd, slotLabel(p.slot));
        s.shelf.watch(s.doc.project());

        // Stay on the first page of the same slot.
        SoundPage pages[kMaxPages];
        const int count = soundPages(s, pages);
        for (int i = 0; i < count; ++i) {
            if (pages[i].slot == p.slot) {
                page = i;
                break;
            }
        }
        s.say(std::string(slotLabel(p.slot)) + ": " + (info ? info->name : "empty"));
    }

    SoundPages pages_;
    PatchBrowser browser_;
    SlotKeeper slots_;                     // the PATCH page's quick slots
    Btn slotKey_ = Btn::Count;             // A or B went down for a slot: its release is the slot's
    Roller roller_;
    bool tryingOut_ = false;               // L2 borrows PLAY here, with a depth mode left latched
    mutable std::vector<const ModuleInfo*> choices_;
    SelectHold sel_;
    double pickAt_ = -1.0;                 // when the pick list came up; < 0 while it is down
    bool taken_[(int)Btn::Count] = {};
    int lastFocus_ = -1;
    bool wasOnPatch_ = false;
    // The sampler's sample as last seen (its library index; -2 the "record" row; kNoSample: not on
    // a page with a sample cell), on which track and pad; and the kit cell's folder the same way.
    static constexpr int kNoSample = -1000;
    int sampleSeen_ = kNoSample;
    int sampleTrack_ = -1;
    int samplePad_ = -1;
    double sampleUntil_ = -1.0;
    int kitSeen_ = kNoSample;
    double kitUntil_ = -1.0;
    // The record panel (ui/sound/record_panel.h), and whether a sample list or the kit list is up.
    RecordPanel mic_;
    soundui::MotionRecorder motion_;
    int pageCountSeen_ = 1;
    bool sampleListUp_ = false;
    bool kitListUp_ = false;
    // The pages as they were last frame, and which one was showing.
    SoundPage lastPages_[kMaxPages];
    int lastCount_ = 0;
    int lastPage_ = 0;
    // Modulation: the depth keys, the two stick clicks, the values a scene is given, and the
    // MOD page's list of what the source moves (B can also move A's own parameters).
    static constexpr int kMaxTargetLines = 4 * kParamsPerModule;
    DepthKeys depth_;
    Click click_[2];
    float modded_[kParamsPerModule] = {};
    mutable ModuleState played_;   // playedState()'s, kept so that drawing allocates nothing
    soundui::ModTargetLine targets_[kMaxTargetLines];
};

}  // namespace

std::unique_ptr<Room> makeSoundRoom() { return std::unique_ptr<Room>(new SoundRoom()); }

}  // namespace nr
