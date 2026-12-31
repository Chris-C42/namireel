// SPDX-License-Identifier: GPL-3.0-or-later
// A recorded stick gesture in the project file (wave 11): one optional field, written only when
// there is one; the format number does not rise; a build that does not know it loses the gesture
// and nothing else.
#include <memory>
#include <string>

#include "doctest.h"
#include "model/compare.h"
#include "model/document.h"
#include "model/project_io.h"
#include "nlohmann/json.hpp"

using namespace nr;

namespace {

MotionPtr gesture(int points, bool live = false) {
    std::shared_ptr<MotionState> m = std::make_shared<MotionState>();
    for (int i = 0; i < points; ++i) {
        m->x.push_back(int16_t((i * 37) % 2001 - 1000));
        m->y.push_back(int16_t(1000 - (i * 91) % 2001));
    }
    m->live = live;
    return m;
}

Project with(MotionPtr m) {
    Project p;
    p.arrangement = emptyArrangement();
    p.sounds[2].instrument.id = "nami.silt";
    p.sounds[2].instrument.sample = "03-vowel";
    p.sounds[2].instrument.depth[1] = 0.4f;
    p.sounds[2].mod.id = "nami.tiller";
    p.sounds[2].mod.params[0] = 0.6f;
    p.sounds[2].mod.motion = std::move(m);
    return p;
}

}  // namespace

TEST_CASE("motion io: a gesture goes round the file exactly, on either source") {
    Project p = with(gesture(512));
    p.sounds[5].modB.id = "nami.tiller";
    p.sounds[5].modB.motion = gesture(64);
    const std::string text = projectToJson(p);
    Project back;
    std::string error;
    REQUIRE(projectFromJson(text, &back, &error));
    REQUIRE(back.sounds[2].mod.motion);
    CHECK(equal(*back.sounds[2].mod.motion, *p.sounds[2].mod.motion));
    CHECK(equal(back.sounds[5], p.sounds[5]));
    CHECK(projectToJson(back) == text);
}

TEST_CASE("motion io: the format stays 1, and a build that ignores the field reads the rest") {
    const Project p = with(gesture(128));
    const nlohmann::json full = nlohmann::json::parse(projectToJson(p));
    CHECK(full["format"] == 1);
    // What an older build makes of it: the same file without the key it does not look for.
    nlohmann::json older = full;
    REQUIRE(older["sounds"][2]["mod"].erase("motion") == 1);
    Project back;
    REQUIRE(projectFromJson(older.dump(), &back));
    CHECK_FALSE(back.sounds[2].mod.motion);
    Project without = with(nullptr);
    CHECK(equal(back.sounds[2], without.sounds[2]));
    // Without a gesture nothing is written, so other tapes are saved as they were.
    CHECK(projectToJson(without).find("motion") == std::string::npos);
    CHECK(projectToJson(with(std::make_shared<MotionState>())).find("motion") == std::string::npos);
}

TEST_CASE("motion io: odd gestures are mended, and the hand is never written") {
    const std::string text = projectToJson(with(gesture(4, true)));
    CHECK(text.find("live") == std::string::npos);
    auto read = [&](const char* motion) {
        nlohmann::json j = nlohmann::json::parse(text);
        j["sounds"][2]["mod"]["motion"] = nlohmann::json::parse(motion);
        Project p;
        REQUIRE(projectFromJson(j.dump(), &p));
        return p.sounds[2].mod.motion;
    };
    const MotionPtr m = read(R"({"x": [0, 5000, "a", -1e300, 3.6], "y": [1]})");
    REQUIRE(m);
    CHECK_FALSE(m->live);
    CHECK(m->x == std::vector<int16_t>{0, 1000, 0, -1000, 4});
    CHECK(m->y == std::vector<int16_t>{1, 0, 0, 0, 0});
    CHECK_FALSE(read("[1, 2, 3]"));
    CHECK_FALSE(read("{}"));
    CHECK_FALSE(read(R"({"x": [4], "y": [5]})"));
    std::string many = "{\"x\": [";
    for (int i = 0; i < 5000; ++i) many += i ? ",1" : "1";
    CHECK(read((many + "]}").c_str())->points() == kMotionMaxPoints);
}

TEST_CASE("motion: undo brings a gesture back") {
    Document doc;
    Sound s = doc.project().sounds[0];
    s.mod.id = "nami.tiller";
    s.mod.motion = gesture(64);
    doc.setSound(0, s, "motion");
    Sound t = s;
    t.mod.motion = gesture(128);
    CHECK_FALSE(equal(s, t));
    doc.setSound(0, t, "motion");
    CHECK(doc.project().sounds[0].mod.motion->points() == 128);
    doc.undo();
    CHECK(doc.project().sounds[0].mod.motion->points() == 64);
    doc.undo();
    CHECK_FALSE(doc.project().sounds[0].mod.motion);
}
