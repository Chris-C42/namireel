// SPDX-License-Identifier: GPL-3.0-or-later
// The sequencer toys' pictures (model/toy.h): the big one in NOTES, which moves with the playhead,
// the strip of the pass beneath it, the small mark a toy clip wears in TAPE, and the shelf they
// are chosen from. Pure drawing from plain structs.
//
// Colour means control. On a toy's first pages the four colours are the picture's own: the four
// rings; or the buoys' hulls (how many), the water (the swell), the arc over the first mast (how
// long a swing), and the chains (how much slower each one is than the last); or the pebbles, the
// plumb line (gravity), the walls, and the arrow round them (how fast they turn). On the page of
// the clip they belong to the strip: its length, its notes' length, what the roll does, and the
// base note.
#pragma once

#include <vector>

#include "gfx/canvas.h"
#include "model/toy.h"

namespace nr {

// What of the picture the four colours change now.
enum class ToyFocus : uint8_t { Shape = 0, Things = 1, Clip = 2 };

struct ToyPicture {
    const Toy* toy = nullptr;
    int32_t pass = 1;                       // ticks
    uint32_t roll = 0;
    double now = 0.0;                       // ticks into the pass
    bool moving = false;                    // the playhead is in the clip
    const std::vector<ToyHit>* hits = nullptr;   // the pass's
    const PebbleTrace* trace = nullptr;     // the pool's pebbles
    const char* names[kToyThings] = {};     // what each thing plays: "G4", "3 closed hat"
    const char* base = "";                  // the base note; "" on a drum track
    ToyFocus focus = ToyFocus::Shape;
    int first = 0;                          // Things: the thing blue has; the next three follow
    int page = 0;                           // the ring: 0 hits, 1 turns
    bool second = false;                    // the second row is showing
    int touched = -1;                       // the colour being moved
};

void drawToy(Canvas& c, const ToyPicture& p);

// The toy's mark, about 2r across: line work in one colour.
void drawToyMark(Canvas& c, ToyKind kind, float cx, float cy, float r, Color col, float width);

// The three to choose from, `at` lit, over whatever is there.
void drawToyShelf(Canvas& c, int at);

}  // namespace nr
