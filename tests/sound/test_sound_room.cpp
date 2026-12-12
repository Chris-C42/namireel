// SPDX-License-Identifier: GPL-3.0-or-later
// The SOUND room through the real app: what Select + D-pad does today. The browsers and
// patches of wave 3 add their tests to this folder.
#include <string>

#include "doctest.h"
#include "harness.h"

using namespace nr;
using namespace nrtest;

TEST_CASE("sound: Select + D-pad up steps the instrument on, and back again") {
    TempDir dir;
    Driver d(dir.path);
    const std::string first = d.doc().project().sounds[0].instrument.id;
    d.chord(Btn::Select, Btn::Up);
    const std::string second = d.doc().project().sounds[0].instrument.id;
    CHECK(second != first);
    d.chord(Btn::Select, Btn::Down);
    CHECK(d.doc().project().sounds[0].instrument.id == first);
}
