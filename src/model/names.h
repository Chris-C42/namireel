// SPDX-License-Identifier: GPL-3.0-or-later
// Names made up on the spot, so that a new tape (or a patch) has one at once and nothing asks
// the player to type. Two seaside words, 256 pairs: "reef wave", "misty anchor".
//
// The same words name new patches (ui/sound/patch.cpp calls twoWordName()).
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace nr {

// The pair for a seed: the first word is seed % 16, the second (seed / 16) % 16.
std::string twoWordName(uint32_t seed);

// A seed from the names already in use (FNV-1a over them, in the order given). The same shelf
// always gives the same next name, so a scripted run draws the same pictures every time, and
// a shelf that has grown gives a different one.
uint32_t nameSeed(const std::vector<std::string>& taken);

// A name is tidied before it is used for a folder: lower case; letters, digits, spaces, and
// hyphens only; no space at either end and no two together; at most `maxLength` characters.
// Empty when nothing usable is left.
std::string tidyName(const std::string& name, int maxLength = 24);

}  // namespace nr
