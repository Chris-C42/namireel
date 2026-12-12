// SPDX-License-Identifier: GPL-3.0-or-later
// The guide's data in the app (wave 9) against the guide's own files: every field the app's
// tables hold, as guide/brick.json and guide/maps.json say it now. When one of those files changes
// and guide/app_export.py has not been run, this fails (and so does the "guide_export" test, which
// also covers the gull). It also checks that the maps have every layer the controls card asks for.
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>

#include "doctest.h"
#include "nlohmann/json.hpp"
#include "ui/help/guide_data.h"

using namespace nr;
using json = nlohmann::json;

namespace {

json load(const char* name) {
    std::ifstream f(std::string(NR_GUIDE_DIR) + "/" + name, std::ios::binary);
    REQUIRE(f.good());
    std::stringstream ss;
    ss << f.rdbuf();
    return json::parse(ss.str());
}

float num(const json& o, const char* key) { return o.contains(key) ? o[key].get<float>() : 0.f; }
std::string str(const json& o, const char* key) { return o.contains(key) ? o[key].get<std::string>() : std::string(); }

const char* viewName(guide::View v) {
    switch (v) {
    case guide::View::Front: return "front";
    case guide::View::SideRight: return "side-right";
    case guide::View::Shoulders: return "shoulders";
    }
    return "?";
}

const char* shapeName(guide::Shape s) {
    switch (s) {
    case guide::Shape::DpadArm: return "dpad-arm";
    case guide::Shape::Circle: return "circle";
    case guide::Shape::Pill: return "pill";
    case guide::Shape::Stick: return "stick";
    case guide::Shape::StickPress: return "stick-press";
    case guide::Shape::Slider: return "slider";
    case guide::Shape::SideKey: return "side-key";
    case guide::Shape::Shoulder: return "shoulder";
    case guide::Shape::PortBlock: return "port-block";
    }
    return "?";
}

std::string markOf(const guide::Control& c) {
    switch (c.mark) {
    case guide::Mark::None: return "none";
    case guide::Mark::Letter: return c.letter;
    case guide::Mark::Square: return "square";
    case guide::Mark::Triangle: return "triangle";
    case guide::Mark::Dots: return "dots";
    }
    return "?";
}

const char* sideName(guide::Side s) {
    switch (s) {
    case guide::Side::None: return "";
    case guide::Side::Left: return "left";
    case guide::Side::Right: return "right";
    case guide::Side::Bottom: return "bottom";
    }
    return "?";
}

void checkBox(const json& o, const guide::Box& b) {
    CHECK(b.x == doctest::Approx(num(o, "x")));
    CHECK(b.y == doctest::Approx(num(o, "y")));
    CHECK(b.w == doctest::Approx(num(o, "w")));
    CHECK(b.h == doctest::Approx(num(o, "h")));
    CHECK(b.r == doctest::Approx(num(o, "r")));
}

}  // namespace

