// SPDX-License-Identifier: GPL-3.0-or-later
// A script of timed button, stick, and slider changes for headless runs, one command per
// line. The format is described in scripts/README.md. Time is counted in frames of 1/60 s.
// No SDL in here: a parsed script just hands out one InputFrame per frame.
#pragma once

#include <string>
#include <vector>

#include "platform/input_source.h"
#include "ui/input.h"

namespace nr {
namespace plat {

constexpr int kScriptFps = 60;

class Script {
public:
    // Replaces any earlier script. On failure returns false; `error` names the line.
    bool parse(const std::string& text, std::string& error);

    // How many frames the script runs for.
    int frameCount() const { return frames_; }
    // Number of `shot` commands.
    int shotCount() const { return shots_; }

    // Call with index 0, 1, 2, ... in order. Fills the frame's input (time = index / 60)
    // and lists the screenshots to take once that frame has been drawn. (A `shot` moves the
    // script on by one frame, so in practice there is at most one.)
    void frame(int index, InputFrame& out, std::vector<std::string>& shots);

    // Parses a button name as written in the Btn enum ("Up", "A", "L1", "Start", ...),
    // ignoring case.
    static bool buttonFromName(const std::string& name, Btn& out);

    // The `row` commands that landed on the frame frame() last filled: the system sheet row to
    // select by its label, and the script line that asked, for the message when there is none.
    struct RowRequest {
        std::string label;
        int line = 0;
    };
    const std::vector<RowRequest>& rowRequests() const { return rows_; }
    // The `welcome` commands that landed on that frame: the text of a made-up welcome.txt, its
    // lines as the script wrote them between "|".
    const std::vector<std::string>& welcomeRequests() const { return welcomes_; }
    // The `chords` commands that landed on that frame: degrees of the key, 1 to 7, one a bar.
    const std::vector<std::vector<int>>& chordRequests() const { return chords_; }

private:
    enum class Kind { Button, Stick, Slider, Shot, Row, Welcome, Chords };
    struct Cmd {
        int frame = 0;
        Kind kind = Kind::Button;
        Btn button = Btn::Up;
        bool down = false;     // Button; Slider: true = play
        bool right = false;    // Stick: which one
        float x = 0.f, y = 0.f;
        std::string name;      // Shot; Row: the label; Welcome: the text
        int line = 0;          // Row: the script line
        std::vector<int> degrees;   // Chords
    };

    std::vector<Cmd> cmds_;    // in frame order
    int frames_ = 0;
    int shots_ = 0;

    // Playback state.
    size_t next_ = 0;
    ButtonTracker tracker_;
    float lx_ = 0.f, ly_ = 0.f, rx_ = 0.f, ry_ = 0.f;
    bool play_ = false;
    std::vector<RowRequest> rows_;
    std::vector<std::string> welcomes_;
    std::vector<std::vector<int>> chords_;
};

}  // namespace plat
}  // namespace nr
