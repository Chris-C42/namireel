// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/sound/patch_browser.h"

#include <cstdio>
#include <cstring>

#include "model/document.h"
#include "model/fs.h"
#include "ui/kit/draw.h"
#include "ui/theme.h"

namespace nr {

namespace {

constexpr int kDelete = 1;   // what the hold is for

std::string folder(const std::string& root) { return root.empty() ? std::string() : fs::join(root, kPatchFolder); }

const char* moduleName(const ModuleRegistry& reg, const std::string& id) {
    if (id.empty()) return "empty";
    const ModuleInfo* m = reg.find(id.c_str());
    return m ? m->name : "missing";
}

// The list and the details panel share the scene area: the filter strip along the top, the
// list on the left, the highlighted patch on the right.
constexpr float kStripY = 72.f;       // baseline of the filter strip, from the scene's top
constexpr float kListTop = 92.f;      // from the scene's top
constexpr float kRowH = 42.f;
constexpr int kVisible = 9;
constexpr float kListX = layout::kMargin, kListW = 560.f;
constexpr float kInfoX = 608.f, kInfoW = 392.f;

}  // namespace

void PatchBrowser::ensure(Studio& s) {
    if (!scanned_) rescan(s);
}

void PatchBrowser::rescan(Studio& s) {
    lib_.scan(folder(s.host.assetDir()), folder(s.host.dataDir()), &s.registry);
    scanned_ = true;
    entry_ = -1;
    hold_.cancel();
    keys_.close();
    shown_.reserve(64);
    refresh(s);
    follow(s);
}

void PatchBrowser::refresh(const Studio& s) {
    const Sound& snd = s.doc.project().sounds[(size_t)s.focus()];
    filterPatches(lib_, filter_, snd.instrument.id, &shown_);
    const int n = (int)shown_.size();
    int pos = -1;
    for (int i = 0; i < n && pos < 0; ++i)
        if (shown_[(size_t)i] == entry_) pos = i;
    if (pos < 0) {
        if (n == 0) {
            entry_ = -1;
            return;   // lastPos_ stays, for when the list fills again
        }
        pos = clamp(lastPos_, 0, n - 1);
        entry_ = shown_[(size_t)pos];
    }
    lastPos_ = pos;
}

int PatchBrowser::position() const {
    for (size_t i = 0; i < shown_.size(); ++i)
        if (shown_[i] == entry_) return (int)i;
    return -1;
}

const PatchEntry* PatchBrowser::highlighted() const {
    return entry_ >= 0 && entry_ < lib_.count() ? &lib_.at(entry_) : nullptr;
}

int PatchBrowser::trackPatch(const Studio& s) const {
    const Sound& snd = s.doc.project().sounds[(size_t)s.focus()];
    if (snd.name.empty()) return -1;
    for (size_t i = 0; i < shown_.size(); ++i) {
        const Patch& p = lib_.at(shown_[i]).patch;
        if (p.name == snd.name && p.instrument.id == snd.instrument.id) return (int)i;
    }
    return -1;
}

void PatchBrowser::place(int entry) { entry_ = entry; }

bool PatchBrowser::move(Studio& s, int steps) {
    refresh(s);
    const int n = (int)shown_.size();
    if (n == 0) return false;
    const int pos = position();
    const int np = clamp(pos + steps, 0, n - 1);
    hold_.cancel();   // the ring belongs to the patch it started on
    if (np == pos) return false;
    place(shown_[(size_t)np]);
    lastPos_ = np;
    return true;
}

bool PatchBrowser::moveTo(Studio& s, int position) {
    refresh(s);
    return move(s, position - this->position());
}

bool PatchBrowser::setFilter(Studio& s, int filter) {
    const int f = ((filter % kPatchFilters) + kPatchFilters) % kPatchFilters;
    hold_.cancel();
    if (f == filter_) return false;
    filter_ = f;
    // The highlight goes to the track's own patch when the new filter shows it (wave 9); failing
    // that it stays on the patch it was on, if shown, else at the same place in the list.
    follow(s);
    return true;
}

void PatchBrowser::follow(const Studio& s) {
    refresh(s);
    const int at = trackPatch(s);
    if (at >= 0) {
        place(shown_[(size_t)at]);
        lastPos_ = at;
    }
}

bool PatchBrowser::load(Studio& s, int entry) {
    const PatchEntry& e = lib_.at(entry);
    place(entry);
    hold_.cancel();
    const std::string missing = missingModule(e.patch, s.registry);
    if (!missing.empty()) {
        s.say("needs " + missing);
        return false;
    }
    const int track = s.focus();
    const Sound& now = s.doc.project().sounds[(size_t)track];
    Sound snd = now;
    if (!applyPatch(e.patch, s.registry, &snd)) return false;
    if (sameSound(snd, now) && snd.name == now.name) {
        s.say(e.patch.name + ": already on");
        return false;
    }
    // As for a module swap: what leaves a slot goes on the shelf, so swapping back by hand
    // later finds it as it was.
    s.shelf.watch(s.doc.project());
    s.doc.setSound(track, snd, e.patch.name.c_str());
    s.shelf.watch(s.doc.project());
    refresh(s);
    s.say("patch: " + e.patch.name);
    return true;
}

bool PatchBrowser::loadHighlighted(Studio& s) {
    refresh(s);
    if (entry_ < 0) {
        s.say("no patch to load");
        return false;
    }
    return load(s, entry_);
}

bool PatchBrowser::step(Studio& s, int dir) {
    ensure(s);
    refresh(s);
    const int n = (int)shown_.size();
    if (n == 0) {
        s.say(lib_.count() == 0 ? "no patches yet" : "no patches in this filter");
        return false;
    }
    int base = trackPatch(s);
    if (base < 0) {
        // The track's patch with a module swapped since: step on from it all the same.
        const std::string& name = s.doc.project().sounds[(size_t)s.focus()].name;
        for (int i = 0; i < n && base < 0 && !name.empty(); ++i)
            if (lib_.at(shown_[(size_t)i]).patch.name == name) base = i;
    }
    if (base < 0) {
        // Not one of the list's: "next" loads the highlighted patch, and so does "previous".
        int pos = position();
        if (pos < 0) pos = 0;
        base = dir > 0 ? pos - 1 : pos + 1;
    }
    const int next = ((base + dir) % n + n) % n;
    return load(s, shown_[(size_t)next]);
}

bool PatchBrowser::save(Studio& s) {
    ensure(s);
    hold_.cancel();
    const std::string dir = folder(s.host.dataDir());
    if (dir.empty()) {
        s.say("no folder for patches");
        return false;
    }
    const int track = s.focus();
    const Sound& snd = s.doc.project().sounds[(size_t)track];
    if (snd.instrument.id.empty()) {
        s.say("nothing to save");
        return false;
    }
    // A module this build lacks keeps its values by position only; a patch names them by id,
    // so they could not be written.
    const ModuleState* slots[5] = {&snd.instrument, &snd.fx[0], &snd.fx[1], &snd.mod, &snd.modB};
    for (const ModuleState* m : slots) {
        if (!m->id.empty() && !s.registry.find(m->id.c_str())) {
            s.say("not saved: " + m->id + " is missing");
            return false;
        }
    }
    const std::string name = lib_.freeName(soundSeed(snd));
    std::string error;
    const int at = lib_.add(dir, patchFromSound(snd, s.registry, name), &error);
    if (at < 0) {
        s.say("not saved: " + error);
        return false;
    }
    // The track now has this patch; the name is not an undo step, as for any knob.
    s.doc.setSoundName(track, name);
    place(at);
    refresh(s);
    if (entry_ != at) {
        // The filter hides it (a style: new patches have none): show the player's own.
        filter_ = kFilterMine;
        place(at);
        refresh(s);
    }
    s.say("saved as " + name);
    return true;
}

// ---- deleting ----

void PatchBrowser::pressDelete(Studio& s) {
    refresh(s);
    const PatchEntry* e = highlighted();
    if (!e) return;
    if (!e->mine) {
        s.say("shipped patches stay");
        return;
    }
    hold_.begin(kDelete, s.time);
    holdPath_ = e->path;
}

void PatchBrowser::releaseDelete(Studio& s) {
    // Let go before the ring was full: nothing is deleted.
    if (hold_.release() != kDelete) return;
    const PatchEntry* e = highlighted();
    if (e && e->path == holdPath_) s.say("hold to delete " + e->patch.name);
}

bool PatchBrowser::erase(Studio& s) {
    refresh(s);
    hold_.cancel();
    const PatchEntry* e = highlighted();
    if (!e) return false;
    if (!e->mine) {
        s.say("shipped patches stay");
        return false;
    }
    const std::string name = e->patch.name;
    std::string error;
    if (!lib_.remove(entry_, &error)) {
        s.say("not deleted: " + error);
        return false;
    }
    entry_ = -1;   // the neighbour that takes its place gets the highlight
    refresh(s);
    s.say("deleted " + name);
    return true;
}

// ---- renaming ----

bool PatchBrowser::startRename(Studio& s) {
    refresh(s);
    hold_.cancel();
    const PatchEntry* e = highlighted();
    if (!e) {
        s.say("no patch to rename");
        return false;
    }
    if (!e->mine) {
        s.say("shipped patches keep their names");
        return false;
    }
    renaming_ = e->path;
    keys_.open("rename patch", e->patch.name);
    return true;
}

void PatchBrowser::keyButton(Studio& s, Btn b, bool down) {
    switch (keys_.button(b, down, s.time)) {
    case kit::Keyboard::Result::Done:
        // A refused name leaves the keyboard up for another try; the strip says why.
        if (rename(s, keys_.text())) keys_.close();
        break;
    case kit::Keyboard::Result::Cancelled: keys_.close(); break;
    default: break;
    }
}

bool PatchBrowser::rename(Studio& s, const std::string& name) {
    const int at = lib_.find(renaming_);
    if (at < 0) {
        s.say("that patch is gone");
        return true;   // nothing left to name: the keyboard can go
    }
    const std::string old = lib_.at(at).patch.name;
    std::string error;
    const int now = lib_.rename(at, name, &error);
    if (now < 0) {
        s.say(error);
        return false;
    }
    const std::string fresh = lib_.at(now).patch.name;
    place(now);
    refresh(s);
    if (fresh == old) return true;   // the same name: nothing to do, and nothing wrong
    // A track's sound names the patch it came from; tracks that carry this one follow it, so
    // the list still marks them. Like the name a save gives, this is not an undo step.
    for (size_t t = 0; t < s.doc.project().sounds.size(); ++t)
        if (s.doc.project().sounds[t].name == old) s.doc.setSoundName((int)t, fresh);
    s.say("renamed to " + fresh);
    return true;
}

void PatchBrowser::update(Studio& s) {
    keys_.update(s.time);
    if (hold_.down()) {
        // A stick moved the highlight while B was down: the ring was for the other patch.
        const PatchEntry* e = highlighted();
        if (!e || e->path != holdPath_) hold_.cancel();
    }
    if (hold_.update(s.time) == kDelete) erase(s);
}

void PatchBrowser::letGo() {
    hold_.cancel();
    keys_.close();
}

std::string PatchBrowser::filterLabel(const Studio& s, int filter) const {
    if (filter != kFilterInstrument) return patchFilterName(filter);
    const Sound& snd = s.doc.project().sounds[(size_t)s.focus()];
    const ModuleInfo* m = snd.instrument.id.empty() ? nullptr : s.registry.find(snd.instrument.id.c_str());
    if (!m) return patchFilterName(filter);
    std::string out = m->name;
    for (char& ch : out)
        if (ch >= 'A' && ch <= 'Z') ch = char(ch - 'A' + 'a');
    return out;
}

// ---- drawing ----

Rect PatchBrowser::infoArea() { return {kInfoX, layout::kScene.y + kListTop, kInfoW, kRowH * kVisible}; }

void PatchBrowser::draw(Canvas& c, const Studio& s, bool details) const {
    const Theme& t = theme();
    const Rect a = layout::kScene;
    const Color blue = hueColor(0), green = hueColor(1);   // blue moves the highlight, green the filter

    // The filter strip: every filter by name, the one in use in green.
    float fx = a.x + kListX;
    const float fy = a.y + kStripY;
    for (int f = 0; f < kPatchFilters; ++f) {
        const std::string label = filterLabel(s, f);
        const bool on = f == filter_;
        kit::caps(c, fx, fy, label, 13.f, on ? green : kit::faint());
        const float w = kit::capsWidth(c, label, 13.f);
        if (on) c.line(fx, fy + 9.f, fx + w - 1.5f, fy + 9.f, green, 2.f, Cap::Butt);
        fx += w + 22.f;
    }
    const int n = (int)shown_.size();
    const int pos = position();
    char count[32];
    if (n > 0) std::snprintf(count, sizeof count, "%d of %d", pos + 1, n);
    else std::snprintf(count, sizeof count, "none");
    kit::caps(c, a.x + kListX + kListW, fy, count, 12.f, kit::dim(), AlignRight | AlignBaseline);

    const float y0 = a.y + kListTop;
    if (n == 0) {
        const float cx = a.x + kListX + kListW * 0.5f, cy = y0 + kRowH * kVisible * 0.5f;
        kit::caps(c, cx, cy - 6.f, lib_.count() == 0 ? "no patches yet" : "no patches here", 16.f, kit::dim(),
                  AlignCenter | AlignBaseline);
        kit::caps(c, cx, cy + 22.f, "x keeps this sound as a patch", 12.f, kit::faint(), AlignCenter | AlignBaseline);
        return;
    }

    // The rows, scrolled so the highlight stays in view.
    int first = (pos < 0 ? 0 : pos) - kVisible / 2;
    if (first > n - kVisible) first = n - kVisible;
    if (first < 0) first = 0;
    const int last = first + kVisible < n ? first + kVisible : n;
    const int onTrack = trackPatch(s);
    const float x0 = a.x + kListX;
    const float markX = x0 + kListW - 112.f;
    const bool holding = hold_.holding() == kDelete;
    // Marks are gathered into one path each: on the track (a dot), the player's own (a ring).
    bool anyDot = false, anyRing = false;
    for (int i = first; i < last; ++i) {
        const PatchEntry& e = lib_.at(shown_[(size_t)i]);
        const float ry = y0 + kRowH * float(i - first);
        const bool sel = i == pos;
        if (sel) {
            c.fillRoundedRect(x0, ry + 3.f, kListW, kRowH - 6.f, 9.f, kit::raised());
            c.fillRoundedRect(x0 + 8.f, ry + 11.f, 4.f, kRowH - 22.f, 2.f, blue);
        }
        const float base = ry + kRowH * 0.5f + 8.5f;
        kit::fitText(c, x0 + 28.f, base, e.patch.name, Font::Regular, type::kBody, markX - x0 - 44.f,
                     sel || i == onTrack ? t.neutral : kit::dim());
        // The delete ring takes the place of the instrument's name while it fills.
        if (!(sel && holding))
            kit::caps(c, x0 + kListW - 18.f, base - 3.f, moduleName(s.registry, e.patch.instrument.id), 12.f,
                      sel ? kit::dim() : kit::faint(), AlignRight | AlignBaseline);
        anyDot = anyDot || i == onTrack;
        anyRing = anyRing || (e.mine && i != onTrack);
    }
    if (anyDot) {
        c.fillCircle(markX, y0 + kRowH * float(onTrack - first) + kRowH * 0.5f, 4.5f, t.neutral);
    }
    if (anyRing) {
        c.beginPath();
        for (int i = first; i < last; ++i) {
            if (!lib_.at(shown_[(size_t)i]).mine || i == onTrack) continue;
            c.circle(markX, y0 + kRowH * float(i - first) + kRowH * 0.5f, 3.8f);
        }
        c.stroke(kit::dim(), 1.5f);
    }
    if (holding && pos >= first && pos < last)
        kit::holdRing(c, markX - 4.f, y0 + kRowH * float(pos - first) + kRowH * 0.5f, hold_.progress(s.time), "delete");
    if (n > kVisible) {
        // Where the window sits in the whole list.
        const float x = x0 + kListW + 10.f, top = y0 + 4.f, len = kRowH * kVisible - 8.f;
        c.line(x, top, x, top + len, t.body, stroke::kHair, Cap::Butt);
        const float a0 = top + len * float(first) / float(n), a1 = top + len * float(last) / float(n);
        c.line(x, a0, x, a1, kit::dim(), 3.f, Cap::Round);
    }

    // The highlighted patch, in full.
    const PatchEntry* e = highlighted();
    if (!e || !details) return;
    const float px = kInfoX, py = y0, ph = kRowH * kVisible;
    c.fillRoundedRect(px, py, kInfoW, ph, 14.f, t.panel);
    c.strokeRoundedRect(px + 0.75f, py + 0.75f, kInfoW - 1.5f, ph - 1.5f, 14.f, holding ? t.neutral : t.body,
                        holding ? stroke::kLine : stroke::kHair);
    kit::fitText(c, px + 24.f, py + 52.f, e->patch.name, Font::Light, type::kTitle, kInfoW - 48.f, t.neutral);
    c.line(px + 24.f, py + 72.f, px + kInfoW - 24.f, py + 72.f, t.body, stroke::kHair, Cap::Butt);

    const char* labels[4] = {"instrument", "fx 1", "fx 2", "mod"};
    const PatchSlot* slots[4] = {&e->patch.instrument, &e->patch.fx[0], &e->patch.fx[1], &e->patch.mod};
    for (int r = 0; r < 4; ++r) {
        const float base = py + 110.f + 40.f * float(r);
        kit::caps(c, px + 24.f, base - 2.f, labels[r], 12.f, kit::dim());
        const bool empty = slots[r]->id.empty();
        const bool missing = !empty && !s.registry.find(slots[r]->id.c_str());
        const char* name = missing ? slots[r]->id.c_str() : moduleName(s.registry, slots[r]->id);
        // The mod row names both sources when there are two: "Buoy + Gull".
        char both[64];
        const PatchSlot& b = e->patch.modB;
        if (r == 3 && !b.id.empty()) {
            const bool bMissing = !s.registry.find(b.id.c_str());
            std::snprintf(both, sizeof both, "%s + %s", name, bMissing ? b.id.c_str() : moduleName(s.registry, b.id));
            name = both;
        }
        c.text(px + 150.f, base, name, Font::Regular, 22.f, (empty && name != both) || missing ? kit::faint() : t.neutral);
    }
    // The style tags, joined in a fixed buffer (no allocation while drawing).
    char tags[64] = "";
    for (const std::string& tag : e->patch.tags) {
        const size_t used = std::strlen(tags);
        std::snprintf(tags + used, sizeof tags - used, "%s%s", used ? ", " : "", tag.c_str());
    }
    kit::caps(c, px + 24.f, py + 268.f, "style", 12.f, kit::dim());
    kit::fitText(c, px + 150.f, py + 270.f, tags[0] ? tags : "none", Font::Regular, 22.f, kInfoW - 174.f,
                 tags[0] ? t.neutral : kit::faint());
    kit::caps(c, px + 24.f, py + 308.f, "octave", 12.f, kit::dim());
    char oct[8];
    if (e->patch.octave == 0) std::snprintf(oct, sizeof oct, "0");
    else std::snprintf(oct, sizeof oct, "%+d", e->patch.octave);
    c.text(px + 150.f, py + 310.f, oct, Font::Regular, 22.f, t.neutral);

    const char* status = e->mine ? "yours" : "shipped";
    Color statusCol = kit::faint();
    if (holding) {
        status = "keep holding b to delete it";
        statusCol = t.neutral;
    } else if (pos == onTrack) {
        status = e->mine ? "yours, on this track" : "on this track";
        statusCol = kit::dim();
    } else if (!missingModule(e->patch, s.registry).empty()) {
        status = "needs a module this build lacks";
    }
    kit::caps(c, px + 24.f, py + ph - 24.f, status, 12.f, statusCol);
}

void PatchBrowser::drawKeyboard(Canvas& c) const { keys_.draw(c, layout::kScene); }

void PatchBrowser::hints(const Studio& s, std::vector<kit::Hint>& out) const {
    using namespace kit;
    if (keys_.isOpen()) {
        keys_.hints(out);
        return;
    }
    if (deleting()) {
        out.push_back(holdHint("B", "keep holding", "delete", true));
        return;
    }
    const PatchEntry* e = highlighted();
    const bool mine = e && e->mine;
    out.push_back(capHint("A", "load"));
    out.push_back(capHint("X", "save"));
    if (mine) out.push_back(holdHint("B", "", "delete"));
    out.push_back(dpadHint(kArmUp | kArmDown | kArmLeft | kArmRight, "patch, filter"));
    // On the player's own patch (a sound already heard) "try" makes way for the delete hint,
    // so the bar keeps room for F2's undo, which matters more after a load. L1 / R1 turn pages
    // here as everywhere, and give their hint up for the same reason.
    if (!mine) out.push_back(capHint("L2", "try"));
    out.push_back(capHint("SELECT", "slots"));   // held: the track's quick slots
}

}  // namespace nr
