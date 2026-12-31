// SPDX-License-Identifier: GPL-3.0-or-later
// Saving and loading projects: the round trip, tolerant loading, damaged files, takes on disk.
#include <algorithm>
#include <cstdio>
#include <limits>
#include <string>
#include <vector>

#include "doctest.h"

#include "nlohmann/json.hpp"

#include "helpers.h"
#include "model/compare.h"
#include "model/document.h"
#include "model/chord_follow.h"
#include "model/edit.h"
#include "model/fs.h"
#include "model/music.h"
#include "model/project_io.h"
#include "model/take_files.h"

using namespace nr;
using namespace nrtest;
using json = nlohmann::json;

namespace {

std::vector<int16_t> ramp(int frames, int step) {
    std::vector<int16_t> pcm(size_t(frames) * 2);
    for (int i = 0; i < frames; ++i) {
        pcm[size_t(i) * 2] = int16_t((i * step) % 20000 - 10000);
        pcm[size_t(i) * 2 + 1] = int16_t(10000 - (i * step) % 20000);
    }
    return pcm;
}

ModuleState module(const char* id, float seed, bool on = true) {
    ModuleState m;
    m.id = id;
    m.on = on;
    // Values that do not have short binary forms: thirds, sevenths, 0.1 steps.
    for (size_t i = 0; i < m.params.size(); ++i) {
        float v = seed + float(i) * 0.1f / 3.f;
        while (v > 1.f) v -= 1.f;
        m.params[i] = v;
    }
    return m;
}

// Puts something in every field the file format has to carry.
void fill(Document& doc) {
    doc.setName("Tide \"demo\" \\ caf\xC3\xA9 \xE6\xB3\xA2");   // quotes, a backslash, accents, kanji
    const TakeId long_ = doc.takes().add(ramp(3000, 7));
    const TakeId short_ = doc.takes().add(ramp(500, 13));

    ArrangementPtr a = doc.project().arrangement;
    a = setTempo(*a, 97.5);
    a = setTimeSignature(*a, 7, 8);
    a = setKey(*a, 9, kScaleHarmonicMinor);
    a = setSwing(*a, 0.37f);
    a = setMachine(*a, "nami.cassette");

    Clip lead = makeClip(doc.newId(), 960, 3840);
    lead.loopLength = 1920;
    lead.follow = FollowMode::Close;
    Note fancy = makeNote(480, 240, 72, 90);
    fancy.chance = 60;
    fancy.ratchet = 3;
    fancy.micro = -17;
    fancy.glide = true;
    lead.notes = {makeNote(0, 240, 60, 100), makeNote(0, 120, 64, 1), makeNote(240, 240, 67, 127), fancy,
                  makeNote(3839, 1, 0, 64)};
    AutoLane cutoff;
    cutoff.slot = 0;
    cutoff.param = 5;
    cutoff.points = {{0, 0.1f}, {960, 1.f / 3.f}, {960, 0.9f}, {3840, 0.f}};
    AutoLane send;
    send.slot = 2;
    send.param = 31;
    send.points = {{100, 1.f}};
    lead.lanes = {cutoff, send};
    a = insertClip(*a, 0, lead, doc);

    Clip drums = makeClip(doc.newId(), 0, 1920);
    drums.drum = true;
    drums.notes = {makeNote(0, 60, 36), makeNote(480, 60, 38), makeNote(960, 60, 36), makeNote(1440, 60, 38)};
    a = insertClip(*a, 3, drums, doc);
    a = insertClip(*a, 3, makeClip(doc.newId(), 1920, 960), doc);   // an empty clip

    Region first = makeRegion(doc.newId(), long_, 48000, 2000, 500);
    first.gain = 0.7f;
    a = insertRegion(*a, 0, first, doc);
    Region backwards = makeRegion(doc.newId(), short_, 100, 400, 50);
    backwards.reversed = true;
    backwards.gain = 1.25f;
    a = insertRegion(*a, 7, backwards, doc);
    a = insertRegion(*a, 7, makeRegion(doc.newId(), long_, 500, 3000), doc);

    ChordEvent c1;
    c1.start = 0;
    c1.length = 3360;
    c1.chord.degree = 0;
    ChordEvent c2;
    c2.start = 3360;
    c2.length = 3360;
    c2.chord.degree = 4;
    c2.chord.quality = uint8_t(ChordQuality::Sus4);
    c2.chord.extensions = kExt7 | kExt9;
    c2.chord.voicing = -2;
    c2.chord.octave = 1;
    c2.chord.nudge[0] = -3;
    c2.chord.nudge[3] = 12;
    a = insertChordEvent(*a, c1);
    a = insertChordEvent(*a, c2);
    Chord kept;
    kept.degree = 5;
    kept.extensions = kExtMaj7;
    kept.nudge[1] = 1;
    a = setProgression(*a, {c1.chord, c2.chord, kept});
    a = setLoop(*a, true, 960, 7680);
    REQUIRE(doc.commit("fill", a));

    Sound lead_;
    lead_.name = "glass bell";
    lead_.instrument = module("nami.tide", 0.05f);
    lead_.fx[0] = module("nami.echo", 0.21f);
    lead_.fx[1] = module("", 0.f, false);
    lead_.mod = module("nami.lfo", 0.77f);
    lead_.octave = -2;
    lead_.surface = PlaySurface::Chords;
    doc.setSound(0, lead_, "load");
    Sound kit;
    kit.name = "kit";
    kit.instrument = module("nami.pads", 0.5f);
    kit.surface = PlaySurface::Pads;
    doc.setSound(3, kit, "load");
    doc.setParam(5, kSlotFx2, 17, 0.123456789f);

    Strip strip;
    strip.level = 0.61f;
    strip.pan = 0.2f;
    strip.send[0] = 0.33f;
    strip.send[1] = 1.f;
    strip.mute = true;
    doc.setStrip(0, strip);
    Strip solo;
    solo.solo = true;
    doc.setStrip(6, solo);

    Master master;
    master.fx = module("nami.room", 0.4f);
    master.sendFx[0] = module("nami.echo", 0.9f);
    master.sendFx[1] = module("nami.chorus", 0.3f, false);
    master.eq[0] = 0.45f;
    master.eq[1] = 0.55f;
    master.eq[2] = 0.65f;
    master.eq[3] = 0.75f;
    master.drive = 0.15f;
    master.comp[1] = 0.35f;
    master.level = 0.7f;
    doc.setMaster(master);

    doc.setFocusTrack(5);
    doc.setTapeRate(-0.5f);
    doc.setMetronome(0.25f);
}

void writeText(const std::string& path, const std::string& text) {
    std::FILE* f = std::fopen(path.c_str(), "wb");
    REQUIRE(f != nullptr);
    std::fwrite(text.data(), 1, text.size(), f);
    std::fclose(f);
}

std::string readText(const std::string& path) {
    std::string text;
    REQUIRE(fs::readFile(path, &text));
    return text;
}

Project parsed(const std::string& text) {
    Project p;
    std::string error;
    const bool ok = projectFromJson(text, &p, &error);
    CAPTURE(error);
    REQUIRE(ok);
    REQUIRE(p.arrangement != nullptr);
    std::string why;
    const bool valid = validate(*p.arrangement, &why);
    CAPTURE(why);
    REQUIRE(valid);
    return p;
}

Project freshProject() {
    Project p;
    p.arrangement = emptyArrangement();
    return p;
}

using Names = std::vector<std::string>;

Names takeFiles(const std::string& dir) {
    Names names;
    fs::listDir(takesDir(dir), &names);
    return names;
}

}  // namespace

