// SPDX-License-Identifier: GPL-3.0-or-later
// MIX: the eight strips, the two send buses, and the master chain. The pages are in
// ui/rooms/mix_pages.h, the pictures in ui/rooms/mix_draw.h, the map in docs/controls.md.
//
// - L1 / R1 turn the page; D-pad up / down jump to the previous / next section (levels, sends,
//   send a, send b, master fx, master); D-pad left / right move the focus, and a levels or
//   sends page follows it.
// - On levels and sends pages a tap of Y X B A mutes that colour's track and Select + tap solos
//   it, so resetting a value in MIX is Select + a long press.
// - On a bus page (send a, send b, master fx) the scene is the bus's effect, as in SOUND. Holding
//   Select shows the pick list; Select + D-pad up / down changes the bus's effect, one undo step.
//   An effect that comes back to a bus comes back as it was set when it left, while the tape
//   stays open; one new to a send bus arrives fully wet.
#include <cmath>
#include <cstdio>
#include <map>
#include <string>
#include <vector>

#include "audio/master_chain.h"
#include "ui/kit/draw.h"
#include "ui/rooms/desk.h"
#include "ui/rooms/mix_draw.h"
#include "ui/rooms/mix_pages.h"
#include "ui/scene.h"

namespace nr {

namespace {

constexpr double kPickDelay = 0.4;   // Select held alone this long shows the pick list, as in SOUND
constexpr double kPickFade = 0.1;

bool isDpad(Btn b) { return b == Btn::Up || b == Btn::Down || b == Btn::Left || b == Btn::Right; }

// What each bus's effects were set to when they last left it, so a swap away and back loses
// nothing. Watched while the room is in use; forgotten when another tape opens.
class BusShelf {
public:
    void watch(const Project& p) {
        if (p.name != tape_ || !primed_) {
            for (int b = 0; b < 3; ++b) {
                kept_[b].clear();
                seen_[b] = busModule(p.master, b);
            }
            tape_ = p.name;
            primed_ = true;
            return;
        }
        for (int b = 0; b < 3; ++b) {
            const ModuleState& now = busModule(p.master, b);
            ModuleState& seen = seen_[b];
            if (now.id != seen.id) {
                if (!seen.id.empty()) kept_[b][seen.id] = seen;
                seen = now;
            } else {
                seen.params = now.params;
                seen.on = now.on;
            }
        }
    }
    bool recall(int bus, const std::string& id, ModuleState* out) const {
        const std::map<std::string, ModuleState>::const_iterator it = kept_[bus].find(id);
        if (it == kept_[bus].end()) return false;
        *out = it->second;
        return true;
    }

private:
    std::map<std::string, ModuleState> kept_[3];
    ModuleState seen_[3];
    std::string tape_;
    bool primed_ = false;
};

class MixRoom : public Room {
public:
    MixRoom() { choices_.reserve(16); }

    RoomId id() const override { return RoomId::Mix; }
    PageModel* model() override { return &pages_; }
    // Select + a colour's tap is solo, but only where the four cells are tracks. On the bus,
    // EQ, compressor, and out pages it is the plain reset, as in the other rooms.
    bool selectTaps() const override { return stripPage_; }

    void enter(Studio& s) override {
        followFocus(s);
        notePage(s);
    }

    bool dpad(Studio& s, Btn b) override {
        if (b == Btn::Left || b == Btn::Right) {
            s.doc.setFocusTrack(clamp(s.focus() + (b == Btn::Left ? -1 : 1), 0, kTracks - 1));
            followFocus(s);
            return true;
        }
        if (b != Btn::Up && b != Btn::Down) return false;
        MixPage pages[kMaxMixPages];
        const int n = mixPages(s, pages);
        const int here = pages[clamp(page, 0, n - 1)].section();
        const int want = clamp(here + (b == Btn::Down ? 1 : -1), 0, kMixSections - 1);
        if (want == here) return true;
        for (int i = 0; i < n; ++i) {
            if (pages[i].section() != want) continue;
            page = i;
            break;
        }
        followFocus(s);
        return true;
    }

    bool selectDpad(Studio& s, Btn b) override {
        if (b != Btn::Up && b != Btn::Down) return false;
        if (pages_.at(s, page).kind != MixKind::Bus) return false;
        if (!sel_.down) {
            sel_ = SelectHold();
            sel_.down = true;
            sel_.at = s.time;
        }
        sel_.forced = true;
        changeModule(s, b == Btn::Up ? 1 : -1);
        return true;
    }

    // Select is watched here (and passed on), for the pick list.
    bool button(Studio& s, const BtnEvent& e) override {
        if (e.button == Btn::Select) {
            sel_ = SelectHold();
            if (e.down) {
                sel_.down = true;
                sel_.at = s.time;
            }
            return false;
        }
        if (e.down && sel_.down && !isDpad(e.button)) sel_.other = true;
        return false;
    }