TEST_CASE("guide data: the Brick is brick.json, field for field") {
    const json spec = load("brick.json");
    const guide::Brick& b = guide::kBrick;
    CHECK(b.body.w == doctest::Approx(num(spec["body"], "w")));
    CHECK(b.body.h == doctest::Approx(num(spec["body"], "h")));
    CHECK(b.body.rTop == doctest::Approx(num(spec["body"], "r_top")));
    CHECK(b.body.rBottom == doctest::Approx(num(spec["body"], "r_bottom")));
    checkBox(spec["glass"], b.glass);
    checkBox(spec["screen"], b.screen);
    checkBox(spec["badge"], b.badge);
    REQUIRE(spec["grilles"].size() == 2);
    for (int i = 0; i < 2; ++i) {
        const json& g = spec["grilles"][size_t(i)];
        CHECK(b.grilles[i].cx == doctest::Approx(num(g, "cx")));
        CHECK(b.grilles[i].cy == doctest::Approx(num(g, "cy")));
        CHECK(b.grilles[i].rows[0] == g["rows"][0].get<int>());
        CHECK(b.grilles[i].rows[1] == g["rows"][1].get<int>());
        CHECK(b.grilles[i].pitch == doctest::Approx(num(g, "pitch")));
        CHECK(b.grilles[i].rowGap == doctest::Approx(num(g, "row_gap")));
        CHECK(b.grilles[i].dotR == doctest::Approx(num(g, "dot_r")));
    }
    CHECK(b.dpad.cx == doctest::Approx(num(spec["dpad"], "cx")));
    CHECK(b.dpad.cy == doctest::Approx(num(spec["dpad"], "cy")));
    CHECK(b.dpad.span == doctest::Approx(num(spec["dpad"], "span")));
    CHECK(b.dpad.arm == doctest::Approx(num(spec["dpad"], "arm")));
    CHECK(b.dpad.r == doctest::Approx(num(spec["dpad"], "r")));
    CHECK(b.shoulders.w == doctest::Approx(num(spec["shoulder_view"], "w")));
    CHECK(b.shoulders.frontDepth == doctest::Approx(num(spec["shoulder_view"], "front_depth")));
    CHECK(b.shoulders.depth == doctest::Approx(num(spec["shoulder_view"], "depth")));

    const json& controls = spec["controls"];
    REQUIRE(b.controlCount == int(controls.size()));
    for (int i = 0; i < b.controlCount; ++i) {
        const json& j = controls[size_t(i)];
        const guide::Control& c = b.controls[i];
        CAPTURE(c.id);
        CHECK(std::string(c.id) == str(j, "id"));
        CHECK(std::string(c.name) == str(j, "name"));
        CHECK(std::string(viewName(c.view)) == str(j, "view"));
        CHECK(std::string(shapeName(c.shape)) == str(j, "shape"));
        CHECK(c.cx == doctest::Approx(num(j, "cx")));
        CHECK(c.cy == doctest::Approx(num(j, "cy")));
        CHECK(c.r == doctest::Approx(num(j, "r")));
        CHECK(c.capR == doctest::Approx(num(j, "cap_r")));
        CHECK(c.x == doctest::Approx(num(j, "x")));
        CHECK(c.w == doctest::Approx(num(j, "w")));
        CHECK(c.h == doctest::Approx(num(j, "h")));
        CHECK(c.len == doctest::Approx(num(j, "len")));
        CHECK(c.out == doctest::Approx(num(j, "out")));
        CHECK(std::string(c.dir) == str(j, "dir"));
        CHECK(std::string(c.of) == str(j, "of"));
        CHECK(markOf(c) == (j.contains("mark") ? str(j, "mark") : std::string("none")));
        CHECK(std::string(c.colour) == str(j, "colour"));
        CHECK(std::string(c.axisX) == (j.contains("axes") ? str(j["axes"], "x") : std::string()));
        CHECK(std::string(c.axisY) == (j.contains("axes") ? str(j["axes"], "y") : std::string()));
        CHECK(c.unused == (j.contains("unused") && j["unused"].get<bool>()));
        const json callout = j.contains("callout") ? j["callout"] : json::object();
        CHECK(std::string(sideName(c.side)) == str(callout, "side"));
        const json via = callout.contains("via") ? callout["via"] : json::array();
        REQUIRE(c.viaCount == int(via.size()));
        for (int v = 0; v < c.viaCount; ++v) {
            CHECK(c.via[v].x == doctest::Approx(via[size_t(v)][0].get<float>()));
            CHECK(c.via[v].y == doctest::Approx(via[size_t(v)][1].get<float>()));
        }
        CHECK(guide::findControl(c.id) == &c);
    }
}

