// SPDX-License-Identifier: GPL-3.0-or-later
// What a frame costs to draw, room by room: canvas calls, the GL draw calls they come to (as
// the platform's canvas sends them, and as NanoVG would by itself), the area covered by fills
// (in screens of 1024 x 768), and heap allocations. It prints a table for NOTES.md and keeps
// the numbers from creeping back up: before wave 2 the TAPE room came to about 1050 draw
// calls and every room painted the whole screen twice over.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "doctest.h"

#include "core/slots.h"
#include "engines/cove.h"
#include "fake_drum.h"
#include "harness.h"
#include "model/pattern.h"
#include "ui/rooms/notes_room.h"

using namespace nr;
using namespace nrtest;

namespace {

const int64_t kBar = 4 * kPPQ;
const int64_t kBarFrames = kBar * 30;   // at 100 BPM
const double kScreen = double(kCanvasW) * double(kCanvasH);

Clip busyClip(int64_t start, int bars, int notesPerBar, int basePitch) {
    Clip c;
    c.start = start;
    c.length = int64_t(bars) * kBar;
    for (int i = 0; i < bars * notesPerBar; ++i) {
        Note n;
        n.start = int32_t(int64_t(i) * kBar / notesPerBar);
        n.length = int32_t(kBar / notesPerBar - 40);
        n.pitch = uint8_t(basePitch + (i * 5) % 12);
        n.velocity = uint8_t(70 + (i * 13) % 50);
        c.notes.push_back(n);
    }
    return c;
}

TakeId toneTake(Document& doc, int64_t frames) {
    std::vector<int16_t> pcm(size_t(frames) * 2);
    for (int64_t i = 0; i < frames; ++i) {
        const double env = 0.5 + 0.5 * std::sin(double(i) * 0.00011);
        const int16_t v = int16_t(9000.0 * env * std::sin(double(i) * 0.031));
        pcm[size_t(i) * 2] = pcm[size_t(i) * 2 + 1] = v;
    }
    return doc.takes().add(std::move(pcm));
}

// A tape with something on most tracks: clips, long and short regions, and a loop.
void fillTape(Driver& d) {
    Document& doc = d.doc();
    for (int t = 0; t < 4; ++t)
        REQUIRE(doc.commit("clip", insertClip(doc.arrangement(), t, busyClip(0, 2, 8, 48 + t * 5), doc)));
    REQUIRE(doc.commit("clip", insertClip(doc.arrangement(), 1, busyClip(2 * kBar, 8, 8, 55), doc)));
    REQUIRE(doc.commit("clip", insertClip(doc.arrangement(), 4, busyClip(kBar, 4, 16, 60), doc)));
    const TakeId shortTake = toneTake(doc, 2 * kBarFrames), longTake = toneTake(doc, 8 * kBarFrames);
    Region r;
    r.take = shortTake;
    r.start = 0;
    r.length = 2 * kBarFrames;
    REQUIRE(doc.commit("region", insertRegion(doc.arrangement(), 5, r, doc)));
    r.take = longTake;
    r.start = kBarFrames;
    r.length = 8 * kBarFrames;
    REQUIRE(doc.commit("region", insertRegion(doc.arrangement(), 6, r, doc)));
    REQUIRE(doc.commit("loop", setLoop(doc.arrangement(), true, 0, 2 * kBar)));
    // The echo at its busiest.
    doc.setParam(0, kSlotFx1, Cove::kFeedback, 0.9f);
    doc.setParam(0, kSlotFx1, Cove::kAge, 0.8f);
    d.frames(3);
}

struct Cost {
    std::string name;
    StatCanvas::Totals c;   // sums over `frames` frames
    long drawAllocs = 0, updateAllocs = 0;
    int frames = 0;
    double per(double v) const { return frames > 0 ? v / double(frames) : 0.0; }
};

Cost measure(Driver& d, const char* name, int frames = 20) {
    Cost cost;
    cost.name = name;
    d.frames(30);   // let the picture and the caches settle
    StatCanvas stat;
    d.target = &stat;
    for (int i = 0; i < frames; ++i) {
        d.frame();
        cost.drawAllocs += d.drawAllocs;
        cost.updateAllocs += d.updateAllocs;
    }
    d.target = &d.canvas;
    cost.c = stat.total;
    cost.frames = frames;
    return cost;
}

void print(const Cost& k) {
    std::printf("[drawcost] %-22s fills %3.0f  strokes %3.0f  texts %3.0f  measures %3.0f  points %5.0f  "
                "draw calls %4.0f (plain NanoVG %4.0f)  area: opaque %.2f clear %.2f strokes %.2f screens  "
                "allocs: draw %3.0f update %3.0f\n",
                k.name.c_str(), k.per(double(k.c.fills)), k.per(double(k.c.strokes)), k.per(double(k.c.texts)),
                k.per(double(k.c.measures)), k.per(double(k.c.points)), k.per(double(k.c.leanCalls + k.c.texts)),
                k.per(double(k.c.drawCalls())),
                k.per(k.c.opaqueArea) / kScreen, k.per(k.c.clearArea) / kScreen, k.per(k.c.strokeArea) / kScreen,
                k.per(double(k.drawAllocs)), k.per(double(k.updateAllocs)));
    std::fflush(stdout);
}

}  // namespace