    void tap(Studio& s, int hue, bool select) override {
        const int t = MixPages::trackOf(pages_.at(s, page), hue);
        if (t < 0) return;
        Strip st = s.doc.project().strips[(size_t)t];
        char buf[48];
        if (select) {
            st.solo = !st.solo;
            std::snprintf(buf, sizeof buf, "t%d solo %s", t + 1, st.solo ? "on" : "off");
        } else {
            st.mute = !st.mute;
            std::snprintf(buf, sizeof buf, "t%d %s", t + 1, st.mute ? "muted" : "unmuted");
        }
        s.doc.setStrip(t, st);
        s.say(buf);
    }

    void letGo(Studio& s) override { sel_ = SelectHold(); }

    void update(Studio& s) override {
        shelf_.watch(s.doc.project());
        if (!s.isHeld(Btn::Select) || s.play) sel_ = SelectHold();
        else if (sel_.down && (s.in.pressed & ~(bit(Btn::Select) | bit(Btn::Up) | bit(Btn::Down) | bit(Btn::Left) |
                                                bit(Btn::Right))))
            sel_.other = true;
        const bool pick = pickListUp(s);
        if (pick && pickAt_ < 0.0) pickAt_ = s.time;
        if (!pick) pickAt_ = -1.0;
        followPages(s);
        notePage(s);
    }

    void draw(Canvas& c, Studio& s, int touched) override {
        MixPage pages[kMaxMixPages];
        const int n = mixPages(s, pages);
        const MixPage p = pages[clamp(page, 0, n - 1)];
        std::string title;
        switch (p.kind) {
        case MixKind::Levels:
        case MixKind::Sends:
        case MixKind::Out: mixui::drawConsole(c, s, p, touched); break;
        case MixKind::Eq: mixui::drawEqView(c, s, touched, eqCurve_); break;
        case MixKind::Comp: mixui::drawCompView(c, s, touched); break;
        case MixKind::Bus: title = drawBus(c, s, p, touched); break;
        }
        mixui::drawCaption(c, title, pages_.pageName(s, page), pages, n, clamp(page, 0, n - 1));
    }

    void hints(const Studio& s, std::vector<kit::Hint>& out) const override {
        const MixPage p = pages_.at(s, page);
        if (s.isHeld(Btn::Select)) {
            // The Desk shows redo, solo, and reset.
            if (p.kind == MixKind::Bus) out.push_back(kit::dpadHint(kit::kArmUp | kit::kArmDown, "effect", true));
            return;
        }
        if (p.kind == MixKind::Levels || p.kind == MixKind::Sends) {
            out.push_back(kit::faceHint(15, "mute"));
            out.push_back(kit::capHint("SELECT", "+ tap: solo"));
            out.push_back(kit::capHint("R2", p.kind == MixKind::Levels ? "pan" : "send b", s.altRow));
            out.push_back(kit::dpadHint(kit::kArmLeft | kit::kArmRight, "track"));
        } else if (p.kind == MixKind::Bus) {
            bool alt = false;
            if (p.info)
                for (int h = 0; h < 4; ++h) alt = alt || p.info->pages[p.modPage].alt[h].id;
            out.push_back(kit::capHint("SELECT", "pick"));
            if (alt) out.push_back(kit::capHint("R2", "row 2", s.altRow));
        } else if (p.kind == MixKind::Comp) {
            out.push_back(kit::capHint("R2", "make-up", s.altRow));
        }
        out.push_back(kit::dpadHint(kit::kArmUp | kit::kArmDown, "section"));
        out.push_back(kit::capHint2("L1", "R1", "page"));
    }

private:
    struct SelectHold {
        bool down = false;     // Select is held, as far as the room has seen
        double at = 0.0;       // since when
        bool other = false;    // another button went down during the hold
        bool forced = false;   // Select + D-pad: the list shows at once
    };

    bool pickListUp(const Studio& s) const {
        if (!sel_.down || s.play || pages_.at(s, page).kind != MixKind::Bus) return false;
        return sel_.forced || (!sel_.other && s.time - sel_.at >= kPickDelay);
    }

    // On a levels or sends page, show the four tracks the focus is among.
    // selectTaps() is asked without a Studio, so the answer is kept from the last frame.
    void notePage(const Studio& s) {
        const MixKind kind = pages_.at(s, page).kind;
        stripPage_ = kind == MixKind::Levels || kind == MixKind::Sends;
    }

    void followFocus(const Studio& s) {
        MixPage pages[kMaxMixPages];
        const int n = mixPages(s, pages);
        const MixPage p = pages[clamp(page, 0, n - 1)];
        if (p.kind != MixKind::Levels && p.kind != MixKind::Sends) return;
        for (int i = 0; i < n; ++i)
            if (pages[i].kind == p.kind && pages[i].group == s.focus() / 4) page = i;
    }

