// SPDX-License-Identifier: GPL-3.0-or-later
#include "platform/script.h"

#include <cctype>
#include <cstdio>
#include <cstdlib>

namespace nr {
namespace plat {

namespace {

const int kMaxFrames = kScriptFps * 60 * 30;   // half an hour; a typo should not fill the disk

std::string lower(const std::string& s) {
    std::string r = s;
    for (size_t i = 0; i < r.size(); ++i) r[i] = char(std::tolower(static_cast<unsigned char>(r[i])));
    return r;
}

std::vector<std::string> words(const std::string& line) {
    std::vector<std::string> out;
    size_t i = 0;
    while (i < line.size()) {
        while (i < line.size() && std::isspace(static_cast<unsigned char>(line[i]))) ++i;
        size_t start = i;
        while (i < line.size() && !std::isspace(static_cast<unsigned char>(line[i]))) ++i;
        if (i > start) out.push_back(line.substr(start, i - start));
    }
    return out;
}

bool parseInt(const std::string& s, int& out) {
    if (s.empty()) return false;
    char* end = nullptr;
    const long v = std::strtol(s.c_str(), &end, 10);
    if (*end != '\0' || v < -1000000 || v > 1000000) return false;
    out = int(v);
    return true;
}

bool parseFloat(const std::string& s, float& out) {
    if (s.empty()) return false;
    char* end = nullptr;
    const double v = std::strtod(s.c_str(), &end);
    if (*end != '\0' || !(v >= -1000.0 && v <= 1000.0)) return false;
    out = float(v);
    return true;
}

bool validShotName(const std::string& s) {
    if (s.empty() || s[0] == '.') return false;
    for (size_t i = 0; i < s.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        if (!std::isalnum(c) && c != '_' && c != '-' && c != '.') return false;
    }
    return true;
}

float clampUnit(float v) { return v < -1.f ? -1.f : (v > 1.f ? 1.f : v); }

}  // namespace

bool Script::buttonFromName(const std::string& name, Btn& out) {
    static const char* const kNames[int(Btn::Count)] = {
        "up", "down", "left", "right", "a", "b", "x", "y", "l1", "r1", "l2", "r2",
        "l3", "r3", "start", "select", "menu", "f1", "f2"};
    const std::string n = lower(name);
    for (int i = 0; i < int(Btn::Count); ++i) {
        if (n == kNames[i]) {
            out = Btn(i);
            return true;
        }
    }
    return false;
}

bool Script::parse(const std::string& text, std::string& error) {
    cmds_.clear();
    frames_ = 0;
    shots_ = 0;
    next_ = 0;
    tracker_ = ButtonTracker();
    lx_ = ly_ = rx_ = ry_ = 0.f;
    play_ = false;
    rows_.clear();
    welcomes_.clear();
    chords_.clear();

    int at = 0;           // the frame the next command lands on
    int lastUsed = -1;    // the last frame any command landed on
    int lineNo = 0;
    size_t pos = 0;

    while (pos <= text.size()) {
        size_t eol = text.find('\n', pos);
        if (eol == std::string::npos) eol = text.size();
        std::string line = text.substr(pos, eol - pos);
        pos = eol + 1;
        ++lineNo;

        const size_t hash = line.find('#');
        if (hash != std::string::npos) line.erase(hash);
        const std::vector<std::string> w = words(line);
        if (w.empty()) continue;

        const std::string cmd = lower(w[0]);
        const size_t args = w.size() - 1;
        std::string problem;
        Cmd c;
        c.frame = at;

        if (cmd == "wait") {
            int n = 0;
            if (args != 1 || !parseInt(w[1], n) || n < 0) problem = "wait takes a number of frames";
            else at += n;
        } else if (cmd == "down" || cmd == "up") {
            if (args != 1 || !buttonFromName(w[1], c.button)) problem = cmd + " takes a button name";
            else {
                c.kind = Kind::Button;
                c.down = cmd == "down";
                cmds_.push_back(c);
                lastUsed = at;
            }
        } else if (cmd == "tap") {
            int held = 3;
            if (args < 1 || args > 2 || !buttonFromName(w[1], c.button)) problem = "tap takes a button name and an optional number of frames";
            else if (args == 2 && (!parseInt(w[2], held) || held < 1)) problem = "tap's hold time is a number of frames, at least 1";
            else {
                c.kind = Kind::Button;
                c.down = true;
                cmds_.push_back(c);
                c.frame = at + held;
                c.down = false;
                cmds_.push_back(c);
                lastUsed = at + held;
                at += held + 1;   // one frame released, so a second tap is a second press
            }
        } else if (cmd == "stick") {
            const std::string which = args >= 1 ? lower(w[1]) : std::string();
            if (args != 3 || (which != "l" && which != "r") || !parseFloat(w[2], c.x) || !parseFloat(w[3], c.y))
                problem = "stick takes L or R and two numbers from -1 to 1";
            else {
                c.kind = Kind::Stick;
                c.right = which == "r";
                c.x = clampUnit(c.x);
                c.y = clampUnit(c.y);
                cmds_.push_back(c);
                lastUsed = at;
            }
        } else if (cmd == "slider") {
            const std::string where = args >= 1 ? lower(w[1]) : std::string();
            if (args != 1 || (where != "play" && where != "edit")) problem = "slider takes play or edit";
            else {
                c.kind = Kind::Slider;
                c.down = where == "play";
                cmds_.push_back(c);
                lastUsed = at;
            }
        } else if (cmd == "shot") {
            if (args != 1 || !validShotName(w[1])) problem = "shot takes a file name made of letters, digits, _ - and .";
            else {
                for (size_t i = 0; i < cmds_.size() && problem.empty(); ++i)
                    if (cmds_[i].kind == Kind::Shot && cmds_[i].name == w[1]) problem = "shot name used twice: " + w[1];
                if (problem.empty()) {
                    c.kind = Kind::Shot;
                    c.name = w[1];
                    cmds_.push_back(c);
                    lastUsed = at;
                    ++shots_;
                    at += 1;   // the picture is of this frame; what follows belongs to the next
                }
            }
        } else if (cmd == "row") {
            // The rest of the line is the label, its words joined by single spaces.
            if (args < 1) problem = "row takes the label of a system sheet row, e.g. row export mix";
            else {
                std::string label;
                for (size_t i = 1; i < w.size(); ++i) label += (i > 1 ? " " : "") + lower(w[i]);
                c.kind = Kind::Row;
                c.name = label;
                c.line = lineNo;
                cmds_.push_back(c);
                lastUsed = at;
            }
        } else if (cmd == "welcome") {
            // The rest of the line as written, case and all; "|" starts a new line of the made-up
            // welcome.txt (the first is the name).
            std::string rest = line.substr(line.find(w[0]) + w[0].size());
            std::string text;
            for (char ch : rest) text += ch == '|' ? '\n' : ch;
            c.kind = Kind::Welcome;
            c.name = text;
            cmds_.push_back(c);
            lastUsed = at;
        } else if (cmd == "chords") {
            // Chords on the chord lane from the tape's start, a bar each: degrees of the key.
            for (size_t i = 1; i < w.size() && problem.empty(); ++i) {
                if (w[i].size() != 1 || w[i][0] < '1' || w[i][0] > '7') problem = "chords takes degrees from 1 to 7, e.g. chords 1 5 6 4";
                else c.degrees.push_back(w[i][0] - '0');
            }
            if (args < 1) problem = "chords takes degrees from 1 to 7, e.g. chords 1 5 6 4";
            if (problem.empty()) {
                c.kind = Kind::Chords;
                cmds_.push_back(c);
                lastUsed = at;
            }
        } else {
            problem = "unknown command: " + w[0];
        }

        if (problem.empty() && (at > kMaxFrames || lastUsed >= kMaxFrames)) problem = "the script runs longer than 30 minutes";
        if (!problem.empty()) {
            char where[32];
            std::snprintf(where, sizeof(where), "line %d: ", lineNo);
            error = where + problem;
            cmds_.clear();
            return false;
        }
    }

    // Everything up to the last wait runs; commands after it get one more frame.
    frames_ = at > lastUsed + 1 ? at : lastUsed + 1;
    return true;
}

void Script::frame(int index, InputFrame& out, std::vector<std::string>& shots) {
    shots.clear();
    rows_.clear();
    welcomes_.clear();
    chords_.clear();
    tracker_.beginFrame();
    const double time = double(index) / double(kScriptFps);

    while (next_ < cmds_.size() && cmds_[next_].frame <= index) {
        const Cmd& c = cmds_[next_++];
        switch (c.kind) {
        case Kind::Button: tracker_.set(c.button, c.down, time); break;
        case Kind::Stick:
            if (c.right) { rx_ = c.x; ry_ = c.y; }
            else { lx_ = c.x; ly_ = c.y; }
            break;
        case Kind::Slider: play_ = c.down; break;
        case Kind::Shot: shots.push_back(c.name); break;
        case Kind::Row: {
            RowRequest r;
            r.label = c.name;
            r.line = c.line;
            rows_.push_back(r);
            break;
        }
        case Kind::Welcome: welcomes_.push_back(c.name); break;
        case Kind::Chords: chords_.push_back(c.degrees); break;
        }
    }

    out = InputFrame();
    out.time = time;
    out.dt = 1.f / float(kScriptFps);
    tracker_.fill(out);
    out.lx = lx_;
    out.ly = ly_;
    out.rx = rx_;
    out.ry = ry_;
    out.play = play_;
}

}  // namespace plat
}  // namespace nr
