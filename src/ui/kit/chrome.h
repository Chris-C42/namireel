// SPDX-License-Identifier: GPL-3.0-or-later
// The bands every room shares (DESIGN.md section 4): the status strip, the parameter band, and
// the hint bar. Pure drawing from plain structs, so they can be checked without an app.
#pragma once

#include <string>
#include <vector>

#include "gfx/canvas.h"
#include "ui/theme.h"

namespace nr {
namespace kit {

// ---- status strip (layout::kStatus) ----

struct StatusInfo {
    std::string tape;            // tape name
    int transport = 0;           // 0 stopped, 1 playing, 2 recording
    bool overdub = false;        // recording adds into what is there: a plus by the record light
    double seconds = 0.0;        // tape position
    int bar = 1, beat = 1;       // 1-based
    double bpm = 120.0;
    std::string machine;
    int focus = 0;               // 0-based track
    float load = 0.f;            // render load, 0..1+: the longest callback of the last second or two
    bool overload = false;       // a callback ran late or the output ran dry just now: the figure warns
    float overloadPulse = 0.f;   // 0..1, for its flashing
    std::string flash;           // a short message (undo, saved); empty for none
    float flashAlpha = 0.f;
    std::string busy;            // background work under way ("printing", "saving"); empty for none
    float busyPulse = 0.f;       // 0..1, for the mark beside it
    // A first-day tip (wave 9; ui/help/tips.h): one line in the middle of the strip, where the
    // counter is, at a quiet moment. A message, background work, or the load warning wins over it.
    std::string tip;
    float tipAlpha = 0.f;
};
void drawStatus(Canvas& c, const StatusInfo& s);
// Whether drawStatus shows the tip, and where its line starts (the gull's head goes there).
bool tipShows(const StatusInfo& s);
constexpr float kTipX = 258.f;

// ---- parameter band (layout::kParams) ----

struct CellView {
    bool used = false;
    std::string name;            // lower case; drawn as small capitals
    std::string value;           // formatted; "440 hz" is split into a numeral and a unit
    float norm = 0.f;            // 0..1 for the underline
    bool bipolar = false;        // the underline is drawn from the centre
    bool alt = false;            // second row: dimmed colour
    float glow = 0.f;            // 1 just after a change, falling to 0 over a second
    bool neutral = false;        // drawn without its control colour (nothing to control)
    bool marked = false;         // the cell being edited (the one the D-pad nudges, or one bound to the
                                 // note under the cursor): a rounded outline round its box, in its colour
    // Modulated: a soft band behind the underline shows the range the modulation source sweeps
    // the value over (0..1), and a ring on it where the value is now.
    bool sweep = false;
    float sweepLo = 0.f, sweepHi = 0.f, sweepNow = 0.f;
    // With two sources, the soft band is what both together reach, and each source's own
    // sweep is a firmer strip along it: A's on the upper edge, B's on the lower, B's paler, so
    // the two are told apart. sweepFocus (1 A, 2 B) is the source whose depths are being set:
    // its strip is drawn at full strength. With neither set, the band is drawn as before.
    bool sweepA = false, sweepB = false;
    float aLo = 0.f, aHi = 0.f, bLo = 0.f, bHi = 0.f;
    int sweepFocus = 0;
    bool recording = false;      // a hand is recording a move of it: a red dot before its name
};
// rowMark: 0 when the page has one row; 1 when it has two and the main row is showing; 2 when
// the second row is showing. With two rows the band wears a pair of numbered marks at its top
// right, the showing one filled, and the second row also gets a bright line along the top.
void drawParamBand(Canvas& c, const CellView cells[4], int rowMark = 0);

// ---- hint bar (layout::kHints) ----

struct HintKey {
    enum Kind : uint8_t { Cap = 0, Dpad = 1, Face = 2, Stick = 3 };
    Kind kind = Cap;
    std::string name;            // Cap: the key's name
    int bits = 0;                // Dpad: arms; Face: buttons (see draw.h)
    float dx = 0.f, dy = 0.f;    // Stick: direction
};

struct Hint {
    HintKey keys[2];
    int keyCount = 0;
    std::string caption;         // what a press does
    std::string held;            // what holding it for half a second does instead; empty when nothing
    bool lit = false;            // the key is held now
};

Hint capHint(const char* key, const char* caption, bool lit = false);
// A key whose tap and hold differ: "B  COPY (ring) LIFT". The small ring stands for the hold,
// as the ring that fills while holding does (ui/kit/hold.h).
Hint holdHint(const char* key, const char* tap, const char* held, bool lit = false);
Hint capHint2(const char* key1, const char* key2, const char* caption, bool lit = false);
Hint dpadHint(int arms, const char* caption, bool lit = false);
Hint faceHint(int buttons, const char* caption, bool lit = false);
Hint stickHint(float dx, float dy, const char* caption, bool lit = false);

// The PLAY surface: both clusters with the note each button plays.
struct PlayKeys {
    std::string names[8];        // keys in play order: Down, Left, Up, Right, B, Y, X, A
    bool held[8] = {};
    // The chord lane's chord at the playhead (wave 12): 1 a note of it, 2 its root. Shown as a
    // filled cap, the root's with a bolder edge.
    uint8_t mark[8] = {};
    std::string shiftName = "oct";   // what L1 / R1 move: "oct" or "bank"
    std::string shiftText = "0";     // where it stands: "+1", "2"
    bool sustain = false;
};

// Draws the hints left to right (dropping any that do not fit), the play surface when `keys`
// is given, and the EDIT / PLAY tag at the right.
void drawHints(Canvas& c, const std::vector<Hint>& hints, bool play, const PlayKeys* keys);

}  // namespace kit
}  // namespace nr