TEST_CASE("project io: save then load gives an equal project and equal takes") {
    TempDir dir("roundtrip");
    Document doc;
    fill(doc);
    NR_REQUIRE_VALID(doc.project().arrangement);

    std::string error = "untouched";
    REQUIRE(saveProject(dir.path, doc, &error));
    CHECK(error == "untouched");
    CHECK(fs::isFile(dir.file("project.json")));
    CHECK_FALSE(fs::exists(dir.file("project.json.tmp")));
    CHECK(takeFiles(dir.path) == Names{"000001.wav", "000002.wav"});

    Document loaded;
    loaded.setName("something else");
    loaded.commit("to be cleared", setSwing(loaded.arrangement(), 0.9f));
    std::string warnings = "untouched";
    REQUIRE(loadProject(dir.path, loaded, &error, &warnings));
    CHECK(warnings == "");
    CHECK(error == "untouched");

    CHECK(equal(doc.project(), loaded.project()));
    NR_CHECK_VALID(loaded.project().arrangement);
    CHECK_FALSE(loaded.canUndo());
    CHECK_FALSE(loaded.canRedo());

    // A few fields spelled out, in case equal() and the saver ever forget the same thing.
    const Project& p = loaded.project();
    CHECK(p.name == "Tide \"demo\" \\ caf\xC3\xA9 \xE6\xB3\xA2");
    CHECK(p.arrangement->bpm == 97.5);
    CHECK(p.arrangement->sigNum == 7);
    CHECK(p.arrangement->sigDen == 8);
    CHECK(p.arrangement->root == 9);
    CHECK(p.arrangement->scale == kScaleHarmonicMinor);
    CHECK(p.arrangement->swing == 0.37f);
    CHECK(p.arrangement->machine == "nami.cassette");
    CHECK(p.arrangement->loop);
    CHECK(p.arrangement->loopIn == 960);
    CHECK(p.arrangement->loopOut == 7680);
    REQUIRE(p.arrangement->tracks[0]->clips.size() == 1);
    const Clip& lead = *p.arrangement->tracks[0]->clips[0];
    CHECK(lead.loopLength == 1920);
    CHECK(lead.follow == FollowMode::Close);
    REQUIRE(lead.notes.size() == 5);
    CHECK(lead.notes[3].chance == 60);
    CHECK(lead.notes[3].ratchet == 3);
    CHECK(lead.notes[3].micro == -17);
    CHECK(lead.notes[3].glide);
    CHECK(lead.notes[1].velocity == 1);
    REQUIRE(lead.lanes.size() == 2);
    REQUIRE(lead.lanes[0].points.size() == 4);
    CHECK(lead.lanes[0].points[1].value == 1.f / 3.f);
    CHECK(lead.lanes[0].points[2].tick == 960);
    CHECK(lead.lanes[1].param == 31);
    CHECK(p.arrangement->tracks[3]->clips.size() == 2);
    CHECK(p.arrangement->tracks[3]->clips[0]->drum);
    REQUIRE(p.arrangement->tracks[7]->regions.size() == 2);
    CHECK(p.arrangement->tracks[7]->regions[0].reversed);
    CHECK(p.arrangement->tracks[7]->regions[0].gain == 1.25f);
    CHECK(p.arrangement->tracks[0]->regions[0].offset == 500);
    CHECK(p.arrangement->tracks[0]->regions[0].gain == 0.7f);
    REQUIRE(p.arrangement->chords.size() == 2);
    CHECK(p.arrangement->chords[1].chord.nudge[3] == 12);
    CHECK(p.arrangement->chords[1].chord.voicing == -2);
    REQUIRE(p.arrangement->progression.size() == 3);
    CHECK(p.arrangement->progression[2].extensions == kExtMaj7);
    CHECK(p.sounds[0].instrument.id == "nami.tide");
    CHECK(p.sounds[0].octave == -2);
    CHECK(p.sounds[0].surface == PlaySurface::Chords);
    CHECK_FALSE(p.sounds[0].fx[1].on);
    CHECK(p.sounds[5].fx[1].params[17] == 0.123456789f);
    CHECK(p.strips[0].mute);
    CHECK(p.strips[6].solo);
    CHECK(p.master.sendFx[1].id == "nami.chorus");
    CHECK(p.master.eq[3] == 0.75f);
    CHECK(p.focusTrack == 5);
    CHECK(p.tapeRate == -0.5f);
    CHECK(p.metronome == 0.25f);
    CHECK(p.nextId == doc.project().nextId);

    // The audio came back sample for sample.
    CHECK(loaded.takes().ids() == std::vector<TakeId>{1, 2});
    CHECK(loaded.takes().get(1)->pcm == ramp(3000, 7));
    CHECK(loaded.takes().get(2)->pcm == ramp(500, 13));

    // Saving what was loaded writes the same file again, byte for byte.
    TempDir again("roundtrip2");
    REQUIRE(saveProject(again.path, loaded, &error));
    CHECK(readText(again.file("project.json")) == readText(dir.file("project.json")));
}

