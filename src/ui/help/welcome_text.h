// SPDX-License-Identifier: GPL-3.0-or-later
// What welcome.txt says (wave 9; the card is ui/help/welcome.h): the first line a name, the rest
// a note from whoever gave the Brick. The file is read, never written or removed, and may be
// anything: parseWelcome() keeps what can be shown and clips what is too long.
#pragma once

#include <cstddef>
#include <string>
#include <vector>

namespace nr {

struct WelcomeText {
    std::string name;                // "" when there is none
    std::vector<std::string> note;   // the giver's lines, blank ones between paragraphs kept (one)
    bool fromFile = false;           // welcome.txt was there and held something
};

// The most of welcome.txt that is read; the rest is left unread.
constexpr size_t kWelcomeFileBytes = 4096;
// The longest name and note kept, in characters (code points); longer ones end in "...".
constexpr size_t kWelcomeNameChars = 40;
constexpr size_t kWelcomeNoteChars = 600;
constexpr size_t kWelcomeNoteLines = 12;

WelcomeText parseWelcome(const std::string& bytes);
// Reads <dataDir>/welcome.txt, at most kWelcomeFileBytes of it. Never writes. A missing or
// unreadable file gives an empty WelcomeText.
WelcomeText readWelcomeFile(const std::string& dataDir);

// Text cleaned for drawing: invalid UTF-8 and control characters out, tabs as spaces.
std::string cleanUtf8(const std::string& s);
// Characters (code points) in UTF-8 text.
size_t utf8Length(const std::string& s);
// The first `n` characters of UTF-8 text.
std::string utf8Prefix(const std::string& s, size_t n);

}  // namespace nr
