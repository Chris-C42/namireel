// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/help/links.h"

#include "core/version.h"

namespace nr {
namespace links {

const char* const kHomePage = "";
const char* const kQuickStartPage = "quickstart.html";

std::string guide(const char* page) {
    const std::string base = builtGuideUrl();
    if (base.empty()) return std::string();
    std::string out = base;
    if (out.back() != '/') out += '/';
    if (page) out += page;
    return out;
}

const char* mapPage(RoomId room, bool play) {
    if (play && room != RoomId::Notes) return "maps/play.html";
    switch (room) {
    case RoomId::Sound: return "maps/sound.html";
    case RoomId::Tape: return "maps/tape.html";
    case RoomId::Mix: return "maps/mix.html";
    case RoomId::Notes: return "maps/notes.html";
    }
    return "maps/index.html";
}

std::string readable(const std::string& url) {
    std::string s = url;
    const char* const schemes[2] = {"https://", "http://"};
    for (const char* scheme : schemes) {
        const std::string p = scheme;
        if (s.compare(0, p.size(), p) == 0) {
            s = s.substr(p.size());
            break;
        }
    }
    while (!s.empty() && s.back() == '/') s.pop_back();
    return s;
}

}  // namespace links
}  // namespace nr