TEST_CASE("project io: what the file looks like") {
    TempDir dir("format");
    Document doc;
    fill(doc);
    // The clip that follows the chords is wave 12's (test_chord_follow.cpp): here it does not.
    CHECK(projectFormatFor(doc.project()) == 5);
    REQUIRE(doc.commit("no follow", setFollow(doc.arrangement(), {doc.arrangement().tracks[0]->clips[0]->id}, FollowMode::Off)));
    REQUIRE(saveProject(dir.path, doc));
    const std::string text = readText(dir.file("project.json"));

    // It is ordinary JSON, with the format number first.
    const json root = json::parse(text);
    REQUIRE(root.is_object());
    // A tape that uses nothing newer is written as format 1, so older builds still open it.
    CHECK(root["format"] == 1);
    CHECK(text.compare(0, 14, "{\n \"format\": 1") == 0);
    CHECK(projectFormatFor(doc.project()) == 1);
    CHECK(kProjectFormat == 5);

    // A module slot is its id plus exactly 32 numbers.
    const json& instrument = root["sounds"][0]["instrument"];
    CHECK(instrument["id"] == "nami.tide");
    REQUIRE(instrument["params"].is_array());
    CHECK(instrument["params"].size() == 32);
    for (const json& v : instrument["params"]) CHECK(v.is_number());
    CHECK(root["sounds"].size() == 8);
    CHECK(root["sounds"][0]["fx"].size() == 2);
    CHECK(root["sounds"][7]["instrument"]["id"] == "");
    CHECK(root["sounds"][7]["instrument"]["params"].size() == 32);
    CHECK(root["master"]["sendFx"][1]["params"].size() == 32);
    CHECK(root["strips"].size() == 8);
    CHECK(root["arrangement"]["tracks"].size() == 8);
    CHECK(root["arrangement"]["tracks"][0]["clips"][0]["notes"].size() == 5);
    CHECK(root["arrangement"]["tracks"][7]["regions"][0]["take"] == 2);

    // Floats are written the short way: 0.37, not 0.3700000047683716.
    CHECK(text.find("\"swing\": 0.37,") != std::string::npos);
    CHECK(text.find("0.370000") == std::string::npos);
    CHECK(text.find("\"gain\":0.7,") != std::string::npos);
    CHECK(text.find("\"tapeRate\": -0.5,") != std::string::npos);
    // One region or note per line, so two saves compare well line by line; fields a note
    // leaves at their defaults are not written.
    CHECK(text.find(" {\"s\":0,\"l\":240,\"p\":60,\"v\":100},\n") != std::string::npos);
    CHECK(text.find(" {\"s\":480,\"l\":240,\"p\":72,\"v\":90,\"c\":60,\"r\":3,\"m\":-17,\"g\":true},\n") != std::string::npos);
    CHECK(text.find(" {\"id\":4,\"take\":1,\"start\":48000,\"offset\":500,\"length\":2000,\"gain\":0.7,\"reversed\":false}") != std::string::npos);
    // The file ends with a newline and has no temporary sibling.
    CHECK(text.back() == '\n');
    CHECK_FALSE(fs::exists(dir.file("project.json.tmp")));
}

TEST_CASE("project io: every float survives the trip through text exactly") {
    Project p = freshProject();
    const float tricky[] = {0.1f, 1.f / 3.f, 2.f / 3.f, 0.7f, 0.123456789f, 1e-7f, 0.999999f, 0.5f, 0.f, 1.f,
                            1.17549435e-38f, 0.33333334f, 0.9999999f, 0.0625f, 0.3f, 0.6f, 0.2f, 0.4f, 0.8f, 0.9f};
    size_t k = 0;
    for (Sound& s : p.sounds) {
        for (float& v : s.instrument.params) v = tricky[k++ % (sizeof tricky / sizeof tricky[0])];
        for (float& v : s.fx[0].params) v = float(k++ % 997) / 997.f;
        for (float& v : s.mod.params) v = float((k++ * 7919) % 10007) / 10007.f;
    }
    p.master.level = 0.1f;
    p.tapeRate = 1.f / 3.f;
    const std::string text = projectToJson(p);
    REQUIRE_FALSE(text.empty());
    const Project back = parsed(text);
    CHECK(equal(p, back));
    for (int t = 0; t < kTracks; ++t) {
        for (size_t i = 0; i < 32; ++i) {
            REQUIRE(back.sounds[size_t(t)].instrument.params[i] == p.sounds[size_t(t)].instrument.params[i]);
            REQUIRE(back.sounds[size_t(t)].mod.params[i] == p.sounds[size_t(t)].mod.params[i]);
        }
    }
    CHECK(text.find("0.1,") != std::string::npos);
}

TEST_CASE("project io: an empty object loads as a new project") {
    const Project p = parsed("{}");
    CHECK(equal(p, freshProject()));
    CHECK(p.name == "untitled");
    CHECK(p.nextId == 1);
    CHECK(parsed("  {  }  \n").name == "untitled");
}