TEST_CASE("draw cost: what each room asks of the canvas per frame") {
    TempDir dir;
    Driver d(dir.path);
    addFakes(d);
    fillTape(d);
    Desk& desk = d.core().desk();
    std::vector<Cost> costs;

    // SOUND, the tape stopped and nothing sounding.
    costs.push_back(measure(d, "sound engine, quiet"));

    // Everything else with the tape running round its two-bar loop, so the scenes move.
    d.tap(Btn::Start);
    costs.push_back(measure(d, "sound engine"));
    desk.current().page = 1;
    costs.push_back(measure(d, "sound amp"));
    desk.current().page = 2;
    costs.push_back(measure(d, "sound fx 1 (echo)"));
    desk.current().page = 3;
    costs.push_back(measure(d, "sound fx 2 (empty)"));
    desk.current().page = 0;
    d.slider(true);
    costs.push_back(measure(d, "sound engine, PLAY"));
    d.slider(false);

    desk.setRoom(RoomId::Tape);
    costs.push_back(measure(d, "tape"));
    desk.setRoom(RoomId::Mix);
    costs.push_back(measure(d, "mix"));
    d.doc().setFocusTrack(1);
    desk.setRoom(RoomId::Notes);
    costs.push_back(measure(d, "notes"));
    // The piano roll at its busiest: sixteen notes to the bar, some of them selected.
    d.doc().setFocusTrack(4);
    d.frames(2);
    d.studio().locate(kBar * 30);
    d.chord(Btn::Select, Btn::X);
    costs.push_back(measure(d, "notes, sixteenths"));
    d.tap(Btn::Select);
    d.slider(true);
    costs.push_back(measure(d, "notes, PLAY"));
    d.slider(false);
    // The drum grid: track 8 gets a drum module and a bar of hits on every pad.
    {
        const ModuleInfo* info = d.core().registry().find("test.drum");
        REQUIRE(info);
        ModuleState m;
        m.id = info->id;
        defaultParams(*info, m.params.data());
        d.doc().setModule(7, kSlotInstrument, m);
        Clip c;
        c.start = 0;
        c.length = 2 * kBar;
        for (int i = 0; i < 64; ++i) {
            Note n;
            n.start = int32_t(i * (kPPQ / 4) * ((i % 3) + 1) % (2 * kBar));
            n.length = kPPQ / 4;
            n.pitch = uint8_t(36 + (i * 7) % 16);
            n.velocity = uint8_t(60 + (i * 11) % 60);
            c.notes.push_back(n);
        }
        REQUIRE(d.doc().commit("hits", insertClip(d.doc().arrangement(), 7, c, d.doc())));
        d.doc().setFocusTrack(7);
        d.frames(2);
        costs.push_back(measure(d, "notes, drum grid"));
        d.slider(true);
        costs.push_back(measure(d, "notes, drum steps"));
        d.slider(false);

        // A pattern at its busiest: thirty-two steps with hits on many pads and locks on most
        // steps, played four times.
        Clip p;
        p.start = 4 * kBar;
        p.length = 8 * kBar;
        p.loopLength = int32_t(2 * kBar);
        p.steps = 32;
        for (int i = 0; i < 32; ++i) {
            for (int k = 0; k < 3; ++k) {
                Note n;
                n.start = int32_t(i * (kPPQ / 4));
                n.length = kPPQ / 4 * (1 + (i + k) % 3);
                n.pitch = uint8_t(36 + (i * 5 + k * 3) % 16);
                n.velocity = uint8_t(50 + (i * 7) % 70);
                p.notes.push_back(n);
            }
        }
        std::stable_sort(p.notes.begin(), p.notes.end(), [](const Note& x, const Note& y) { return x.start < y.start; });
        for (int i = 0; i < 32; ++i)
            for (int k = 0; k < 2; ++k)
                if ((i + k) % 3 != 0) p = withLock(p, i, kSlotInstrument, k, 0.2f + 0.02f * float(i));
        REQUIRE(d.doc().commit("pattern", insertClip(d.doc().arrangement(), 7, p, d.doc())));
        NotesRoom& notes = static_cast<NotesRoom&>(desk.roomAt(RoomId::Notes));
        notes.setCursor(d.studio(), 4 * kBar + 5 * (kPPQ / 4), 40);
        d.frames(2);
        REQUIRE(notes.pattern(d.studio()));
        costs.push_back(measure(d, "notes, pattern"));
        // The same with a chance on every other step and ratchets on every third (wave 7).
        {
            const ClipHit hit = notes.pattern(d.studio());
            Clip q = *hit.clip;
            for (int i = 0; i < 32; i += 2) q = withStepChance(q, i, 30 + i);
            for (int i = 0; i < 32; i += 3) q = withStepRatchet(q, i, 2 + i % 3);
            REQUIRE(d.doc().commit("chance", replaceClip(d.doc().arrangement(), hit.clip->id, q, d.doc())));
            d.frames(2);
        }
        costs.push_back(measure(d, "notes, pattern + chance"));
        d.tap(Btn::L3);
        REQUIRE(notes.lockMode());
        REQUIRE(notes.stepPage());
        costs.push_back(measure(d, "notes, lock mode, step"));
        d.tap(Btn::R1);
        costs.push_back(measure(d, "notes, lock mode"));
        d.tap(Btn::L1);
        d.tap(Btn::L3);
        desk.setRoom(RoomId::Tape);
        d.studio().locate(5 * kBarFrames);
        costs.push_back(measure(d, "tape, with a pattern"));
        desk.setRoom(RoomId::Notes);
        d.doc().setFocusTrack(1);
        d.frames(2);
    }

    desk.setRoom(RoomId::Tape);
    d.tap(Btn::Menu);
    REQUIRE(desk.sheetOpen());
    costs.push_back(measure(d, "tape + system sheet"));
    d.tap(Btn::Menu);
    d.down(Btn::Menu);
    d.frames(20);   // the compass is drawn once Menu is held past a tap
    REQUIRE(desk.compassShowing());
    costs.push_back(measure(d, "tape + compass"));
    d.up(Btn::Menu);
    d.frame();

    // The help cards (wave 9): the controls card, a layer held on it, the guide card, and the
    // welcome. (A tip in the status strip is measured in test_help.cpp, where tips are on.)
    d.tap(Btn::Menu);
    REQUIRE(d.app().selectSheetRow("controls"));
    d.tap(Btn::A);
    REQUIRE(desk.sheet().controls().isOpen());
    costs.push_back(measure(d, "controls card, tape"));
    d.down(Btn::Select);
    costs.push_back(measure(d, "controls card, select held"));
    d.up(Btn::Select);
    d.tap(Btn::B);
    d.tap(Btn::Menu);
    REQUIRE(d.app().selectSheetRow("guide"));
    d.tap(Btn::A);
    REQUIRE(desk.sheet().guide().isOpen());
    costs.push_back(measure(d, "guide card"));
    d.tap(Btn::B);
    d.tap(Btn::Menu);
    d.app().showWelcome("Sandy\nA little studio for the long winter evenings.");
    costs.push_back(measure(d, "the welcome"));
    d.tap(Btn::A);
    REQUIRE_FALSE(d.core().welcome().isOpen());

    for (const Cost& k : costs) print(k);

    // Every frame draws something, and none of the costs has crept back.
    for (const Cost& k : costs) {
        CAPTURE(k.name);
        CHECK(k.c.fills > 0);
        CHECK(k.per(double(k.c.leanCalls + k.c.texts)) < 400.0);        // GL draw calls a frame
        CHECK(k.per(k.c.opaqueArea) / kScreen < 1.5);                   // screens of opaque fill
        CHECK(k.per(double(k.drawAllocs)) < 12.0);                      // heap allocations in draw
        CHECK(k.per(double(k.updateAllocs)) < 12.0);                    // ... and in update, at rest
    }
}
