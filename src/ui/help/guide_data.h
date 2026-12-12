// SPDX-License-Identifier: GPL-3.0-or-later
// The guide's data as the app reads it (wave 9): the drawn Brick (guide/brick.json), the control
// maps (guide/maps.json), and the gull's line drawing (guide/gull.py).
//
// The files in guide/ are the one source of truth. guide/app_export.py turns them into tables in
// guide_data.cpp, which is checked in, so the app reads nothing at run time and the device build
// needs no Python. Two tests fail when the two drift apart: tests/ui/test_guide_data.cpp reads the
// JSON files and compares every field here, and the "guide_export" test runs the exporter with
// --check, which compares its output with guide_data.cpp byte for byte. After changing a file in
// guide/, run `python3 guide/app_export.py` and commit the new guide_data.cpp.
//
// Units are millimetres, front view: x from the body's left edge, y down from its top edge.
#pragma once

#include <cstdint>

namespace nr {
namespace guide {

// ---- the Brick (brick.json) ----

enum class View : uint8_t { Front, SideRight, Shoulders };
enum class Shape : uint8_t { DpadArm, Circle, Pill, Stick, StickPress, Slider, SideKey, Shoulder, PortBlock };
enum class Side : uint8_t { None, Left, Right, Bottom };   // where a control's label goes
enum class Mark : uint8_t { None, Letter, Square, Triangle, Dots };

struct Point {
    float x, y;
};

struct Control {
    const char* id;          // "a", "menu", "ls", "l1", ...
    const char* name;        // "A", "Menu", "left stick"
    View view;
    Shape shape;
    // Circle and stick: cx, cy, r (and capR for a stick's cap). Pill: cx, cy, w, h. D-pad arm:
    // dir. Slider and side key: cy, len, out. Shoulder and port block (seen from above): x, w.
    float cx, cy, r, capR;
    float x, w, h;
    float len, out;
    const char* dir;         // a D-pad arm: "up", "down", "left", "right"
    const char* of;          // a stick press: the stick's id
    Mark mark;
    const char* letter;      // Mark::Letter: what is printed on it
    const char* colour;      // a face button's control colour ("green"), or ""
    const char* axisX;       // a stick: the colour of its left / right axis
    const char* axisY;       //          and of its up / down axis
    bool unused;             // the app does not use it (the power key, the second USB port)
    Side side;               // the label's column
    int viaCount;            // points the label's line runs through, round other controls
    Point via[2];
};

struct Body {
    float w, h, rTop, rBottom;
};
struct Box {
    float x, y, w, h, r;
};
struct Grille {
    float cx, cy;
    int rows[2];
    float pitch, rowGap, dotR;
};
struct Dpad {
    float cx, cy, span, arm, r;
};
struct ShoulderView {
    float w, frontDepth, depth;
};

struct Brick {
    Body body;
    Box glass, screen, badge;
    Grille grilles[2];
    Dpad dpad;
    ShoulderView shoulders;
    const Control* controls;
    int controlCount;
};

extern const Brick kBrick;
// The control with this id, or nullptr.
const Control* findControl(const char* id);

// ---- the maps (maps.json) ----

struct Entry {
    const char* control;     // a brick.json id, or a stick's axis: "ls-x", "ls-y", "rs-x", "rs-y"
    const char* label;       // short, for the drawing
    bool essential;          // one of the dozen to know first
    const char* how;         // "tap", "hold", "held", or ""
};

struct Layer {
    const char* id;          // "edit", "select", "r2", "play", "keys", ...
    const char* tab;
    const char* title;
    const char* slider;      // "edit", "play", or "any"
    const char* held[2];     // brick.json ids held for this layer; heldCount of them
    int heldCount;
    const char* note;        // "" when none
    const Entry* entries;
    int entryCount;
};

struct Map {
    const char* id;          // "always", "sound", "tape", "mix", "notes", "sheet", "play"
    const char* room;
    const char* name;
    const Layer* layers;
    int layerCount;
};

extern const Map kMaps[];
extern const int kMapCount;
// The map with this id, or nullptr.
const Map* findMap(const char* id);
// The layer of `map` with this id, or nullptr.
const Layer* findLayer(const Map* map, const char* id);

// ---- the gull (gull.py) ----

// A path as absolute moves, lines, curves, and closes, in the drawing's own 0..100 square.
struct PathOp {
    char op;                 // 'M', 'L', 'Q' (x1 y1 x y), 'C' (x1 y1 x2 y2 x y), 'Z'
    float v[6];
};

// What a part is painted with, by its role in the guide's drawing. The app chooses its own
// colours for each (ui/help/gull.h): the guide draws ink on paper, the app light on dark.
enum class Paint : uint8_t { None, Ink, Belly, Wing };

struct GullPart {
    bool circle;             // a circle (cx, cy, r) instead of a path
    float cx, cy, r;
    const PathOp* ops;
    int opCount;
    Paint fill, stroke;
    float width;             // the stroke's width, in the drawing's units
};

struct GullPose {
    const char* name;        // "stand", "fly", "point", "head"
    const GullPart* parts;
    int partCount;
};

extern const GullPose kGullPoses[];
extern const int kGullPoseCount;
const GullPose* findGullPose(const char* name);

}  // namespace guide
}  // namespace nr