TEST_CASE("project io: missing keys take their defaults") {
    Project p = parsed(R"({"format":1,"name":"sparse","arrangement":{"bpm":90}})");
    CHECK(p.name == "sparse");
    CHECK(p.arrangement->bpm == 90.0);
    CHECK(p.arrangement->sigNum == 4);
    CHECK(p.arrangement->machine == "nami.clean");
    CHECK_FALSE(p.arrangement->loop);
    CHECK(p.tapeRate == 1.f);
    CHECK(equal(p.sounds[0], Sound()));
    CHECK(equal(p.strips[0], Strip()));
    CHECK(equal(p.master, Master()));

    // Fewer tracks, sounds, and strips than eight; items with only some of their fields.
    p = parsed(R"({
        "arrangement": {
            "tracks": [
                {"clips": [{"id": 4, "start": 100, "length": 500, "notes": [{"s": 10}, {"p": 72, "s": 20, "l": 5}]}]},
                {"regions": [{"id": 5, "take": 3, "start": 0, "length": 1000}]}
            ],
            "chords": [{"start": 0, "length": 960}],
            "progression": [{}, {"degree": 2}]
        },
        "sounds": [{"name": "only one", "instrument": {"id": "nami.tide", "params": [0.5, 0.25]}}],
        "strips": [{"pan": 0.25}],
        "master": {"level": 0.5}
    })");
    REQUIRE(p.arrangement->tracks[0]->clips.size() == 1);
    const Clip& c = *p.arrangement->tracks[0]->clips[0];
    CHECK(c.id == 4);
    CHECK(c.loopLength == 0);
    CHECK_FALSE(c.drum);
    REQUIRE(c.notes.size() == 2);
    CHECK(c.notes[0].start == 10);
    CHECK(c.notes[0].length == kPPQ / 4);   // the defaults of Note
    CHECK(c.notes[0].pitch == 60);
    CHECK(c.notes[0].velocity == 100);
    CHECK(c.notes[0].chance == 100);
    CHECK(c.notes[0].ratchet == 1);
    CHECK(c.notes[1].pitch == 72);
    CHECK(c.notes[1].length == 5);
    REQUIRE(p.arrangement->tracks[1]->regions.size() == 1);
    const Region& r = p.arrangement->tracks[1]->regions[0];
    CHECK(r.offset == 0);
    CHECK(r.gain == 1.f);
    CHECK_FALSE(r.reversed);
    CHECK(p.arrangement->tracks[5]->clips.empty());
    REQUIRE(p.arrangement->chords.size() == 1);
    CHECK(equal(p.arrangement->chords[0].chord, Chord()));
    REQUIRE(p.arrangement->progression.size() == 2);
    CHECK(p.arrangement->progression[1].degree == 2);
    CHECK(p.sounds[0].name == "only one");
    CHECK(p.sounds[0].instrument.params[0] == 0.5f);
    CHECK(p.sounds[0].instrument.params[1] == 0.25f);
    CHECK(p.sounds[0].instrument.params[2] == 0.f);
    CHECK(p.sounds[0].instrument.on);
    CHECK(equal(p.sounds[1], Sound()));
    CHECK(p.strips[0].pan == 0.25f);
    CHECK(p.strips[0].level == Strip().level);
    CHECK(p.master.level == 0.5f);
    CHECK(p.master.eq[0] == Master().eq[0]);
    CHECK(p.nextId == 6);   // above every id in the file
}

TEST_CASE("project io: unknown keys are ignored") {
    Document doc;
    fill(doc);
    json root = json::parse(projectToJson(doc.project()));
    root["somethingNew"] = {{"a", 1}, {"b", {1, 2, 3}}};
    root["arrangement"]["future"] = "yes";
    root["arrangement"]["tracks"][0]["colour"] = "blue";
    root["arrangement"]["tracks"][0]["clips"][0]["mood"] = nullptr;
    root["arrangement"]["tracks"][0]["clips"][0]["notes"][0]["x"] = 1.5;
    root["arrangement"]["tracks"][0]["regions"][0]["fade"] = {0, 100};
    root["sounds"][0]["instrument"]["preset"] = "factory";
    root["sounds"][0]["extra"] = json::array();
    root["strips"][0]["width"] = 0.5;
    root["master"]["limiter"] = true;
    const Project p = parsed(root.dump());
    CHECK(equal(p, doc.project()));
}

