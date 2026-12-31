// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/rooms/system_sheet.h"

#include <cmath>
#include <cstdio>
#include <cstring>

#include "audio/machine.h"
#include "model/compare.h"
#include "model/music.h"
#include "ui/kit/draw.h"

namespace nr {

namespace {

const char* const kSettingsLabel = "settings";

int machineIndex(const std::string& id) {
    for (int i = 0; i < machineCount(); ++i)
        if (id == machineAt(i).id) return i;
    return 0;
}

int percent(float share) { return int(share * 100.f + 0.5f); }

// The clean machine has no character to turn: its row is shown inactive and does not change.
bool characterInactive(const Arrangement& a) {
    const MachineSpec* m = findMachine(a.machine.c_str());
    return !m || std::strcmp(m->id, "nami.clean") == 0;
}

std::string rowValue(const Studio& s, int row) {
    const Arrangement& a = s.arr();
    char buf[64];
    switch (row) {
    case SystemSheet::kControls: return roomName(s.room);   // the room the card will show
    case SystemSheet::kGuide: return "on your phone";
    case SystemSheet::kTempo:
        if (std::fabs(a.bpm - std::floor(a.bpm)) < 0.05) std::snprintf(buf, sizeof buf, "%.0f", a.bpm);
        else std::snprintf(buf, sizeof buf, "%.1f", a.bpm);
        return buf;
    case SystemSheet::kKey: return pitchClassName(a.root, keyPrefersFlats(a.root, a.scale));
    case SystemSheet::kScale: return scaleName(a.scale);
    case SystemSheet::kMachine: {
        const MachineSpec* m = findMachine(a.machine.c_str());
        return m ? m->name : a.machine;
    }
    case SystemSheet::kCharacter:
        std::snprintf(buf, sizeof buf, "%d %%", percent(a.character));
        return buf;
    case SystemSheet::kLayout: return noteLayoutName(s.prefs.noteLayout);
    case SystemSheet::kCountIn: return s.prefs.countIn <= 0 ? "off" : (s.prefs.countIn == 1 ? "1 bar" : "2 bars");
    case SystemSheet::kCountStyle: return s.prefs.countStyle == CountStyle::PreRoll ? "pre-roll" : "click";
    case SystemSheet::kRecQuantize: return gridName(s.prefs.recordQuantize);
    case SystemSheet::kSwing:
        std::snprintf(buf, sizeof buf, "%d %%", percent(s.prefs.recordSwing));
        return buf;
    case SystemSheet::kStrength:
        std::snprintf(buf, sizeof buf, "%d %%", percent(s.prefs.recordStrength));
        return buf;
    case SystemSheet::kRecClick: return s.prefs.recordClick ? "on" : "off";
    case SystemSheet::kRecMode: return s.prefs.recordMode == RecordMode::Overdub ? "overdub" : "replace";
    case SystemSheet::kRecAs: return recordAsName(s.prefs.recordAs);
    case SystemSheet::kTips: return tipsActive(s.prefs, s.sessions) ? "on" : "off";
    case SystemSheet::kUpdates: {
        // The version that runs, or the newer one when it is on offer.
        const upd::UpdateStatus* u = s.host.updateStatus();
        if (!u) return "";
        if (!u->offered.empty() && (u->phase == upd::Phase::Offer || u->phase == upd::Phase::Failed) && !u->goingBack)
            return u->offered + " is out";
        return u->running;
    }
    default: return "";
    }
}

const char* rowName(int row) {
    static const char* const kNames[SystemSheet::kRows] = {
        "controls", "guide",
        "tempo", "key", "scale", "machine", "character",
        "note layout", "count-in", "count-in style", "rec quantize", "quantize swing", "quantize strength", "rec click",
        "record", "record as", "tips",
        "tapes", "samples", "new tape", "save now", "export mix", "export mix + tracks", "updates", "quit"};
    return row >= 0 && row < SystemSheet::kRows ? kNames[row] : "";
}

// A hairline sits above the first row of each group after the first.
bool startsGroup(int row) {
    return row == SystemSheet::kTempo || row == SystemSheet::kLayout || row == SystemSheet::kTapes;
}

// What A does on an action row, for the hint bar.
const char* actionHint(int row) {
    switch (row) {
    case SystemSheet::kControls: return "controls";
    case SystemSheet::kGuide: return "guide";
    case SystemSheet::kTapes: return "tapes";
    case SystemSheet::kSamples: return "samples";
    case SystemSheet::kNewTape: return "new tape";
    case SystemSheet::kSave: return "save";
    case SystemSheet::kExport:
    case SystemSheet::kExportTracks: return "export";
    case SystemSheet::kUpdates: return "updates";
    case SystemSheet::kQuit: return "quit";
    default: return "";
    }
}

}  // namespace

bool SystemSheet::rowShown(const Studio& s, int row) {
    return row != kUpdates || s.host.updateStatus() != nullptr;
}

const char* SystemSheet::rowLabel(int row) { return rowName(row); }

bool SystemSheet::isAction(int row) { return row == kControls || row == kGuide || row >= kTapes; }

bool SystemSheet::cardOpen() const {
    return browser_.isOpen() || samples_.isOpen() || updates_.isOpen() || controls_.isOpen() || guide_.isOpen() ||
           welcome_.isOpen();
}

std::vector<int> SystemSheet::shownRows(const Studio& s) const {
    std::vector<int> rows;
    rows.reserve(kRows);
    for (int r = 0; r < kRows; ++r)
        if (rowShown(s, r)) rows.push_back(r);
    return rows;
}

void SystemSheet::open(Studio& s, const std::string& roomPage) {
    open_ = true;
    changes_ = 0;
    roomPage_ = roomPage;
    browser_.close();
    samples_.close(s);
    updates_.close();
    controls_.close();
    guide_.close();
    welcome_.close();
    select(s, sel_);
}

void SystemSheet::update(Studio& s) {
    if (!open_) return;
    browser_.update(s);
    samples_.update(s);
    updates_.update(s);
}

void SystemSheet::close(Studio& s) {
    if (!open_) return;
    open_ = false;
    browser_.close();
    samples_.close(s);
    updates_.close();
    controls_.close();
    guide_.close();
    welcome_.close();
    if (changes_ <= 1) {
        changes_ = 0;
        return;
    }
    // Fold the steps made while the sheet was open into one.
    const ArrangementPtr final = s.doc.project().arrangement;
    int undone = 0;
    while (undone < changes_ && std::strcmp(s.doc.undoLabel(), kSettingsLabel) == 0 && s.doc.undo()) ++undone;
    if (undone == changes_) {
        if (!equal(s.doc.arrangement(), *final)) s.doc.commit(kSettingsLabel, final);
    } else {
        for (int i = 0; i < undone; ++i) s.doc.redo();   // something else got in between: leave them be
    }
    changes_ = 0;
}

void SystemSheet::commit(Studio& s, ArrangementPtr next) {
    if (s.doc.commit(kSettingsLabel, next)) ++changes_;
}

// Selects a row and scrolls so it shows, with a row of what comes next in sight where there
// is one: the list never looks as if it ended at the selection.
void SystemSheet::select(const Studio& s, int row) {
    const std::vector<int> rows = shownRows(s);
    const int n = int(rows.size());
    row = clamp(row, 0, kRows - 1);
    // A row that is not shown gives way to the next one that is.
    int at = n - 1;
    for (int i = 0; i < n; ++i)
        if (rows[size_t(i)] >= row) {
            at = i;
            break;
        }
    sel_ = rows[size_t(at)];
    const int last = n - kVisibleRows;
    if (at - 1 < top_) top_ = at - 1;
    if (at + 1 > top_ + kVisibleRows - 1) top_ = at + 1 - (kVisibleRows - 1);
    top_ = clamp(top_, 0, last > 0 ? last : 0);
}

bool SystemSheet::selectRow(const Studio& s, const std::string& label) {
    if (!open_ || cardOpen()) return false;
    for (int i = 0; i < kRows; ++i) {
        if (rowShown(s, i) && label == rowName(i)) {
            select(s, i);
            return true;
        }
    }
    return false;
}

void SystemSheet::step(const Studio& s, int dir) {
    const std::vector<int> rows = shownRows(s);
    const int n = int(rows.size());
    int at = 0;
    for (int i = 0; i < n; ++i)
        if (rows[size_t(i)] == sel_) at = i;
    select(s, rows[size_t(((at + dir) % n + n) % n)]);
}

void SystemSheet::change(Studio& s, int row, int dir) {
    const Arrangement& a = s.arr();
    switch (row) {
    case kTempo: {
        const double bpm = clamp(std::floor(a.bpm + 0.5) + double(dir), kMinBpm, kMaxBpm);
        commit(s, setTempo(a, bpm));
        break;
    }
    case kKey: commit(s, setKey(a, ((int)a.root + dir + 12) % 12, a.scale)); break;
    case kScale: {
        const int n = scaleCount();
        commit(s, setKey(a, a.root, ((int)a.scale + dir % n + n) % n));
        break;
    }
    case kMachine: {
        const int n = machineCount();
        const int i = ((machineIndex(a.machine) + dir) % n + n) % n;
        commit(s, setMachine(a, machineAt(i).id));
        break;
    }
    case kCharacter: {
        // In steps of 5 % (the shoulders: 50 %), stopping at the ends.
        if (characterInactive(a)) {
            s.say("clean has no character");
            break;
        }
        const int now = percent(a.character);
        const int next = clamp(now + dir * 5, 0, percent(kMaxCharacter));
        if (next == now) break;
        commit(s, setMachineCharacter(a, float(next) / 100.f));
        break;
    }
    // The player's preferences: not the tape's, so no undo step.
    case kLayout:
        s.prefs.noteLayout = NoteLayout(((int)s.prefs.noteLayout + dir % kNoteLayouts + kNoteLayouts) % kNoteLayouts);
        s.host.prefsChanged();
        break;
    case kCountIn:
        s.prefs.countIn = ((clamp(s.prefs.countIn, 0, 2) + dir) % 3 + 3) % 3;
        s.host.prefsChanged();
        break;
    case kCountStyle:
        s.prefs.countStyle = s.prefs.countStyle == CountStyle::PreRoll ? CountStyle::Click : CountStyle::PreRoll;
        s.host.prefsChanged();
        break;
    case kRecQuantize: {
        int at = 0;
        for (int i = 0; i < kRecordGridChoices; ++i)
            if (kRecordGrids[i] == s.prefs.recordQuantize) at = i;
        s.prefs.recordQuantize = kRecordGrids[((at + dir) % kRecordGridChoices + kRecordGridChoices) % kRecordGridChoices];
        s.host.prefsChanged();
        break;
    }
    // Amounts stop at their ends instead of going round.
    case kSwing: {
        const int now = percent(s.prefs.recordSwing);
        const int next = clamp(now + dir, 0, percent(kMaxRecordSwing));
        if (next == now) break;
        s.prefs.recordSwing = float(next) / 100.f;
        s.host.prefsChanged();
        break;
    }
    case kStrength: {
        const int now = percent(s.prefs.recordStrength);
        const int next = clamp(now + dir, 0, 100);
        if (next == now) break;
        s.prefs.recordStrength = float(next) / 100.f;
        s.host.prefsChanged();
        break;
    }
    case kRecClick:
        s.prefs.recordClick = !s.prefs.recordClick;
        s.host.prefsChanged();
        break;
    case kRecMode:
        // Replace or overdub; a take already running keeps the mode it started with.
        s.prefs.recordMode = s.prefs.recordMode == RecordMode::Overdub ? RecordMode::Replace : RecordMode::Overdub;
        s.host.prefsChanged();
        break;
    case kRecAs:
        // What F1 records. Not changed in the middle of a recording.
        if (s.rec.on) {
            s.say("stop recording first");
            break;
        }
        s.prefs.recordAs = RecordAs(((int)s.prefs.recordAs + dir % kRecordAsChoices + kRecordAsChoices) % kRecordAsChoices);
        s.host.prefsChanged();
        break;
    case kTips:
        // On or off, for good: tips turned back on after the first sessions stay on.
        s.prefs.tips = tipsActive(s.prefs, s.sessions) ? TipsMode::Off : TipsMode::On;
        s.host.prefsChanged();
        break;
    default: break;
    }
}

void SystemSheet::button(Studio& s, Btn b, bool down) {
    if (welcome_.isOpen()) {
        // The welcome, shown again from the guide card: A goes back to that card.
        welcome_.button(b, down);
        return;
    }
    if (controls_.isOpen()) {
        // The controls card: B closes it and the sheet; held buttons only change the drawing.
        if (controls_.button(s, b, down) == ControlsCard::Did::Close) close(s);
        return;
    }
    if (guide_.isOpen()) {
        if (guide_.button(b, down) == GuideCard::Did::Welcome) welcome_.open(s.host.welcomeText());
        return;
    }
    if (updates_.isOpen()) {
        // The updates card has the buttons, releases too (its hold wants them).
        updates_.button(s, b, down);
        return;
    }
    if (samples_.isOpen()) {
        // The sample browser has the buttons, releases too (its keyboard and its hold want them).
        if (samples_.button(s, b, down) == SampleBrowser::Did::Back) samples_.close(s);
        return;
    }
    if (browser_.isOpen()) {
        // The tape browser has the buttons, releases too (its keyboard and its hold want them).
        switch (browser_.button(s, b, down)) {
        case TapeBrowser::Did::Back: browser_.close(); break;
        case TapeBrowser::Did::Left: close(s); break;
        default: break;
        }
        return;
    }
    if (!down) return;
    // The shoulders move in tens: the row's own amount where it has one, the tempo elsewhere.
    const bool ownTens =
        sel_ == kSwing || sel_ == kStrength || (sel_ == kCharacter && !characterInactive(s.arr()));
    const int tens = ownTens ? sel_ : kTempo;
    switch (b) {
    case Btn::Up: step(s, -1); break;
    case Btn::Down: step(s, 1); break;
    case Btn::Left: change(s, sel_, -1); break;
    case Btn::Right: change(s, sel_, 1); break;
    case Btn::L1: change(s, tens, -10); break;
    case Btn::R1: change(s, tens, 10); break;
    case Btn::B: close(s); break;
    case Btn::A:
        if (sel_ == kControls) {
            controls_.open(s, roomPage_);
        } else if (sel_ == kGuide) {
            guide_.open();
        } else if (sel_ == kTapes) {
            browser_.open(s);
        } else if (sel_ == kSamples) {
            samples_.open(s);
        } else if (sel_ == kExport || sel_ == kExportTracks) {
            // In the background, like a save; the status strip shows how far it has got. The sheet
            // stays, so the next B closes it and nothing lands in the room (wave 11).
            s.host.exportTape(sel_ == kExportTracks);
        } else if (sel_ == kNewTape) {
            close(s);
            s.host.newTape();
        } else if (sel_ == kSave) {
            s.host.saveSoon();   // in the background; the status strip says when it is done
        } else if (sel_ == kUpdates) {
            updates_.open(UpdatesCard::Mode::Sheet, s);
        } else if (sel_ == kQuit) {
            close(s);
            s.host.quit();
        }
        break;
    default: break;
    }
}

void SystemSheet::draw(Canvas& c, const Studio& s) const {
    if (welcome_.isOpen()) {
        welcome_.draw(c);
        return;
    }
    if (controls_.isOpen()) {
        controls_.draw(c, s);
        return;
    }
    if (guide_.isOpen()) {
        guide_.draw(c);
        return;
    }
    if (updates_.isOpen()) {
        updates_.draw(c, s);
        return;
    }
    if (samples_.isOpen()) {
        samples_.draw(c, s);
        return;
    }
    if (browser_.isOpen()) {
        browser_.draw(c, s);
        return;
    }
    const Theme& t = theme();
    const Rect scene = layout::kScene;
    c.fillRect(scene.x, scene.y, scene.w, scene.h, t.background.alpha(0.78f));

    // A window of rows on the list: three groups with a hairline between them.
    const std::vector<int> rows = shownRows(s);
    const int count = int(rows.size());
    const int shown = count < kVisibleRows ? count : kVisibleRows;
    const float w = 480.f, rowH = 36.f, head = 52.f;
    const float h = head + rowH * float(shown) + 14.f;
    const float x = scene.cx() - w * 0.5f, y = scene.cy() - h * 0.5f;
    const float nameSize = 20.f, valueSize = 22.f;
    c.fillRoundedRect(x, y, w, h, 14.f, t.panel);
    c.strokeRoundedRect(x + 0.75f, y + 0.75f, w - 1.5f, h - 1.5f, 14.f, t.body, stroke::kHair);
    kit::caps(c, x + 28.f, y + 34.f, "system", 14.f, kit::dim());
    kit::caps(c, x + w - 28.f, y + 34.f, s.host.tapeName(), 14.f, t.neutral, AlignRight | AlignBaseline);

    for (int i = 0; i < shown && top_ + i < count; ++i) {
        const int r = rows[size_t(top_ + i)];
        const float ry = y + head + rowH * float(i);
        const bool sel = r == sel_;
        // The character row on the clean machine: there, but inactive, and with no arrows.
        const bool inactive = r == kCharacter && characterInactive(s.arr());
        const Color ink = inactive ? t.body : (sel ? t.neutral : kit::dim());
        if (startsGroup(r) && i > 0) c.line(x + 28.f, ry, x + w - 34.f, ry, t.body, stroke::kHair, Cap::Butt);
        if (sel) c.fillRoundedRect(x + 12.f, ry + 3.f, w - 34.f, rowH - 6.f, 8.f, kit::raised());
        const float base = ry + rowH * 0.5f + 7.f;
        // The character belongs to the machine above it: its name sits a little in.
        c.text(x + (r == kCharacter ? 46.f : 30.f), base, rowName(r), Font::Regular, nameSize, ink);
        const std::string v = rowValue(s, r);
        if (!v.empty()) {
            c.text(x + w - 62.f, base, v.c_str(), Font::Light, valueSize, ink, AlignRight | AlignBaseline);
            if (sel && !inactive && !isAction(r)) {
                const float vw = c.textWidth(v.c_str(), Font::Light, valueSize);
                const float cy = ry + rowH * 0.5f;
                const float ax = x + w - 62.f - vw - 16.f, bx = x + w - 46.f;
                c.beginPath();
                c.moveTo(ax + 4.f, cy - 5.f);
                c.lineTo(ax - 1.f, cy);
                c.lineTo(ax + 4.f, cy + 5.f);
                c.stroke(kit::dim(), 2.f);
                c.beginPath();
                c.moveTo(bx - 4.f, cy - 5.f);
                c.lineTo(bx + 1.f, cy);
                c.lineTo(bx - 4.f, cy + 5.f);
                c.stroke(kit::dim(), 2.f);
            }
        }
    }

    if (count > shown) {
        // Where the window is on the list: a track with a thumb, and a mark at whichever end
        // has more rows beyond it.
        const float tx = x + w - 14.f, ty = y + head + 6.f, th = rowH * float(shown) - 12.f;
        c.line(tx, ty, tx, ty + th, t.body, 3.f, Cap::Round);
        const float span = th * float(shown) / float(count);
        const float at = ty + (th - span) * float(top_) / float(count - shown);
        c.line(tx, at, tx, at + span, t.neutral, 3.f, Cap::Round);
        const float cx = x + w * 0.5f;
        if (top_ > 0) {
            c.beginPath();
            c.moveTo(cx - 7.f, y + head - 5.f);
            c.lineTo(cx, y + head - 11.f);
            c.lineTo(cx + 7.f, y + head - 5.f);
            c.stroke(kit::dim(), 2.f);
        }
        if (top_ + shown < count) {
            const float by = y + h - 4.f;
            c.beginPath();
            c.moveTo(cx - 7.f, by - 7.f);
            c.lineTo(cx, by - 1.f);
            c.lineTo(cx + 7.f, by - 7.f);
            c.stroke(kit::dim(), 2.f);
        }
    }
}

void SystemSheet::hints(const Studio& s, std::vector<kit::Hint>& out) const {
    if (welcome_.isOpen()) {
        welcome_.hints(out);
        return;
    }
    if (controls_.isOpen()) {
        controls_.hints(s, out);
        return;
    }
    if (guide_.isOpen()) {
        guide_.hints(out);
        return;
    }
    if (updates_.isOpen()) {
        updates_.hints(s, out);
        return;
    }
    if (samples_.isOpen()) {
        samples_.hints(s, out);
        return;
    }
    if (browser_.isOpen()) {
        browser_.hints(s, out);
        return;
    }
    out.push_back(kit::dpadHint(kit::kArmUp | kit::kArmDown, "select"));
    const bool inactive = sel_ == kCharacter && characterInactive(s.arr());
    if (!isAction(sel_) && !inactive) out.push_back(kit::dpadHint(kit::kArmLeft | kit::kArmRight, "change"));
    else if (isAction(sel_)) out.push_back(kit::capHint("A", actionHint(sel_)));
    const char* tens = sel_ == kSwing ? "swing 10"
                       : sel_ == kStrength ? "strength 10"
                       : sel_ == kCharacter ? (inactive ? "tempo 10" : "character 50")
                                            : "tempo 10";
    out.push_back(kit::capHint2("L1", "R1", tens));
    out.push_back(kit::capHint("B", "close"));
}

}  // namespace nr
