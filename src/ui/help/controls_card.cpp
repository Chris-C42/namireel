// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/help/controls_card.h"

#include <algorithm>
#include <cstring>

#include "ui/help/brick_view.h"
#include "ui/help/links.h"
#include "ui/kit/draw.h"
#include "ui/rooms/chord_surface.h"
#include "ui/rooms/key_surface.h"
#include "ui/theme.h"

namespace nr {

namespace {

// The card covers the scene and the parameter band; the status strip and the hint bar stay.
constexpr float kTop = 48.f, kBottom = 688.f;
constexpr float kScale = 3.6f;                 // pixels a millimetre: the body is 312 x 468
constexpr float kBrickCx = 418.f;
constexpr float kStripTop = 66.f;
constexpr float kLeftX = 236.f, kLeftW = 224.f;     // the left column ends here (text right-aligned)
constexpr float kRightX = 606.f, kRightW = 196.f;   // the right column starts here
constexpr float kPanelX = 818.f, kPanelR = 1008.f;  // the QR code and the legend
constexpr float kLabelSize = 18.f;
constexpr float kQrModule = 4.f;

const char* const kMapPages[5] = {"maps/sound.html", "maps/tape.html", "maps/mix.html", "maps/notes.html",
                                  "maps/play.html"};

// maps.json writes keys as [Menu] and stresses with **...**: plain words here.
std::string plain(const char* s) {
    std::string out;
    for (const char* p = s; p && *p; ++p) {
        if (*p == '[' || *p == ']') continue;
        if (p[0] == '*' && p[1] == '*') {
            ++p;
            continue;
        }
        out += *p;
    }
    return out;
}

bool hasEntry(const std::vector<ControlsCard::Label>& v, const char* control) {
    for (const ControlsCard::Label& l : v)
        if (l.control == control) return true;
    return false;
}

const guide::Entry* entryFor(const guide::Layer* layer, const char* control) {
    if (!layer) return nullptr;
    for (int i = 0; i < layer->entryCount; ++i)
        if (std::strcmp(layer->entries[i].control, control) == 0) return &layer->entries[i];
    return nullptr;
}

// Words laid into lines no wider than `width`, at most `maxLines` (the last one ends in "...").
std::vector<std::string> wrap(Canvas& c, const std::string& text, Font f, float size, float width, int maxLines) {
    std::vector<std::string> lines;
    std::string line;
    size_t i = 0;
    while (i < text.size()) {
        size_t j = text.find(' ', i);
        if (j == std::string::npos) j = text.size();
        const std::string word = text.substr(i, j - i);
        i = j + 1;
        if (word.empty()) continue;
        const std::string tryLine = line.empty() ? word : line + " " + word;
        if (!line.empty() && c.textWidth(tryLine.c_str(), f, size) > width) {
            if (int(lines.size()) + 1 == maxLines) {
                lines.push_back(line + "...");
                return lines;
            }
            lines.push_back(line);
            line = word;
        } else {
            line = tryLine;
        }
    }
    if (!line.empty()) lines.push_back(line);
    return lines;
}

}  // namespace

void ControlsCard::open(const Studio& s, const std::string& roomPage) {
    open_ = true;
    drawn_.valid = false;
    room_ = s.room;
    roomPage_ = roomPage;
    if (codes_.empty()) {
        // Made once, here rather than while drawing: a few milliseconds the first time.
        codes_.resize(5);
        for (int i = 0; i < 5; ++i) encodeQr(links::guide(kMapPages[i]), &codes_[size_t(i)]);
    }
}

ControlsCard::Did ControlsCard::button(Studio& s, Btn b, bool down) {
    (void)s;
    if (!open_) return Did::Nothing;
    if (down && b == Btn::B) {
        close();
        return Did::Close;
    }
    // Everything else only changes what is drawn while it is held (view()).
    return Did::Nothing;
}

// The room's EDIT layer: SOUND's PATCH page and NOTES with its moves showing or on a toy have their own.
const char* ControlsCard::editLayer() const {
    if (room_ == RoomId::Sound && roomPage_ == "patch") return "patch";
    if (room_ == RoomId::Notes && roomPage_ == "moves") return "moves";
    if (room_ == RoomId::Notes && roomPage_ == "toy") return "toy";
    if (room_ == RoomId::Tape && roomPage_ == "chords") return "lane";
    return "edit";
}

ControlsCard::View ControlsCard::view(const Studio& s) const {
    View v;
    v.room = room_;
    v.play = s.in.play;
    v.page = links::mapPage(room_, v.play);
    const char* roomMap = roomName(room_);
    const guide::Map* always = guide::findMap("always");
    const bool chords = v.play && room_ != RoomId::Notes && ChordSurface::on(s);
    const bool pads = KeySurface::pads(s);

    // The base layer.
    const guide::Map* baseMap = nullptr;
    const guide::Layer* base = nullptr;
    if (!v.play) {
        baseMap = guide::findMap(roomMap);
        base = guide::findLayer(baseMap, editLayer());
    } else if (room_ == RoomId::Notes) {
        baseMap = guide::findMap("notes");
        base = guide::findLayer(baseMap, "play");
    } else {
        baseMap = guide::findMap("play");
        base = guide::findLayer(baseMap, pads ? "pads" : (chords ? "chords" : "keys"));
    }
    // The clock-face chord editor is the same over every room and in either mode.
    const bool clock = roomPage_ == "clock";
    if (clock) {
        baseMap = guide::findMap("tape");
        base = guide::findLayer(baseMap, "clock");
    }
    v.map = baseMap;
    v.layer = base;
    v.base = base;
    v.always = guide::findLayer(always, "base");

    if (s.isHeld(Btn::Menu)) {
        v.held = "menu";
        v.map = always;
        v.layer = guide::findLayer(always, "menu");
    } else if (clock) {
        // Holding a button changes nothing the drawing does not say.
    } else if (s.isHeld(Btn::Select)) {
        v.held = "select";
        const guide::Layer* l = nullptr;
        if (v.play) {
            // The list on the chords; on the keys and pads, and in NOTES too, the quick slots.
            v.map = guide::findMap("play");
            l = guide::findLayer(v.map, chords ? "chords-select" : (pads ? "pads-select" : "keys-select"));
        } else {
            const char* layer = "select";
            if (room_ == RoomId::Sound && roomPage_ == "patch") layer = "patch-select";
            if (room_ == RoomId::Notes && roomPage_ == "moves") layer = "moves-select";
            else if (room_ == RoomId::Notes && roomPage_ == "toy") layer = "toy-select";
            else if (s.isHeld(Btn::R2) && guide::findLayer(baseMap, "clip")) layer = "clip";   // the clip's settings
            l = guide::findLayer(baseMap, layer);
        }
        if (!l) {
            v.map = always;
            l = guide::findLayer(always, "select");
        }
        v.layer = l;
    } else if (s.isHeld(Btn::R2)) {
        v.held = "r2";
        const guide::Layer* l = nullptr;
        if (!v.play) {
            l = guide::findLayer(baseMap, room_ == RoomId::Notes && roomPage_ == "toy" ? "toy-r2" : "r2");
        } else if (!chords && s.prefs.noteLayout != NoteLayout::Thirds) {
            // In PLAY, R2 held borrows EDIT: the room's EDIT layer is what the buttons do.
            v.map = guide::findMap(roomMap);
            l = guide::findLayer(v.map, editLayer());
        }
        if (l) {
            v.layer = l;
        } else {
            v.fallback = true;
            v.map = baseMap;
            v.layer = base;
        }
    }
    if (v.held[0] && !v.fallback) v.always = nullptr;
    // A base view keeps the always-there essentials; so does R2's borrowed EDIT, which is a base too.
    if (v.held[0] && !v.fallback && std::strcmp(v.held, "r2") == 0 && v.play) v.always = guide::findLayer(always, "base");
    return v;
}

std::vector<ControlsCard::Label> ControlsCard::labels(const View& v) {
    std::vector<Label> out;
    if (!v.layer) return out;
    // A base (and R2's borrowed EDIT) shows the essentials; a held layer, everything it has.
    const bool base = !v.held[0] || v.fallback || (std::strcmp(v.held, "r2") == 0 && v.play);
    for (int i = 0; i < v.layer->entryCount; ++i) {
        const guide::Entry& e = v.layer->entries[i];
        if (base && !e.essential) continue;
        if (hasEntry(out, e.control)) continue;
        Label l;
        l.control = e.control;
        l.text = plain(e.label);
        l.essential = e.essential;
        out.push_back(l);
    }
    if (v.always) {
        for (int i = 0; i < v.always->entryCount; ++i) {
            const guide::Entry& e = v.always->entries[i];
            if (!e.essential || hasEntry(out, e.control)) continue;
            Label l;
            l.control = e.control;
            l.text = plain(e.label);
            l.essential = true;
            out.push_back(l);
        }
    }
    if (v.held[0] && !hasEntry(out, v.held)) {
        // The held button's own entry: what it does with nothing held in this room (R2: "row 2"),
        // or, where it is borrowing EDIT from PLAY, the always-there one ("PLAY: borrow EDIT").
        const guide::Layer* always = guide::findLayer(guide::findMap("always"), "base");
        const bool borrowed = std::strcmp(v.held, "r2") == 0 && v.play && !v.fallback;
        const guide::Entry* e = borrowed ? entryFor(always, v.held) : entryFor(v.base, v.held);
        if (!e) e = entryFor(borrowed ? v.base : always, v.held);
        if (e) {
            Label l;
            l.control = v.held;
            l.text = plain(e->label);
            l.essential = true;
            out.push_back(l);
        }
    }
    return out;
}

const QrMatrix* ControlsCard::code(const View& v) const {
    const std::string url = links::guide(v.page);
    for (const QrMatrix& m : codes_)
        if (m.ok() && m.text == url) return &m;
    return nullptr;
}

void ControlsCard::prepare(Canvas& c, const View& v) const {
    Drawn& d = drawn_;
    d.valid = true;
    d.layer = v.layer;
    d.held = v.held;
    d.play = v.play;
    d.fallback = v.fallback;
    d.room = v.room;
    d.labels.clear();
    d.st = BrickState();
    const std::vector<Label> ls = labels(v);

    // What the drawing shows: the labelled controls brighter, the held one filled.
    BrickState& st = d.st;
    st.sliderPlay = v.play;
    if (v.held[0]) st.held.push_back(v.held);
    // A stick gathers its lines: left / right, up / down, the whole stick, and its click.
    const char* const sticks[2] = {"ls", "rs"};
    for (int si = 0; si < 2; ++si) {
        const char* id = sticks[si];
        BrickLabel stick;
        stick.control = id;
        stick.bright = false;
        const std::string ax = std::string(id) + "-x", ay = std::string(id) + "-y";
        const char* press = si == 0 ? "l3" : "r3";
        for (const Label& l : ls) {
            LabelLine line;
            if (l.control == ax) {
                line.axis = 1;
                line.hue = si == 0 ? 0 : 2;   // blue, white (brick.json's axes)
                st.axes |= si == 0 ? 1 : 4;
            } else if (l.control == ay) {
                line.axis = 2;
                line.hue = si == 0 ? 1 : 3;   // green, orange
                st.axes |= si == 0 ? 2 : 8;
            } else if (l.control == id) {
            } else if (l.control == press) {
                line.text = "press: ";
                st.labelled.push_back(press);
            } else {
                continue;
            }
            line.text += l.text;
            stick.lines.push_back(line);
            stick.bright = stick.bright || l.essential;
        }
        if (!stick.lines.empty()) {
            // Left / right first, then up / down, then the rest.
            std::stable_sort(stick.lines.begin(), stick.lines.end(), [](const LabelLine& a, const LabelLine& b) {
                const int ka = a.axis == 0 ? 3 : a.axis, kb = b.axis == 0 ? 3 : b.axis;
                return ka < kb;
            });
            st.labelled.push_back(id);
            d.labels.push_back(stick);
        }
    }
    for (const Label& l : ls) {
        const std::string& id = l.control;
        if (id == "ls" || id == "rs" || id == "l3" || id == "r3" || id.find("-x") != std::string::npos ||
            id.find("-y") != std::string::npos)
            continue;
        BrickLabel b;
        b.control = id;
        b.bright = l.essential;
        LabelLine line;
        line.text = l.text;
        b.lines.push_back(line);
        d.labels.push_back(b);
        st.labelled.push_back(id);
    }
    const BrickFrame f = brickFrame(kBrickCx, kStripTop, kScale);
    d.places = placeBrickLabels(f, d.labels, kLeftX, kRightX, kStripTop, kBottom - 30.f, kLabelSize);

    // The drawn screen's words: the room, the slider, what is held, and the layer's note.
    d.title = std::strcmp(v.held, "menu") == 0 ? std::string("ROOMS") : kit::upper(roomName(v.room));
    d.mode = v.play ? "play" : "edit";
    if (v.play && v.room == RoomId::Notes) d.mode = "play: step entry";
    else if (v.play && v.map && std::strcmp(v.map->id, "play") == 0 && v.layer) d.mode = std::string("play: ") + v.layer->tab;
    if (std::strcmp(v.held, "menu") == 0) d.mode = "and tracks";
    d.mode = plain(d.mode.c_str());
    d.heldText.clear();
    if (v.held[0]) {
        d.heldText = std::string(std::strcmp(v.held, "r2") == 0 ? "R2" : (std::strcmp(v.held, "menu") == 0 ? "menu" : "select")) +
                     " held";
        if (std::strcmp(v.held, "r2") == 0 && v.play && !v.fallback) d.heldText += ": edit borrowed";
    }
    d.note.clear();
    const char* note = v.layer ? v.layer->note : "";
    if (note && note[0] && !v.fallback) {
        float sx, sy, sw, sh;
        screenRect(f, &sx, &sy, &sw, &sh);
        d.note = wrap(c, plain(note), Font::Regular, 15.f, sw - 28.f, v.held[0] ? 3 : 4);
    }
    d.qr = code(v);
    d.pageText = std::string("/") + v.page;
    d.address = links::readable(links::guide(""));
}

void ControlsCard::draw(Canvas& c, const Studio& s) const {
    if (!open_) return;
    const Theme& t = theme();
    c.fillRect(0.f, kTop, kCanvasW, kBottom - kTop, t.background);

    const View v = view(s);
    Drawn& d = drawn_;
    if (!d.valid || d.layer != v.layer || std::strcmp(d.held, v.held) != 0 || d.play != v.play || d.fallback != v.fallback ||
        d.room != v.room)
        prepare(c, v);

    const BrickFrame f = brickFrame(kBrickCx, kStripTop, kScale);
    drawBrick(c, f, d.st);
    drawBrickLabels(c, f, d.labels, d.places, kLeftX, kRightX, kLabelSize, kLeftW);
    (void)kRightW;

    float sx, sy, sw, sh;
    screenRect(f, &sx, &sy, &sw, &sh);
    const float mid = sx + sw * 0.5f;
    c.text(mid, sy + 62.f, d.title.c_str(), Font::Light, 44.f, t.neutral, AlignCenter | AlignBaseline, 7.f);
    kit::caps(c, mid, sy + 90.f, d.mode, 14.f, kit::dim(), AlignCenter | AlignBaseline);
    if (!d.heldText.empty()) {
        const float w = kit::capsWidth(c, d.heldText, 14.f) + 24.f;
        c.fillRoundedRect(mid - w * 0.5f, sy + 104.f, w, 26.f, 13.f, t.neutral);
        kit::caps(c, mid, sy + 122.f, d.heldText, 14.f, t.background, AlignCenter | AlignBaseline);
    }
    float ny = sy + (d.heldText.empty() ? 128.f : 154.f);
    for (const std::string& line : d.note) {
        c.text(mid, ny, line.c_str(), Font::Regular, 15.f, kit::dim(), AlignCenter | AlignBaseline);
        ny += 19.f;
    }

    // The panel: this room's map on the phone, and how to see more.
    float py = kStripTop;
    if (d.qr) {
        const float side = qrSide(*d.qr, kQrModule);
        const float qx = kPanelR - side;
        drawQr(c, *d.qr, qx, py, kQrModule);
        const float cx = qx + side * 0.5f;
        kit::caps(c, cx, py + side + 22.f, "this map in the guide", 11.f, kit::dim(), AlignCenter | AlignBaseline);
        kit::fitText(c, cx, py + side + 42.f, d.address, Font::Regular, 14.f, side + 30.f, kit::dim(), AlignCenter | AlignBaseline);
        kit::fitText(c, cx, py + side + 60.f, d.pageText, Font::Regular, 14.f, side + 30.f, kit::dim(),
                     AlignCenter | AlignBaseline);
        py += side + 92.f;
    }
    const float lx = kPanelX + 8.f;
    kit::caps(c, lx, py + 24.f, "hold for more", 12.f, kit::dim());
    const char* keys[3] = {"SELECT", "R2", "MENU"};
    const Btn btns[3] = {Btn::Select, Btn::R2, Btn::Menu};
    const char* what[3] = {"its layer", "its layer", "rooms"};
    for (int i = 0; i < 3; ++i) {
        const float ky = py + 56.f + 36.f * float(i);
        const bool lit = s.isHeld(btns[i]);
        const float w = kit::keyCap(c, lx, ky, keys[i], lit);
        c.text(lx + w + 12.f, ky + 6.f, what[i], Font::Regular, 16.f, lit ? t.neutral : kit::dim());
    }
}

void ControlsCard::hints(const Studio& s, std::vector<kit::Hint>& out) const {
    if (!open_) return;
    out.push_back(kit::capHint("B", "close"));
    out.push_back(kit::capHint2("SELECT", "R2", "hold: layer", s.isHeld(Btn::Select) || s.isHeld(Btn::R2)));
    out.push_back(kit::capHint("MENU", "hold: rooms", s.isHeld(Btn::Menu)));
}

}  // namespace nr