TEST_CASE("project io: values of the wrong type are treated as missing") {
    const Project p = parsed(R"({
        "format": "one",
        "name": 5,
        "nextId": "many",
        "focusTrack": [3],
        "tapeRate": "fast",
        "metronome": null,
        "arrangement": {
            "bpm": "quick", "sig": "4/4", "root": {}, "scale": [], "swing": true, "machine": 7,
            "loop": [1, 2, 3],
            "tracks": [
                7, "x", null,
                {"clips": [1, "x", null, [], {"id": "a", "start": "b", "length": 100, "notes": [5, "n", {"s": "x"}, [1, 2]],
                                              "lanes": [3, {"slot": "s", "points": [1, [2], ["a", "b"], [5, 0.5]]}]}],
                 "regions": {"not": "a list"}},
                {"clips": "none", "regions": [{"id": 9, "take": "t", "length": 5}, {"take": 2, "start": 10, "length": 5, "gain": "loud"}]}
            ],
            "chords": [1, {"start": 0, "length": 100, "chord": "C"}, {"start": "x"}],
            "progression": [1, "x", {"nudge": "up"}, {"nudge": [1, "x", 3]}]
        },
        "sounds": [5, {"name": [], "instrument": "tide", "fx": {"0": 1}, "mod": {"id": 3, "on": "yes", "params": "none"}, "octave": "low"}],
        "strips": ["x", {"level": "up", "send": 5, "mute": "no"}],
        "master": {"fx": [], "sendFx": [1], "eq": "flat", "drive": null}
    })");
    CHECK(p.name == "untitled");
    CHECK(p.focusTrack == 0);
    CHECK(p.tapeRate == 1.f);
    CHECK(p.arrangement->bpm == 120.0);
    CHECK(p.arrangement->sigNum == 4);
    CHECK(p.arrangement->machine == "nami.clean");
    CHECK(p.arrangement->swing == 0.f);   // true is not a number
    CHECK(p.arrangement->root == 0);
    CHECK_FALSE(p.arrangement->loop);
    // Track 3 holds the one clip that had a usable length; its odd entries were skipped.
    REQUIRE(p.arrangement->tracks[3]->clips.size() == 1);
    const Clip& c = *p.arrangement->tracks[3]->clips[0];
    CHECK(c.start == 0);
    CHECK(c.length == 100);
    CHECK(c.id != 0);
    REQUIRE(c.notes.size() == 1);            // {"s": "x"} became a default note at 0
    CHECK(c.notes[0].start == 0);
    REQUIRE(c.lanes.size() == 1);
    REQUIRE(c.lanes[0].points.size() == 2);  // ["a","b"] read as (0, 0); [5, 0.5] as written
    CHECK(c.lanes[0].points[1].tick == 5);
    CHECK(c.lanes[0].points[1].value == 0.5f);
    // Track 4: the region without a usable take is dropped, the other is kept with gain 1.
    REQUIRE(p.arrangement->tracks[4]->regions.size() == 1);
    CHECK(p.arrangement->tracks[4]->regions[0].take == 2);
    CHECK(p.arrangement->tracks[4]->regions[0].gain == 1.f);
    CHECK(p.arrangement->chords.size() == 1);
    REQUIRE(p.arrangement->progression.size() == 2);
    CHECK(p.arrangement->progression[1].nudge[0] == 1);
    CHECK(p.arrangement->progression[1].nudge[1] == 0);
    CHECK(p.arrangement->progression[1].nudge[2] == 3);
    CHECK(equal(p.sounds[0], Sound()));
    CHECK(p.sounds[1].name == "");
    CHECK(p.sounds[1].instrument.id == "");
    CHECK(p.sounds[1].mod.id == "");
    CHECK(p.sounds[1].mod.on);
    CHECK(p.sounds[1].octave == 0);
    CHECK(equal(p.strips[1], Strip()));
    CHECK(equal(p.master, Master()));
}

TEST_CASE("project io: values out of range are limited, and broken layouts repaired") {
    const Project p = parsed(R"({
        "focusTrack": 99, "tapeRate": -50, "metronome": 7, "nextId": 3,
        "arrangement": {
            "bpm": 9999, "sig": [0, 5], "root": 40, "scale": 200, "swing": 3,
            "loop": {"on": true, "in": 5000, "out": -20},
            "tracks": [
                {"clips": [
                    {"id": 1, "start": 0, "length": 1000, "notes": [{"s": 900, "l": 5000, "p": 300, "v": 0}, {"s": 5, "l": 0}, {"s": -4}, {"s": 2000}]},
                    {"id": 1, "start": 500, "length": 1000},
                    {"id": 0, "start": 100, "length": 0},
                    {"id": 7, "start": -300, "length": 400},
                    {"id": 8, "start": 1e300, "length": 10},
                    {"id": 9, "start": 5000, "length": 1e300},
                    {"id": 4000000000, "start": 3000.7, "length": 100.2}
                 ],
                 "regions": [
                    {"id": 20, "take": 1, "start": 0, "length": 1000, "gain": 50},
                    {"id": 21, "take": 1, "start": 400, "length": 200, "offset": -50},
                    {"id": 22, "take": 0, "start": 5000, "length": 10},
                    {"id": 20, "take": 2, "start": 9000, "length": 10, "gain": -3}
                 ]}
            ],
            "chords": [{"start": 0, "length": 1000}, {"start": 500, "length": 1000}, {"start": -5, "length": 0}]
        },
        "sounds": [{"octave": 90, "surface": 17, "instrument": {"params": [5, -5, 1e40, 0.5]}}],
        "strips": [{"level": 9, "pan": -9}]
    })");
    CHECK(p.focusTrack == kTracks - 1);
    CHECK(p.tapeRate == kMinTapeRate);
    CHECK(p.metronome == 1.f);
    const Arrangement& a = *p.arrangement;
    CHECK(a.bpm == kMaxBpm);
    CHECK(a.sigNum == 1);
    CHECK(a.sigDen == 4);
    CHECK(a.root == 11);
    CHECK(a.scale == kScaleChromatic);
    CHECK(a.swing == 1.f);
    CHECK(a.loop);
    CHECK(a.loopIn == 0);
    CHECK(a.loopOut == 5000);

    // Clips: later ones win where they overlap, the one hanging off the start is cut, the
    // absurd ones are cut or dropped, and no two share an id.
    std::string spans;
    std::vector<uint32_t> ids;
    for (const auto& c : a.tracks[0]->clips) {
        spans += std::to_string(c->start) + "-" + std::to_string(c->start + c->length) + " ";
        ids.push_back(c->id);
    }
    CHECK(spans == "0-100 100-500 500-1500 3001-3101 5000-" + std::to_string(tapeLengthTicks(a)) + " ");
    std::sort(ids.begin(), ids.end());
    CHECK(std::adjacent_find(ids.begin(), ids.end()) == ids.end());
    CHECK(p.nextId > 4000000000u);
    // The first clip's notes: the one near the end no longer fits after the cut at 500...
    const ClipHit first = clipAt(a, 0, 100);
    REQUIRE(first);
    for (const Note& n : first.clip->notes) {
        CHECK(n.velocity >= 1);
        CHECK(n.pitch <= 127);
        CHECK(n.length >= 1);
    }

    // Regions likewise; gain is limited; the one without a take is gone.
    std::string regions;
    for (const Region& r : a.tracks[0]->regions) {
        regions += std::to_string(r.start) + "-" + std::to_string(r.start + r.length) + "@" + std::to_string(r.offset) + " ";
        CHECK(r.gain >= 0.f);
        CHECK(r.gain <= kMaxRegionGain);
        CHECK(r.take != 0);
    }
    CHECK(regions == "0-450@0 450-600@0 600-1000@600 9000-9010@0 ");
    CHECK(a.chords.size() == 2);
    CHECK(a.chords[0].length == 500);

    CHECK(p.sounds[0].octave == 10);
    CHECK(p.sounds[0].surface == PlaySurface::Wheel);
    CHECK(p.sounds[0].instrument.params[0] == 1.f);
    CHECK(p.sounds[0].instrument.params[1] == 0.f);
    CHECK(p.sounds[0].instrument.params[2] == 0.f);   // too big for a float: treated as missing
    CHECK(p.sounds[0].instrument.params[3] == 0.5f);
    CHECK(p.strips[0].level == 1.f);
    CHECK(p.strips[0].pan == 0.f);
}

