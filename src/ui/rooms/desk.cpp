// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/rooms/desk.h"

#include <cmath>
#include <cstdio>

#include "audio/machine.h"
#include "model/chord_play.h"
#include "model/music.h"
#include "ui/help/gull.h"
#include "ui/kit/draw.h"
#include "ui/rooms/edits.h"

namespace nr {

namespace {

// Colour buttons in colour order: Y blue, X green, B white, A orange.
int hueOfButton(Btn b) {
    switch (b) {
    case Btn::Y: return 0;
    case Btn::X: return 1;
    case Btn::B: return 2;
    case Btn::A: return 3;
    default: return -1;
    }
}

bool isDpad(Btn b) { return b == Btn::Up || b == Btn::Down || b == Btn::Left || b == Btn::Right; }

const Color kClearedTo = rgb(0x0B0B0E);   // what the platform's canvas clears each frame to

bool sameColor(Color a, Color b) { return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a; }

int fineSteps(Btn b) {
    switch (b) {
    case Btn::Left: return -1;
    case Btn::Right: return 1;
    case Btn::Up: return 10;
    case Btn::Down: return -10;
    default: return 0;
    }
}

// How far a stick is pushed along its stronger axis.
float deflection(float x, float y) {
    const float ax = std::fabs(x), ay = std::fabs(y);
    return ax > ay ? ax : ay;
}

// The frame's edges in order. Frames made by hand without events get them from the bit masks.
int collectEdges(const InputFrame& f, BtnEvent* out, int cap) {
    if (f.eventCount > 0) {
        const int n = f.eventCount < InputFrame::kMaxEvents ? f.eventCount : InputFrame::kMaxEvents;
        for (int i = 0; i < n && i < cap; ++i) out[i] = f.events[i];
        return n < cap ? n : cap;
    }
    int n = 0;
    for (int i = 0; i < int(Btn::Count) && n + 2 <= cap; ++i) {
        const Btn b = Btn(i);
        const bool p = f.wasPressed(b), r = f.wasReleased(b), h = f.isHeld(b);
        BtnEvent down, up;
        down.button = up.button = b;
        down.down = true;
        up.down = false;
        down.time = up.time = f.time;
        if (p && r) {
            if (h) { out[n++] = up; out[n++] = down; }
            else { out[n++] = down; out[n++] = up; }
        } else if (p) {
            out[n++] = down;
        } else if (r) {
            out[n++] = up;
        }
    }
    return n;
}

}  // namespace

Desk::Desk(Studio& s) : s_(s) {
    rooms_[(int)RoomId::Sound] = makeSoundRoom();
    rooms_[(int)RoomId::Tape] = makeTapeRoom();
    rooms_[(int)RoomId::Mix] = makeMixRoom();
    rooms_[(int)RoomId::Notes] = makeNotesRoom();
    lastFocus_ = s.focus();
    lastRoom_ = room_;
    s.room = room_;
    hintScratch_.reserve(16);
}

Desk::~Desk() {}

void Desk::projectChanged() {
    keys_.releaseAll(s_);
    keys_.forget();
    chords_.releaseAll(s_);
    chords_.forget();
    clock_.close(s_);
    s_.clockAsked = ClockRequest();
    performParams_.letGo(s_, nullptr);
    performPage_.forget(s_);
    quick_.forget();
    params_.letGo(s_, nullptr);
    for (int i = 0; i < 4; ++i) rooms_[i]->letGo(s_);
    sheet_.forget();
    for (Colour& c : colour_) c = Colour();
    for (int i = 0; i < 4; ++i) rooms_[i]->page = 0;
    lastFocus_ = s_.focus();
    s_.shelf.clear();
    pageChanged();
}

void Desk::setRoom(RoomId room) {
    if (room == room_) return;
    clock_.close(s_);
    params_.letGo(s_, current().model());
    room_ = room;
    s_.room = room;
    current().enter(s_);
    current().clampPage(s_);
    pageChanged();
}

void Desk::pageChanged() {
    rowToggled_ = false;
    lastHue_ = 0;
    pageRoom_ = room_;
    pageSeen_ = current().page;
}

bool Desk::pageHasSecondRow() const {
    Room& r = *rooms_[(int)room_];
    PageModel* m = r.model();
    if (!m) return false;
    for (int h = 0; h < 4; ++h)
        if (m->cell(s_, r.page, 1, h).name) return true;
    return false;
}

int Desk::nudgeHue() const {
    Room& r = *rooms_[(int)room_];
    PageModel* m = r.model();
    if (!m) return lastHue_;
    const int row = s_.altRow ? 1 : 0;
    if (m->cell(s_, r.page, row, lastHue_).name) return lastHue_;
    for (int h = 0; h < 4; ++h)
        if (m->cell(s_, r.page, row, h).name) return h;
    return lastHue_;
}

void Desk::updateMode() {
    const bool base = s_.in.play;
    const bool borrowPlay = !base && s_.isHeld(Btn::L2);
    // In the thirds note layout R2 is the keys' shift (ui/rooms/prefs.h), so it borrows nothing.
    // Nor on the chord surface, where it adds a ninth, nor with Select held on a synth track,
    // where it shows the perform page's second row.
    const bool synth = !KeySurface::pads(s_);
    const bool borrowEdit = base && s_.isHeld(Btn::R2) && s_.prefs.noteLayout != NoteLayout::Thirds &&
                            !ChordSurface::on(s_) && !(synth && s_.isHeld(Btn::Select));
    s_.play = (base && !borrowEdit) || borrowPlay;
    // The second row belongs to EDIT proper: borrowing EDIT from PLAY shows the main row. Where R2
    // toggles it, it stays in sight while L2 borrows PLAY to try the sound (wave 11).
    const bool editProper = !base && (!s_.play || current().rowToggles());
    s_.altRow = editProper && (current().rowToggles() ? rowToggled_ : s_.isHeld(Btn::R2));
}

void Desk::watch() {
    const bool overlay = compass_ || sheet_.isOpen() || clock_.isOpen();
    if (s_.play == lastPlay_ && room_ == lastRoom_ && s_.focus() == lastFocus_ && overlay == lastOverlay_) return;
    keys_.releaseAll(s_);
    chords_.releaseAll(s_);
    performParams_.letGo(s_, &performPage_);
    params_.letGo(s_, roomAt(lastRoom_).model());
    roomAt(lastRoom_).letGo(s_);
    for (Colour& c : colour_) c = Colour();
    lastPlay_ = s_.play;
    lastRoom_ = room_;
    lastFocus_ = s_.focus();
    lastOverlay_ = overlay;
}

void Desk::input(const InputFrame& f) {
    s_.in = f;
    BtnEvent edges[InputFrame::kMaxEvents * 2];
    const int n = collectEdges(f, edges, InputFrame::kMaxEvents * 2);
    for (int i = 0; i < n; ++i) {
        const BtnEvent& e = edges[i];
        if (e.down) s_.held |= bit(e.button);
        else s_.held &= ~bit(e.button);
        updateMode();
        watch();
        edge(e);
        watch();
    }
    s_.held = f.held;
    updateMode();
    watch();

    flick(f);
    updateMode();
    watch();

    if (compass_ || sheet_.isOpen()) return;
    if (clock_.isOpen()) {
        const float axes[4] = {f.lx, f.ly, f.rx, f.ry};
        clock_.sticks(s_, axes);
        return;
    }
    if (s_.play) {
        const float axes[4] = {f.lx, f.ly, f.rx, f.ry};
        const bool perform = performShowing();
        if (perform) {
            // Select held: the sticks set the perform page, and the chord surface's bends hold
            // still until it is let go.
            keys_.sticks(s_, 0.f, 0.f, 0.f, 0.f);
            performParams_.sticks(s_, performPage_, performPage_.page(), s_.isHeld(Btn::R2) ? 1 : 0, axes);
            if (performParams_.touched() >= 0) r2Tap_ = false;
        } else {
            if (performWas_) {
                performParams_.letGo(s_, &performPage_);
                performPage_.firstPage();
            }
            const bool chords = ChordSurface::on(s_);
            if (current().playSticks(s_, axes)) {
                keys_.sticks(s_, 0.f, 0.f, 0.f, 0.f);
                if (chords) chords_.sticks(s_, nullptr);
            } else if (chords) {
                keys_.sticks(s_, 0.f, 0.f, 0.f, 0.f);   // the sticks bend chords, not pitch
                chords_.sticks(s_, axes);
            } else {
                keys_.sticks(s_, f.lx, f.ly, f.rx, f.ry);
            }
        }
        performWas_ = perform;
    } else if (current().ownsSticks(s_)) {
        const float axes[4] = {f.lx, f.ly, f.rx, f.ry};
        params_.letGo(s_, current().model());
        current().sticks(s_, axes);
    } else if (PageModel* m = current().model()) {
        const float axes[4] = {f.lx, f.ly, f.rx, f.ry};
        params_.sticks(s_, *m, current().page, row(), axes);
        for (int h = 0; h < 4; ++h)
            if (params_.moving(h)) lastHue_ = h;
    }
}

// While Menu is held, a stick pushed past kFlickOn picks the room in that direction, once
// per push: it has to come back under kFlickOff before it can pick again.
void Desk::flick(const InputFrame& f) {
    const float x[2] = {f.lx, f.rx}, y[2] = {f.ly, f.ry};
    for (int i = 0; i < 2; ++i) {
        const float d = deflection(x[i], y[i]);
        if (d < kFlickOff) {
            flickArmed_[i] = true;
            continue;
        }
        if (!compass_ || !flickArmed_[i] || d < kFlickOn) continue;
        flickArmed_[i] = false;
        if (std::fabs(x[i]) > std::fabs(y[i])) pick(x[i] > 0.f ? RoomId::Tape : RoomId::Notes);
        else pick(y[i] > 0.f ? RoomId::Sound : RoomId::Mix);
    }
}

void Desk::pick(RoomId room) {
    setRoom(room);
    menuUsed_ = true;
    if (sheet_.isOpen()) sheet_.close(s_);
}

void Desk::edge(const BtnEvent& e) {
    const Btn b = e.button;

    if (b == Btn::Menu) {
        if (sheet_.ownsMenu()) {
            // The controls card shows the rooms layer while Menu is held; the compass stays away.
            sheet_.button(s_, b, e.down);
            return;
        }
        if (e.down) {
            compass_ = true;
            menuUsed_ = false;
            menuAt_ = e.time;
            // A stick already pushed when Menu goes down is not a flick.
            if (deflection(s_.in.lx, s_.in.ly) >= kFlickOff) flickArmed_[0] = false;
            if (deflection(s_.in.rx, s_.in.ry) >= kFlickOff) flickArmed_[1] = false;
        } else if (compass_) {
            compass_ = false;
            // A tap opens or closes the sheet. A hold that showed the compass is not a tap: let go
            // without a direction, nothing changes.
            if (!menuUsed_ && e.time - menuAt_ < kTapSeconds) {
                if (sheet_.isOpen()) {
                    sheet_.close(s_);
                } else if (!s_.refusedWhileLocked()) {   // the sheet edits the tape
                    PageModel* m = current().model();
                    sheet_.open(s_, clock_.isOpen() ? std::string("clock")
                                                    : (m ? m->pageName(s_, current().page) : std::string()));
                }
            }
        }
        return;
    }

    if (compass_) {
        if (e.down) {
            switch (b) {
            case Btn::Up: pick(RoomId::Sound); return;
            case Btn::Right: pick(RoomId::Tape); return;
            case Btn::Down: pick(RoomId::Mix); return;
            case Btn::Left: pick(RoomId::Notes); return;
            case Btn::L1:
            case Btn::R1:
                cycleFocus(b == Btn::L1 ? -1 : 1);
                menuUsed_ = true;
                if (sheet_.isOpen()) sheet_.close(s_);
                return;
            default: break;
            }
        }
        // While the compass is up, only the always-available buttons do anything else.
        if (b != Btn::Start && b != Btn::F1 && b != Btn::F2) return;
    }

    // Always available.
    if (b == Btn::Start || b == Btn::F1 || b == Btn::F2) {
        if (!e.down) return;
        if (b == Btn::Start) {
            if (!s_.isHeld(Btn::Select)) s_.host.togglePlay();   // Select + Start belongs to front ends
        } else if (b == Btn::F1) {
            // Select + F1: this take the other way from the record mode (replace or overdub).
            if (!sheet_.isOpen()) s_.host.toggleRecord(s_.isHeld(Btn::Select));
        } else if (!sheet_.isOpen() && !s_.refusedWhileLocked()) {
            if (s_.isHeld(Btn::Select)) {
                const std::string label = s_.doc.redoLabel();
                if (s_.redo()) s_.say("redo " + label);
                else s_.say("nothing to redo");
            } else {
                const std::string label = s_.doc.undoLabel();
                if (s_.undo()) s_.say("undo " + label);
                else s_.say("nothing to undo");
            }
        }
        return;
    }

    if (sheet_.isOpen()) {
        sheet_.button(s_, b, e.down);
        return;
    }
    if (clock_.isOpen()) {
        clock_.button(s_, e);
        return;
    }
    if (s_.play) playEdge(e);
    else editEdge(e);
}

void Desk::playEdge(const BtnEvent& e) {
    const Btn b = e.button;
    if (b != Btn::R2) {
        if (e.down) r2Tap_ = false;
    } else if (e.down) {
        r2Tap_ = performShowing();
        r2At_ = e.time;
    } else if (r2Tap_) {
        r2Tap_ = false;
        if (performShowing() && e.time - r2At_ < kTapSeconds) {
            performParams_.letGo(s_, &performPage_);
            performPage_.turnPage();
        }
    }
    // A press the Desk kept below keeps its release.
    if (e.down) {
        playSwallowed_ &= ~bit(b);
    } else if (playSwallowed_ & bit(b)) {
        playSwallowed_ &= ~bit(b);
        return;
    }
    // Select + L1 / R1: the focused synth track's surface, keys or chords. A drum track keeps
    // its banks (and the NOTES room its steps).
    if (e.down && (b == Btn::L1 || b == Btn::R1) && s_.isHeld(Btn::Select) && !KeySurface::pads(s_)) {
        keys_.releaseAll(s_);
        chords_.releaseAll(s_);
        ChordSurface::stepSurface(s_, b == Btn::L1 ? -1 : 1);
        chords_.showBanner(s_);
        playSwallowed_ |= bit(b);
        return;
    }
    // Select + L2 (the slider at PLAY): the focused synth track's arpeggio on and off, on either
    // surface and before the room (NOTES step entry ties on L2 alone). The press is kept from
    // the keys' sustain and the chords' major seventh for as long as it is held.
    if (e.down && b == Btn::L2 && s_.in.play && s_.isHeld(Btn::Select) && !KeySurface::pads(s_)) {
        PerformPage::toggleArp(s_);
        chords_.muteL2();
        playSwallowed_ |= bit(b);
        return;
    }
    // Select held (on chords, Select + R2): the eight buttons are the track's quick slots, before
    // the room and the surface.
    if (e.down && KeySurface::keyOf(b) >= 0 && quickLayer(s_)) {
        const bool pads = KeySurface::pads(s_);
        quick_.press(s_, KeySurface::keyOf(b));
        if (KeySurface::pads(s_) != pads) {
            // Keys became pads, or the other way round: what is held means nothing on the other.
            keys_.releaseAll(s_);
            chords_.releaseAll(s_);
        }
        playSwallowed_ |= bit(b);
        return;
    }
    if (current().playButton(s_, e)) return;   // the room kept it
    if (ChordSurface::on(s_)) {
        chords_.edge(s_, e, current());
        return;
    }
    const int key = KeySurface::keyOf(b);
    if (key >= 0) {
        if (e.down) keys_.press(s_, key);
        else keys_.release(s_, key);
        current().played(s_, key, keys_.noteOf(key), e.down);
        return;
    }
    if (e.down && b == Btn::L1) keys_.shift(s_, -1);
    else if (e.down && b == Btn::R1) keys_.shift(s_, 1);
    else if (b == Btn::L2 && s_.in.play) keys_.setSustain(s_, e.down);   // borrowed PLAY has no sustain
}

void Desk::editEdge(const BtnEvent& e) {
    const Btn b = e.button;
    Room& r = current();
    if (r.button(s_, e)) return;   // the room kept it
    PageModel* m = r.model();
    const int hue = hueOfButton(b);
    if (hue >= 0) {
        Colour& c = colour_[hue];
        if (e.down) {
            c.down = true;
            c.at = e.time;
            c.used = false;
            c.select = s_.isHeld(Btn::Select);
            if (r.dpadNudges()) lastHue_ = hue;   // pressing a colour is touching its cell
            if (c.select && !r.selectTaps()) {
                if (m) params_.reset(s_, *m, r.page, row(), hue);
                c.used = true;
            }
        } else if (c.down) {
            c.down = false;
            if (!c.used) {
                const double held = e.time - c.at;
                if (held < kTapSeconds) r.tap(s_, hue, c.select || s_.isHeld(Btn::Select));
                else if (r.selectTaps() && c.select && m) params_.reset(s_, *m, r.page, row(), hue);
            }
        }
        return;
    }
    if (isDpad(b)) {
        if (!e.down) return;
        // A colour held: fine adjust for that colour.
        bool fine = false;
        for (int h = 0; h < 4; ++h) {
            if (!colour_[h].down) continue;
            if (m) params_.fine(s_, *m, r.page, row(), h, fineSteps(b));
            colour_[h].used = true;
            lastHue_ = h;
            fine = true;
        }
        if (fine) return;
        if (s_.isHeld(Btn::Select)) {
            // Select + D-pad is the room's; where the D-pad nudges, anything else does nothing.
            if (!r.selectDpad(s_, b) && !r.dpadNudges()) r.dpad(s_, b);
            return;
        }
        if (r.dpadNudges()) {
            if (m) params_.fine(s_, *m, r.page, row(), nudgeHue(), fineSteps(b));
            return;
        }
        r.dpad(s_, b);
        return;
    }
    if (b == Btn::R2) {
        // Where R2 toggles the second row. (In PLAY it is the borrow, and this is not reached
        // with the slider at PLAY.)
        if (e.down && !s_.in.play && r.rowToggles()) {
            if (rowToggled_ || pageHasSecondRow()) {
                params_.letGo(s_, m);
                rowToggled_ = !rowToggled_;
            } else {
                s_.say("this page has one row");
            }
        }
        return;
    }
    if (e.down && (b == Btn::L1 || b == Btn::R1)) {
        const int dir = b == Btn::L1 ? -1 : 1;
        if (!r.shoulder(s_, dir)) turnPage(dir);
    }
}

void Desk::turnPage(int dir) {
    Room& r = current();
    PageModel* m = r.model();
    if (!m) return;
    const int n = m->pageCount(s_);
    const int np = clamp(r.page + dir, 0, n > 0 ? n - 1 : 0);
    if (np == r.page) return;
    params_.letGo(s_, m);
    r.page = np;
    pageChanged();
}

void Desk::cycleFocus(int dir) { s_.doc.setFocusTrack((s_.focus() + dir + kTracks) % kTracks); }

void Desk::update() {
    current().clampPage(s_);
    // A room may turn its own page (a module swap, the mixer following the focus).
    if (pageRoom_ != room_ || pageSeen_ != current().page) pageChanged();
    if (rowToggled_ && !pageHasSecondRow()) rowToggled_ = false;
    updateMode();
    s_.shelf.watch(s_.doc.project());
    current().update(s_);
    sheet_.update(s_);
    chords_.update(s_, current());
    performPage_.sync(s_);
    if (s_.clockAsked.of != ClockRequest::Of::None) {
        const ClockRequest at = s_.clockAsked;
        s_.clockAsked = ClockRequest();
        clock_.open(s_, at);
        watch();   // what the surface and the room had in hand is let go
    }
    clock_.update(s_);
    if (clock_.isOpen() && clock_.at().of == ClockRequest::Of::Kept) chords_.setPlace(int(clock_.at().at));
}

bool Desk::compassShowing() const { return compass_ && s_.in.time - menuAt_ >= kTapSeconds - 1e-9; }

bool Desk::performShowing() const {
    return s_.play && s_.in.play && s_.isHeld(Btn::Select) && !compass_ && !sheet_.isOpen() && !clock_.isOpen() &&
           !KeySurface::pads(s_);
}

bool Desk::slotsShowing() const { return quickLayer(s_) && !compass_ && !sheet_.isOpen() && !clock_.isOpen(); }

void Desk::afterSnapshot() {
    if (s_.play) keys_.reapplyOffsets(s_);
}

// ---- drawing ----

void Desk::draw(Canvas& c) {
    const Theme& t = theme();
    // The canvas starts each frame cleared to the standard background (DESIGN.md section 8).
    // Painting that colour over it again shaded every pixel of the screen a second time, so
    // only a theme with another background pays for the fill.
    if (!sameColor(t.background, kClearedTo)) c.fillRect(0.f, 0.f, kCanvasW, kCanvasH, t.background);

    Room& r = current();
    const Rect sc = layout::kScene;
    // The colour under the thumb: a stick moving it, or its button held for fine adjust.
    int touched = -1;
    if (!s_.play) {
        touched = params_.touched();
        for (int h = 0; h < 4 && touched < 0; ++h)
            if (colour_[h].down) touched = h;
    }
    const bool clock = clock_.isOpen();
    const bool overlay = compass_ || sheet_.isOpen() || clock;
    const bool chords = s_.play && !overlay && ChordSurface::on(s_);
    // A card over the scene and the parameter band (the controls card, the welcome): the room
    // under it is not drawn at all.
    const bool covered = sheet_.coversRoom();
    if (!covered) {
        c.save();
        c.clip(sc.x, sc.y, sc.w, sc.h);
        if (clock) clock_.draw(c, s_);
        else r.draw(c, s_, touched);
        if (chords) chords_.drawBanner(c, s_);
        if (slotsShowing()) quick_.draw(c, s_);
        c.restore();
    }

    kit::CellView cells[4];
    PageModel* m = r.model();
    int rowMark = 0;
    if (clock) {
        clock_.cells(s_, cells);
    } else if (performShowing()) {
        // Select held in PLAY: the track's perform settings, R2 for the second row.
        const int prow = s_.isHeld(Btn::R2) ? 1 : 0;
        performParams_.cells(s_, performPage_, performPage_.page(), prow, cells);
        rowMark = prow + 1;
    } else {
        if (m) params_.cells(s_, *m, r.page, row(), cells);
        if (m && r.dpadNudges() && !s_.play) {
            const int h = nudgeHue();
            cells[h].marked = cells[h].used;
        }
        if (m) r.dressCells(s_, row(), cells);
        rowMark = pageHasSecondRow() ? (row() == 1 ? 2 : 1) : 0;
    }
    if (!covered) kit::drawParamBand(c, cells, rowMark);

    drawStatus(c);

    std::vector<kit::Hint>& hs = hintScratch_;
    hs.clear();
    hints(hs);
    kit::PlayKeys keys;
    if (chords) {
        chords_.playKeys(s_, keys);
    } else if (s_.play && !overlay) {
        for (int k = 0; k < KeySurface::kKeys; ++k) {
            keys.names[k] = keys_.label(s_, k);
            keys.held[k] = keys_.held(k);
        }
        keys_.chordMarks(s_, keys.mark);   // the chord lane's chord at the playhead
        char buf[16];
        if (KeySurface::pads(s_)) {
            keys.shiftName = "bank";
            std::snprintf(buf, sizeof buf, "%d", keys_.padBank(s_.focus()) + 1);
        } else {
            const int octave = s_.doc.project().sounds[(size_t)s_.focus()].octave;
            if (octave == 0) std::snprintf(buf, sizeof buf, "0");
            else std::snprintf(buf, sizeof buf, "%+d", octave);
        }
        keys.shiftText = buf;
        keys.sustain = keys_.sustain();
        r.playKeys(s_, keys);
    }
    if (slotsShowing()) {
        static const char* const kNumbers[kQuickSlots] = {"1", "2", "3", "4", "5", "6", "7", "8"};
        for (int k = 0; k < kQuickSlots; ++k) {
            keys.names[k] = kNumbers[k];
            keys.mark[k] = 0;
        }
    }
    kit::drawHints(c, hs, s_.play, s_.play && !overlay ? &keys : nullptr);

    if (sheet_.isOpen()) {
        c.save();
        if (!covered) c.clip(sc.x, sc.y, sc.w, sc.h);
        sheet_.draw(c, s_);
        c.restore();
    }
    if (compassShowing()) drawCompass(c);
}

void Desk::drawStatus(Canvas& c) {
    const kit::StatusInfo st = statusInfo();
    kit::drawStatus(c, st);
    if (kit::tipShows(st)) {
        // A first-day tip: the guide's gull says it.
        c.save();
        c.setAlpha(clamp(st.tipAlpha, 0.f, 1.f));
        drawGull(c, "head", kit::kTipX, 4.f, 40.f, 0.7f);
        c.restore();
    }
}

kit::StatusInfo Desk::statusInfo() const {
    kit::StatusInfo st;
    st.tape = s_.host.tapeName();
    st.transport = s_.rec.on ? 2 : (s_.live.playing ? 1 : 0);
    // The record light wears a mark in overdub: the take's mode while recording, else the setting.
    st.overdub = s_.rec.on ? s_.rec.overdub : s_.prefs.recordMode == RecordMode::Overdub;
    const double pos = s_.tapePos();
    st.seconds = pos / double(kSampleRate);
    const Arrangement& a = s_.arr();
    const int64_t tick = s_.tickAtFrame(pos);
    const int64_t bar = s_.ticksPerBar();
    const int64_t beatLen = int64_t(kPPQ) * 4 / (a.sigDen > 0 ? a.sigDen : 4);
    st.bar = int(tick / bar) + 1;
    st.beat = int((tick % bar) / beatLen) + 1;
    st.bpm = a.bpm;
    const MachineSpec* m = findMachine(a.machine.c_str());
    st.machine = m ? m->name : a.machine;
    st.focus = s_.focus();
    // The longest callback of the last second or two, not the average: it is the long ones
    // that run out of time.
    st.load = s_.live.loadWorst;
    if (s_.time < s_.overloadUntil) {
        st.overload = true;
        st.overloadPulse = std::fmod(float(s_.overloadUntil - s_.time) * 3.f, 1.f);   // three flashes a second
    }
    if (!s_.flash.empty() && s_.time < s_.flashUntil) {
        st.flash = s_.flash;
        st.flashAlpha = clamp(float((s_.flashUntil - s_.time) / 0.4), 0.f, 1.f);
    }
    if (!s_.busy.empty()) {
        st.busy = s_.busy;
        st.busyPulse = 0.5f + 0.5f * std::sin(float(s_.time) * 7.f);
    }
    if (!s_.tip.empty() && !sheet_.isOpen() && !compass_) {
        st.tip = s_.tip;
        st.tipAlpha = s_.tipAlpha;
    }
    return st;
}

void Desk::drawCompass(Canvas& c) {
    const Theme& t = theme();
    const Rect sc = layout::kScene;
    c.fillRect(sc.x, sc.y, sc.w, sc.h, t.background.alpha(0.95f));
    const float cx = sc.cx(), cy = sc.y + 228.f;

    // The rose: a ring and four spokes, the current room's spoke solid.
    const float r = 54.f;
    c.strokeCircle(cx, cy, r, t.body, stroke::kHair);
    c.fillCircle(cx, cy, 4.f, t.neutral);
    const RoomId order[4] = {RoomId::Sound, RoomId::Tape, RoomId::Mix, RoomId::Notes};
    const float dx[4] = {0.f, 1.f, 0.f, -1.f}, dy[4] = {-1.f, 0.f, 1.f, 0.f};
    for (int i = 0; i < 4; ++i) {
        const bool here = order[i] == room_;
        c.line(cx + dx[i] * 14.f, cy + dy[i] * 14.f, cx + dx[i] * (r + 18.f), cy + dy[i] * (r + 18.f),
               here ? t.neutral : t.body, here ? stroke::kLine : stroke::kHair);
        const float lx = cx + dx[i] * 196.f, ly = cy + dy[i] * 118.f;
        const char* name = roomName(order[i]);
        const std::string up = kit::upper(name);
        c.text(lx, ly + 11.f, up.c_str(), here ? Font::Medium : Font::Light, 34.f, here ? t.neutral : kit::dim(),
               AlignCenter | AlignBaseline, 5.f);
        if (here) {
            const float w = c.textWidth(up.c_str(), Font::Medium, 34.f, 5.f);
            c.line(lx - w * 0.5f, ly + 24.f, lx + w * 0.5f - 5.f, ly + 24.f, t.neutral, 2.f, Cap::Butt);
        }
    }

    // The tracks, L1 / R1 either side.
    const float ty = sc.bottom() - 56.f;
    const float cell = 54.f;
    const float x0 = cx - cell * 4.f;
    kit::keyCap(c, x0 - 52.f, ty, "L1", s_.isHeld(Btn::L1));
    kit::keyCap(c, x0 + cell * 8.f + 22.f, ty, "R1", s_.isHeld(Btn::R1));
    for (int i = 0; i < kTracks; ++i) {
        const float x = x0 + cell * float(i) + 6.f;
        char buf[8];
        std::snprintf(buf, sizeof buf, "%d", i + 1);
        const bool f = i == s_.focus();
        if (f) c.fillRoundedRect(x, ty - 18.f, cell - 12.f, 36.f, 8.f, t.neutral);
        else c.strokeRoundedRect(x + 0.75f, ty - 17.25f, cell - 13.5f, 34.5f, 8.f, t.body, stroke::kHair);
        c.text(x + (cell - 12.f) * 0.5f, ty + 1.f, buf, Font::Medium, 18.f, f ? t.background : kit::dim(),
               AlignCenter | AlignMiddle);
    }
    kit::caps(c, cx, ty - 34.f, "track", 12.f, kit::dim(), AlignCenter | AlignBaseline);
}

void Desk::hints(std::vector<kit::Hint>& out) const {
    using namespace kit;
    if (compass_) {
        out.push_back(dpadHint(kArmUp, "sound", room_ == RoomId::Sound));
        out.push_back(dpadHint(kArmRight, "tape", room_ == RoomId::Tape));
        out.push_back(dpadHint(kArmDown, "mix", room_ == RoomId::Mix));
        out.push_back(dpadHint(kArmLeft, "notes", room_ == RoomId::Notes));
        out.push_back(stickHint(0.f, 0.f, "or flick"));
        out.push_back(capHint2("L1", "R1", "track"));
        // Let go at once and it was a tap (the sheet); once the compass shows, letting go keeps things as they are.
        out.push_back(capHint("MENU", compassShowing() ? "let go: stay" : (sheet_.isOpen() ? "tap: close" : "tap: system"),
                              true));
        return;
    }
    if (sheet_.isOpen()) {
        sheet_.hints(s_, out);
        out.push_back(capHint("START", s_.transport ? "stop" : "play"));
        return;
    }
    if (clock_.isOpen()) {
        clock_.hints(s_, out);
        return;
    }
    const bool select = s_.isHeld(Btn::Select);
    // In TAPE with a selection, a recording is a punch into it (app/recorder.h).
    const bool punch = room_ == RoomId::Tape && s_.tapeSel.on;
    if (s_.play) {
        if (slotsShowing()) out.push_back(dpadHint(kArmUp | kArmRight | kArmDown | kArmLeft, "slots", true));
        if (performPage_.listening() == s_.focus()) out.push_back(stickHint(0.f, 0.f, "phrase: listening", true));
        if (ChordSurface::on(s_)) {
            chords_.hints(s_, out);
            return;
        }
        if (performShowing()) {
            // Select held on the keys: the perform page in the band; these are the rest.
            const bool arp = s_.doc.project().sounds[(size_t)s_.focus()].perform.arp != ArpMode::Off;
            out.push_back(capHint2("L1", "R1", "chords"));
            out.push_back(capHint("L2", "arp on/off", arp));   // lit while it is on
            // A tap of R2 turns to the page with the phrase and the lane, held it shows the second row.
            out.push_back(capHint("R2", s_.isHeld(Btn::R2) ? "row 2" : "more", s_.isHeld(Btn::R2)));
            out.push_back(stickHint(0.f, 0.f, "perform"));
            out.push_back(capHint("F2", "redo"));
            if (!s_.rec.on) out.push_back(capHint("F1", recordHint(s_, punch, true)));   // a take the other way
            return;
        }
        if (rooms_[(int)room_]->playHints(s_, out)) return;
        // The chord the lane has here, whose notes the keys show.
        if (const ChordEvent* e = KeySurface::laneChord(s_)) {
            char name[24];
            out.push_back(capHint(capChordName(e->chord, s_.arr().root, s_.arr().scale, name, sizeof name), "on the lane"));
        }
        out.push_back(capHint2("L1", "R1", KeySurface::pads(s_) ? "bank" : "octave",
                               s_.isHeld(Btn::L1) || s_.isHeld(Btn::R1)));
        if (s_.in.play) out.push_back(capHint("L2", "sustain", keys_.sustain()));
        if (s_.prefs.noteLayout == NoteLayout::Thirds && !KeySurface::pads(s_))
            out.push_back(capHint("R2", "2 4 6 8", s_.isHeld(Btn::R2)));
        out.push_back(capHint("START", s_.transport ? "stop" : "play"));
        out.push_back(capHint("F1", recordHint(s_, punch, select), s_.rec.on));
        out.push_back(select ? capHint("F2", "redo") : capHint("F2", "undo"));
        return;
    }

    bool colourHeld = false;
    for (const Colour& c : colour_) colourHeld = colourHeld || c.down;
    if (colourHeld && !select) {
        out.push_back(dpadHint(kArmLeft | kArmRight, "step", true));
        out.push_back(dpadHint(kArmUp | kArmDown, "step x10", true));
        out.push_back(capHint("SELECT", "reset"));
        return;
    }
    if (select) {
        out.push_back(capHint("F2", "redo"));
        // Select + F1: a take the other way from the record mode.
        if (!s_.rec.on) out.push_back(capHint("F1", recordHint(s_, punch, true)));
        if (rooms_[(int)room_]->selectTaps()) {
            out.push_back(faceHint(15, "tap: solo"));
            out.push_back(faceHint(15, "hold: reset"));
        } else if (rooms_[(int)room_]->selectResets()) {
            out.push_back(faceHint(15, "reset"));
        }
    }
    rooms_[(int)room_]->hints(s_, out);
    if (!select) {
        out.push_back(capHint("START", s_.transport ? "stop" : "play"));
        out.push_back(capHint("F1", recordHint(s_, punch, false), s_.rec.on));
        out.push_back(capHint("F2", "undo"));
        out.push_back(capHint("MENU", "rooms"));
    }
}

}  // namespace nr
