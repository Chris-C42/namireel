// SPDX-License-Identifier: GPL-3.0-or-later
// First-day tips (wave 9). During a player's first few sessions the status strip offers one short
// tip at a quiet moment: nothing pressed for a few seconds, nothing recording, no message showing,
// and nothing open over the room. A tip belongs to the room and slider position the player is in,
// is never shown twice in a session (tips not yet seen in any session come first), and goes the
// moment anything is pressed, or when a message wants the strip. After kTipSessions sessions they
// stop by themselves; the system sheet's "tips" row turns them off, or back on for good.
//
// TipGiver is the rules alone, with no app around them, so they can be tested; the app feeds it a
// TipMoment each frame (app/app_help.cpp) and draws what it shows in the status strip.
#pragma once

#include <string>
#include <vector>

#include "ui/rooms/prefs.h"
#include "ui/rooms/studio.h"

namespace nr {

struct Tip {
    const char* id;          // short and fixed: what state.json remembers as seen
    const char* room;        // "any", "sound", "tape", "mix", "notes"
    const char* slider;      // "any", "edit", "play"
    int track;               // 0 any track, 1 a synth track, 2 a drum track, 3 a synth on the keys (not chords)
    const char* text;        // one line, lower case, as the strip shows it
};

extern const Tip kTips[];
extern const int kTipCount;

// What the app knows this frame.
struct TipMoment {
    double now = 0.0;        // seconds
    bool active = false;     // tips are on for this player (tipsActive, and the run allows them)
    bool input = false;      // something was pressed, moved, or flipped this frame
    bool quiet = false;      // nothing recording, no message, nothing open over the room
    RoomId room = RoomId::Sound;
    bool play = false;       // the slider
    bool drums = false;      // the focused track plays pads
    bool chords = false;     // ... or chords (the chord surface)
};

class TipGiver {
public:
    static constexpr double kQuietSeconds = 5.0;   // nothing pressed for this long
    static constexpr double kGapSeconds = 45.0;    // from the end of one tip to the next
    static constexpr double kShowSeconds = 10.0;   // the longest a tip stays
    static constexpr double kFadeSeconds = 0.5;    // and how long it takes to fade at the end

    void update(const TipMoment& m);
    // The tip showing, or nullptr; and how strongly, 0..1 (it fades in and out).
    const Tip* showing() const { return showing_ >= 0 ? &kTips[showing_] : nullptr; }
    float alpha(double now) const;

    // Which tips this player has seen, as state.json keeps it: ids joined by commas.
    void setSeen(const std::string& ids);
    std::string seenText() const;
    // True once, after a tip was shown that had never been seen: state.json should be written.
    bool takeSeenChanged();
    bool seen(int tip) const;
    bool shownThisSession(int tip) const;

    // Whether a tip fits a moment's room, slider, and track.
    static bool fits(const Tip& t, RoomId room, bool play, bool drums, bool chords);

private:
    void end(double now);

    int showing_ = -1;
    double shownAt_ = 0.0;
    double lastInput_ = 0.0;
    double lastEnd_ = -1e9;
    bool started_ = false;
    std::vector<bool> seen_, session_;
    bool seenChanged_ = false;
};

}  // namespace nr