TEST_CASE("project io: damaged text is refused with a message, and nothing is written to the output") {
    const char* damaged[] = {
        "",
        " ",
        "{",
        "}",
        "[",
        "{\"format\":1,",
        "{\"format\":1,\"name\":\"x\"",
        "{\"name\": \"unterminated}",
        "{\"arrangement\": {\"tracks\": [{\"clips\": [{\"id\": 1, \"start\": 0,",
        "{'single': 'quotes'}",
        "{\"a\": 1,}",
        "{\"a\": 01}",
        "{\"a\": 1e999}",
        "{\"a\": NaN}",
        "nonsense",
        "[]",
        "[1, 2, 3]",
        "42",
        "null",
        "\"just a string\"",
        "{} {}",
        "\xFF\xFE\x00\x01 binary rubbish \x80\x81",
        "{\"name\": \"bad utf8 \xC3\x28\"}",
    };
    for (const char* text : damaged) {
        CAPTURE(text);
        Project p;
        p.name = "sentinel";
        std::string error;
        CHECK_FALSE(projectFromJson(text, &p, &error));
        CHECK_FALSE(error.empty());
        CHECK(p.name == "sentinel");
        CHECK_FALSE(projectFromJson(text, nullptr, nullptr));   // the outputs are optional
    }

    // Cut a good file short at every length: never a crash, never a throw, and a truncated
    // file is never mistaken for a whole one.
    Document doc;
    fill(doc);
    const std::string good = projectToJson(doc.project());
    REQUIRE(good.size() > 2000);
    Project p;
    std::string error;
    for (size_t length = 0; length + 2 < good.size(); length += (length < 300 ? 1 : 37)) {
        REQUIRE_FALSE(projectFromJson(good.substr(0, length), &p, &error));
    }
    CHECK(projectFromJson(good, &p, &error));

    // Flip bytes in a good file: whatever it now says, it either loads into a valid
    // arrangement or is refused.
    for (size_t i = 0; i < good.size(); i += 53) {
        for (char replacement : {'x', '"', '{', ']', '9', '-', ',', '\0'}) {
            std::string twisted = good;
            twisted[i] = replacement;
            Project q;
            if (projectFromJson(twisted, &q, &error)) {
                REQUIRE(q.arrangement != nullptr);
                std::string why;
                const bool valid = validate(*q.arrangement, &why);
                CAPTURE(why);
                REQUIRE(valid);
            }
        }
    }

    // Deep nesting is a parse matter, not a stack overflow.
    std::string deep(200000, '[');
    CHECK_FALSE(projectFromJson(deep, &p, &error));
    deep = "{\"arrangement\":" + std::string(100000, '[') + std::string(100000, ']') + "}";
    CHECK(projectFromJson(deep, &p, &error));
}

TEST_CASE("project io: a tape with a pattern is written as format 2, which older builds refuse") {
    // A build that knows only format 1 would read a step without a lock as the value 0.
    Project plain;
    plain.arrangement = emptyArrangement();
    CHECK(projectFormatFor(plain) == 1);

    Project withPattern = plain;
    {
        auto arr = std::make_shared<Arrangement>(*plain.arrangement);
        auto lane = std::make_shared<TrackLane>(*arr->tracks[0]);
        auto clip = std::make_shared<Clip>();
        clip->id = 1;
        clip->start = 0;
        clip->length = 3840;
        clip->loopLength = 3840;
        clip->steps = 16;
        lane->clips.push_back(clip);
        arr->tracks[0] = lane;
        withPattern.arrangement = arr;
    }
    CHECK(projectFormatFor(withPattern) == 2);
    const json root = json::parse(projectToJson(withPattern));
    CHECK(root["format"] == 2);

    // Lock values alone are enough: a written-out pattern keeps none, but be sure.
    Project withLock = plain;
    {
        auto arr = std::make_shared<Arrangement>(*plain.arrangement);
        auto lane = std::make_shared<TrackLane>(*arr->tracks[0]);
        auto clip = std::make_shared<Clip>();
        clip->id = 1;
        clip->length = 3840;
        AutoLane l;
        AutoPoint pt;
        pt.value = kNoLock;
        l.points.push_back(pt);
        clip->lanes.push_back(l);
        lane->clips.push_back(clip);
        arr->tracks[0] = lane;
        withLock.arrangement = arr;
    }
    CHECK(projectFormatFor(withLock) == 2);

    // And this build reads its own format 2 file back.
    Project back;
    std::string error;
    REQUIRE(projectFromJson(projectToJson(withPattern), &back, &error));
    REQUIRE(back.arrangement);
    REQUIRE(back.arrangement->tracks[0]->clips.size() == 1);
    CHECK(back.arrangement->tracks[0]->clips[0]->steps == 16);
}

TEST_CASE("project io: a file from a newer format is refused, older and unmarked ones are read") {
    Project p;
    std::string error;
    CHECK_FALSE(projectFromJson(R"({"format": 6, "name": "from the future"})", &p, &error));
    CHECK(error.find("newer") != std::string::npos);
    CHECK_FALSE(projectFromJson(R"({"format": 999999999999})", &p, &error));
    CHECK(projectFromJson(R"({"format": 5})", &p, &error));
    CHECK(projectFromJson(R"({"format": 4})", &p, &error));
    CHECK(projectFromJson(R"({"format": 3})", &p, &error));
    CHECK(projectFromJson(R"({"format": 2})", &p, &error));
    CHECK(projectFromJson(R"({"format": 1})", &p, &error));
    CHECK(projectFromJson(R"({"format": 0})", &p, &error));
    CHECK(projectFromJson(R"({"name": "no format at all"})", &p, &error));
    CHECK(p.name == "no format at all");
}