    // When the pages change under the room (an effect with more or fewer pages came onto a bus,
    // by a swap or an undo), stay on the same page of the same bus.
    void followPages(Studio& s) {
        MixPage now[kMaxMixPages];
        const int n = mixPages(s, now);
        bool changed = n != lastCount_;
        for (int i = 0; i < n && !changed; ++i) changed = !now[i].same(last_[i]);
        if (changed && lastCount_ > 0 && page == clamp(lastPage_, 0, lastCount_ - 1)) {
            const MixPage was = last_[clamp(lastPage_, 0, lastCount_ - 1)];
            int to = -1;
            for (int i = 0; i < n && to < 0; ++i)
                if (now[i].same(was)) to = i;
            for (int i = 0; i < n && to < 0; ++i)
                if (now[i].kind == was.kind && now[i].group == was.group) to = i;
            if (to >= 0) page = to;
        }
        page = clamp(page, 0, n - 1);
        for (int i = 0; i < n; ++i) last_[i] = now[i];
        lastCount_ = n;
        lastPage_ = page;
    }

    void changeModule(Studio& s, int dir) {
        const MixPage p = pages_.at(s, page);
        if (p.kind != MixKind::Bus) return;
        busChoices(s, choices_);
        const ModuleState& cur = busModule(s.doc.project().master, p.group);
        const int n = (int)choices_.size();
        const int at = busChoiceOf(choices_, cur.id);
        const int next = at < 0 ? 0 : ((at + dir) % n + n) % n;
        if (next == at) {
            s.say("the only effect so far");
            return;
        }
        // What leaves goes on the shelf as it is set now; what arrives comes off it as it was
        // set when it left, or at its defaults (fully wet on a send) the first time.
        shelf_.watch(s.doc.project());
        const ModuleInfo* info = choices_[(size_t)next];
        ModuleState fresh;
        if (info) {
            if (p.group == kBusMaster) {
                fresh.id = info->id;
                defaultParams(*info, fresh.params.data());
            } else {
                fresh = sendBusModule(*info);
            }
            ModuleState kept;
            if (shelf_.recall(p.group, fresh.id, &kept)) fresh = kept;
        }
        s.doc.setMasterModule(busSlot(p.group), fresh, busLabel(p.group));
        shelf_.watch(s.doc.project());

        // Stay on the first page of the same bus.
        MixPage pages[kMaxMixPages];
        const int count = mixPages(s, pages);
        for (int i = 0; i < count; ++i) {
            if (pages[i].kind == MixKind::Bus && pages[i].group == p.group) {
                page = i;
                break;
            }
        }
        s.say(std::string(busLabel(p.group)) + ": " + (info ? info->name : "empty"));
    }

    // A bus page: its effect's scene (or the empty socket), its meter, and the pick list.
    // Returns the caption's title.
    std::string drawBus(Canvas& c, Studio& s, const MixPage& p, int touched) {
        const ModuleState& ms = busModule(s.doc.project().master, p.group);
        std::string title;
        if (ms.id.empty()) {
            mixui::drawEmptyBus(c, p.group);
            title = "empty";
        } else {
            SceneInput si;
            si.area = layout::kScene;
            si.info = p.info;
            si.params = ms.params.data();
            si.live = p.group == kBusMaster ? &s.live.masterFx : &s.live.sendFx[p.group];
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
                static const ModuleInfo kMissing = {"", "missing", ModuleKind::Effect, 1, kBlank, ""};
                si.info = &kMissing;
                drawScene(c, "", si);
                title = ms.id + " (missing)";
            }
        }
        if (pickAt_ >= 0.0) {
            busChoices(s, choices_);
            mixui::PickList v;
            v.title = busLabel(p.group);
            v.choices = choices_.data();
            v.count = (int)choices_.size();
            v.current = busChoiceOf(choices_, ms.id);
            v.alpha = sel_.forced ? 1.f : clamp(float((s.time - pickAt_) / kPickFade) + 0.25f, 0.f, 1.f);
            mixui::drawPickList(c, v);
        } else {
            mixui::drawBusMeter(c, s, p.group);
        }
        return title;
    }

    MixPages pages_;
    BusShelf shelf_;
    mixui::EqCurve eqCurve_;
    mutable std::vector<const ModuleInfo*> choices_;
    SelectHold sel_;
    double pickAt_ = -1.0;   // when the pick list came up; < 0 while it is down
    bool stripPage_ = true;  // the page's cells are tracks (levels or sends)
    MixPage last_[kMaxMixPages];
    int lastCount_ = 0;
    int lastPage_ = 0;
};

}  // namespace

std::unique_ptr<Room> makeMixRoom() { return std::unique_ptr<Room>(new MixRoom()); }

}  // namespace nr