TEST_CASE("guide data: the maps are maps.json, entry for entry") {
    const json maps = load("maps.json")["maps"];
    REQUIRE(guide::kMapCount == int(maps.size()));
    int entries = 0;
    for (int i = 0; i < guide::kMapCount; ++i) {
        const json& jm = maps[size_t(i)];
        const guide::Map& m = guide::kMaps[i];
        CAPTURE(m.id);
        CHECK(std::string(m.id) == str(jm, "id"));
        CHECK(std::string(m.room) == str(jm, "room"));
        CHECK(std::string(m.name) == str(jm, "name"));
        REQUIRE(m.layerCount == int(jm["layers"].size()));
        CHECK(guide::findMap(m.id) == &m);
        for (int l = 0; l < m.layerCount; ++l) {
            const json& jl = jm["layers"][size_t(l)];
            const guide::Layer& L = m.layers[l];
            CAPTURE(L.id);
            CHECK(std::string(L.id) == str(jl, "id"));
            CHECK(std::string(L.tab) == str(jl, "tab"));
            CHECK(std::string(L.title) == str(jl, "title"));
            CHECK(std::string(L.slider) == (jl.contains("slider") ? str(jl, "slider") : std::string("any")));
            CHECK(std::string(L.note) == str(jl, "note"));
            const json held = jl.contains("held") ? jl["held"] : json::array();
            REQUIRE(L.heldCount == int(held.size()));
            for (int h = 0; h < L.heldCount; ++h) CHECK(std::string(L.held[h]) == held[size_t(h)].get<std::string>());
            REQUIRE(L.entryCount == int(jl["entries"].size()));
            for (int e = 0; e < L.entryCount; ++e) {
                const json& je = jl["entries"][size_t(e)];
                const guide::Entry& E = L.entries[e];
                CHECK(std::string(E.control) == str(je, "control"));
                CHECK(std::string(E.label) == str(je, "label"));
                CHECK(E.essential == (je.contains("essential") && je["essential"].get<bool>()));
                CHECK(std::string(E.how) == str(je, "how"));
                // Every control is one the Brick has, or a stick's axis.
                const std::string c = E.control;
                CHECK((guide::findControl(E.control) != nullptr || c == "ls-x" || c == "ls-y" || c == "rs-x" || c == "rs-y"));
                ++entries;
            }
        }
    }
    CHECK(entries > 100);
}

TEST_CASE("guide data: every layer the controls card asks for is in the maps") {
    // ui/help/controls_card.h: which layer shows for a room, the slider, the track, and a held
    // button. If the guide renames or drops one of these, the card cannot show it.
    const char* const rooms[4] = {"sound", "tape", "mix", "notes"};
    for (const char* r : rooms) {
        CAPTURE(r);
        const guide::Map* m = guide::findMap(r);
        REQUIRE(m);
        CHECK(guide::findLayer(m, "edit"));
        CHECK(guide::findLayer(m, "select"));
    }
    CHECK(guide::findLayer(guide::findMap("sound"), "patch"));
    CHECK(guide::findLayer(guide::findMap("tape"), "r2"));
    CHECK(guide::findLayer(guide::findMap("mix"), "r2"));
    CHECK(guide::findLayer(guide::findMap("notes"), "r2"));
    CHECK(guide::findLayer(guide::findMap("notes"), "play"));
    const char* const play[4] = {"keys", "pads", "chords", "chords-select"};
    for (const char* p : play) CHECK(guide::findLayer(guide::findMap("play"), p));
    const char* const always[3] = {"base", "menu", "select"};
    for (const char* a : always) CHECK(guide::findLayer(guide::findMap("always"), a));
    // The always-there essentials the card adds to a base view.
    const guide::Layer* base = guide::findLayer(guide::findMap("always"), "base");
    int essentials = 0;
    for (int i = 0; i < base->entryCount; ++i) essentials += base->entries[i].essential ? 1 : 0;
    CHECK(essentials >= 4);
    // The held layers hold what they say.
    CHECK(std::strcmp(guide::findLayer(guide::findMap("tape"), "r2")->held[0], "r2") == 0);
    CHECK(std::strcmp(guide::findLayer(guide::findMap("always"), "menu")->held[0], "menu") == 0);
}

TEST_CASE("guide data: the gull's poses, as lines the app can draw") {
    const char* const poses[4] = {"stand", "point", "fly", "head"};
    for (const char* name : poses) {
        CAPTURE(name);
        const guide::GullPose* g = guide::findGullPose(name);
        REQUIRE(g);
        REQUIRE(g->partCount > 0);
        int paths = 0;
        for (int i = 0; i < g->partCount; ++i) {
            const guide::GullPart& p = g->parts[i];
            if (p.circle) {
                CHECK(p.r > 0.f);
                continue;
            }
            ++paths;
            REQUIRE(p.opCount > 1);
            CHECK(p.ops[0].op == 'M');
            for (int k = 0; k < p.opCount; ++k) {
                const char op = p.ops[k].op;
                CHECK((op == 'M' || op == 'L' || op == 'Q' || op == 'C' || op == 'Z'));
                for (int v = 0; v < 6; ++v) {
                    CHECK(p.ops[k].v[v] >= -10.f);   // within the drawing's square, give or take
                    CHECK(p.ops[k].v[v] <= 110.f);
                }
            }
        }
        CHECK(paths > 0);
    }
    CHECK(guide::findGullPose("sleep") == nullptr);   // not exported: it writes letters
}