TEST_CASE("project io: loading a damaged or missing file leaves the document alone") {
    TempDir dir("damaged");
    Document doc;
    fill(doc);
    const Project before = doc.project();
    const int depth = doc.undoDepth();
    const uint64_t revision = doc.arrangementRevision();

    std::string error;
    // No such folder; an empty folder; a folder where project.json is a directory.
    CHECK_FALSE(loadProject(dir.file("missing"), doc, &error));
    CHECK(error.find("project.json") != std::string::npos);
    CHECK_FALSE(loadProject(dir.path, doc, &error));
    CHECK_FALSE(error.empty());
    REQUIRE(fs::makeDirs(dir.file("project.json")));
    CHECK_FALSE(loadProject(dir.path, doc, &error));
    REQUIRE(fs::removeDir(dir.file("project.json")));

    // Damaged contents.
    for (const char* text : {"", "{\"format\": 1, \"arrangement\": {", "garbage", "[]", "{\"format\": 6}"}) {
        writeText(dir.file("project.json"), text);
        error.clear();
        CHECK_FALSE(loadProject(dir.path, doc, &error));
        CHECK_FALSE(error.empty());
    }
    CHECK_FALSE(loadProject(dir.path, doc));   // without asking why

    CHECK(equal(doc.project(), before));
    CHECK(doc.undoDepth() == depth);
    CHECK(doc.arrangementRevision() == revision);
    CHECK(doc.takes().ids() == std::vector<TakeId>{1, 2});   // the takes in memory were not cleared
}

TEST_CASE("project io: saving over an old save, and the temporary file as a last resort") {
    TempDir dir("resave");
    Document doc;
    fill(doc);
    REQUIRE(saveProject(dir.path, doc));
    const std::string first = readText(dir.file("project.json"));

    // Change something and save again: the old file is replaced.
    doc.setName("second save");
    REQUIRE(doc.commit("tempo", setTempo(doc.arrangement(), 140.0)));
    REQUIRE(saveProject(dir.path, doc));
    const std::string second = readText(dir.file("project.json"));
    CHECK(second != first);
    CHECK_FALSE(fs::exists(dir.file("project.json.tmp")));
    Document loaded;
    REQUIRE(loadProject(dir.path, loaded));
    CHECK(loaded.project().name == "second save");
    CHECK(loaded.arrangement().bpm == 140.0);

    // A leftover temporary file from an interrupted save is ignored while project.json exists.
    writeText(dir.file("project.json.tmp"), "{\"name\": \"half written");
    REQUIRE(loadProject(dir.path, loaded));
    CHECK(loaded.project().name == "second save");
    // The next save replaces it and cleans up.
    REQUIRE(saveProject(dir.path, doc));
    CHECK_FALSE(fs::exists(dir.file("project.json.tmp")));

    // If a save died between removing the old file and renaming the new one, only the
    // temporary file is left, and it is complete: load reads it.
    REQUIRE(fs::replaceFile(dir.file("project.json"), dir.file("project.json.tmp")));
    REQUIRE_FALSE(fs::exists(dir.file("project.json")));
    Document rescued;
    REQUIRE(loadProject(dir.path, rescued));
    CHECK(rescued.project().name == "second save");

    // Saving into a folder that does not exist yet creates it, parents included.
    const std::string nested = dir.file("a/b/c");
    REQUIRE(saveProject(nested, doc));
    CHECK(fs::isFile(fs::join(nested, "project.json")));
    CHECK(fs::isDir(fs::join(nested, "takes")));
    // A folder name given with a trailing separator is the same folder.
    REQUIRE(saveProject(nested + "/", doc));
    Document slashed;
    REQUIRE(loadProject(nested + "/", slashed));
    CHECK(equal(slashed.project(), rescued.project()));

    // Saving where a folder cannot be made fails with a message.
    writeText(dir.file("plain"), "x");
    std::string error;
    CHECK_FALSE(saveProject(dir.file("plain"), doc, &error));
    CHECK_FALSE(error.empty());
    CHECK_FALSE(saveProject("", doc, &error));
}

TEST_CASE("project io: take files follow what the history still refers to") {
    TempDir dir("history");
    Document doc;
    const TakeId t1 = doc.takes().add(ramp(100, 1));
    const TakeId t2 = doc.takes().add(ramp(100, 2));
    const TakeId t3 = doc.takes().add(ramp(100, 3));   // recorded, never placed
    const uint32_t r1 = doc.newId();
    REQUIRE(doc.commit("one", insertRegion(doc.arrangement(), 0, makeRegion(r1, t1, 0, 100), doc)));
    REQUIRE(doc.commit("two", insertRegion(doc.arrangement(), 1, makeRegion(doc.newId(), t2, 0, 100), doc)));
    (void)t3;

    // Only takes something refers to are written.
    REQUIRE(saveProject(dir.path, doc));
    CHECK(takeFiles(dir.path) == Names{"000001.wav", "000002.wav"});

    // Erase region one. Undo could bring it back, so its take file stays.
    REQUIRE(doc.commit("erase", removeRegion(doc.arrangement(), r1)));
    REQUIRE(saveProject(dir.path, doc));
    CHECK(takeFiles(dir.path) == Names{"000001.wav", "000002.wav"});

    // Load it elsewhere: no history there, so the next save drops the file nothing uses.
    Document later;
    std::string warnings;
    REQUIRE(loadProject(dir.path, later, nullptr, &warnings));
    CHECK(warnings == "");
    CHECK(usedTakes(later.arrangement()) == std::vector<TakeId>{t2});
    REQUIRE(saveProject(dir.path, later));
    CHECK(takeFiles(dir.path) == Names{"000002.wav"});

    // The first document still has take 1 in memory and in its history: undo, save, and the
    // file is back.
    REQUIRE(doc.undo());
    REQUIRE(saveProject(dir.path, doc));
    CHECK(takeFiles(dir.path) == Names{"000001.wav", "000002.wav"});
    Document check;
    REQUIRE(loadProject(dir.path, check));
    CHECK(check.takes().get(t1)->pcm == ramp(100, 1));
    CHECK(usedTakes(check.arrangement()) == std::vector<TakeId>{t1, t2});
}

TEST_CASE("project io: regions whose audio is missing or too short are repaired on load") {
    TempDir dir("missing");
    Document doc;
    const TakeId t1 = doc.takes().add(ramp(1000, 1));
    const TakeId t2 = doc.takes().add(ramp(1000, 2));
    ArrangementPtr a = doc.project().arrangement;
    a = insertRegion(*a, 0, makeRegion(doc.newId(), t1, 0, 1000), doc);
    a = insertRegion(*a, 0, makeRegion(doc.newId(), t2, 5000, 1000), doc);
    a = insertRegion(*a, 2, makeRegion(doc.newId(), t2, 0, 600, 400), doc);       // plays 400..1000
    Region backwards = makeRegion(doc.newId(), t2, 3000, 600, 400);
    backwards.reversed = true;
    a = insertRegion(*a, 2, backwards, doc);
    a = insertClip(*a, 0, makeClip(doc.newId(), 0, 960), doc);
    REQUIRE(doc.commit("regions", a));
    REQUIRE(saveProject(dir.path, doc));

    SUBCASE("a take file is gone") {
        REQUIRE(fs::removeFile(fs::join(takesDir(dir.path), "000001.wav")));
        Document loaded;
        std::string warnings;
        REQUIRE(loadProject(dir.path, loaded, nullptr, &warnings));
        NR_CHECK_VALID(loaded.project().arrangement);
        CHECK(warnings.find("take 1") != std::string::npos);
        // The region on take 1 is gone; everything else is as saved.
        REQUIRE(loaded.arrangement().tracks[0]->regions.size() == 1);
        CHECK(loaded.arrangement().tracks[0]->regions[0].take == t2);
        CHECK(loaded.arrangement().tracks[0]->clips.size() == 1);
        CHECK(loaded.arrangement().tracks[2]->regions.size() == 2);
        // Every region left refers to audio that is there.
        for (const auto& lane : loaded.arrangement().tracks) {
            for (const Region& r : lane->regions) {
                const TakePtr take = loaded.takes().get(r.take);
                REQUIRE(take != nullptr);
                CHECK(r.offset + r.length <= take->frames());
            }
        }
    }
    SUBCASE("a take file is damaged") {
        writeText(fs::join(takesDir(dir.path), "000001.wav"), "not audio");
        Document loaded;
        std::string warnings;
        REQUIRE(loadProject(dir.path, loaded, nullptr, &warnings));
        NR_CHECK_VALID(loaded.project().arrangement);
        CHECK_FALSE(warnings.empty());
        CHECK(loaded.arrangement().tracks[0]->regions.size() == 1);
        // Saving again does not delete the damaged file: it may be rescued by hand.
        REQUIRE(saveProject(dir.path, loaded));
        CHECK(fs::isFile(fs::join(takesDir(dir.path), "000001.wav")));
        CHECK(readText(fs::join(takesDir(dir.path), "000001.wav")) == "not audio");
    }
    SUBCASE("a take is shorter than its regions expect") {
        // Replace take 2 on disk by a shorter one: 700 frames instead of 1000.
        {
            TempDir other("shorter");
            TakeStore maker;
            maker.add(ramp(1, 1));
            maker.add(ramp(700, 2));
            REQUIRE(maker.save(other.path));
            REQUIRE(fs::replaceFile(fs::join(takesDir(other.path), "000002.wav"),
                                    fs::join(takesDir(dir.path), "000002.wav")));
        }
        Document loaded;
        std::string warnings;
        REQUIRE(loadProject(dir.path, loaded, nullptr, &warnings));
        NR_CHECK_VALID(loaded.project().arrangement);
        CHECK(warnings.find("shortened") != std::string::npos);
        const Arrangement& l = loaded.arrangement();
        // Track 0: the region wanted frames 0..1000 and now plays 0..700.
        REQUIRE(l.tracks[0]->regions.size() == 2);
        CHECK(l.tracks[0]->regions[1].start == 5000);
        CHECK(l.tracks[0]->regions[1].length == 700);
        // Track 2, forwards: wanted 400..1000, now 400..700, cut at its end.
        REQUIRE(l.tracks[2]->regions.size() == 2);
        CHECK(l.tracks[2]->regions[0].start == 0);
        CHECK(l.tracks[2]->regions[0].offset == 400);
        CHECK(l.tracks[2]->regions[0].length == 300);
        // Track 2, reversed: the missing frames were the first ones it would play, so it is
        // cut at its front and what is left stays where it was on the tape.
        const Region& r = l.tracks[2]->regions[1];
        CHECK(r.reversed);
        CHECK(r.start == 3300);
        CHECK(r.length == 300);
        CHECK(r.offset == 400);
        CHECK(takeFrameAt(r, 3300) == 699);
        CHECK(takeFrameAt(r, 3599) == takeFrameAt(backwards, 3599));
    }
}

TEST_CASE("project io: a name with broken text encoding does not stop a save") {
    TempDir dir("encoding");
    Document doc;
    doc.setName("caf\xE9 \xFF");   // Latin-1 bytes, not UTF-8
    Sound s;
    s.name = "\xC0\xAF";
    s.instrument.id = "nami.\x80";
    doc.setSound(0, s, "load");
    std::string error;
    REQUIRE(saveProject(dir.path, doc, &error));
    Document loaded;
    REQUIRE(loadProject(dir.path, loaded, &error));
    CHECK(loaded.project().name.find("caf") == 0);   // the bad bytes were replaced, the rest kept
}
