// SPDX-License-Identifier: GPL-3.0-or-later
// The Brick Pro drawn in the app (wave 9), from the guide's own drawing (guide/brick.json, through
// guide_data.h), in the app's style: thin light lines on the dark screen. The front view, the
// slider and the power key on the right edge, and a strip above it with the four shoulder buttons
// seen from above, as they sit on the back.
//
// Labels stand in a column each side of the body, with a thin line to their control, as the
// guide's map drawings have them: each control's column and the way its line runs round other
// controls come from brick.json ("callout"). A stick's label has a line for each axis, marked with
// an arrow in that axis's colour. The shoulder buttons' labels take the top of the columns.
#pragma once

#include <string>
#include <vector>

#include "gfx/canvas.h"
#include "ui/help/guide_data.h"

namespace nr {

// Where the Brick sits on the canvas.
struct BrickFrame {
    float x = 0.f, y = 0.f;     // the body's top-left corner
    float k = 3.6f;             // pixels per millimetre
    float stripY = 0.f;         // the top of the shoulder strip
    float stripH = 0.f;         // its height

    float px(float mm) const { return x + mm * k; }
    float py(float mm) const { return y + mm * k; }
    float bottom() const { return y + guide::kBrick.body.h * k; }
    float right() const { return x + guide::kBrick.body.w * k; }
};

// The frame for a body `k` pixels a millimetre whose strip starts at `stripTop`, centred on `cx`.
BrickFrame brickFrame(float cx, float stripTop, float k);

// One line of a label. A stick's axis line carries its axis (1 left / right, 2 up / down) and the
// control colour it moves (0..3); other lines have neither.
struct LabelLine {
    std::string text;
    int axis = 0;
    int hue = -1;
};

struct BrickLabel {
    std::string control;          // a brick.json id (a stick for its axes and its press)
    std::vector<LabelLine> lines;
    bool bright = true;           // an essential: drawn brighter
};

struct BrickState {
    std::vector<std::string> labelled;   // controls with a label: drawn brighter
    std::vector<std::string> held;       // controls held down for this layer: filled, with "held"
    bool sliderPlay = false;             // where the slider's knob is drawn
    // Stick axes in their colours (ls-x, ls-y, rs-x, rs-y): bit 0 ls-x ... bit 3 rs-y.
    int axes = 0;
};

// The body, the controls, the slider, and the shoulder strip. The screen is left dark for the
// caller to fill (screenRect() says where).
void drawBrick(Canvas& c, const BrickFrame& f, const BrickState& st);
// Where the screen is drawn.
void screenRect(const BrickFrame& f, float* x, float* y, float* w, float* h);

// Where each label goes: worked out once for a set of labels (placeBrickLabels), then drawn every
// frame without working anything out again (drawBrickLabels).
struct LabelPlace {
    int label = -1;              // its place in the labels it was worked out from
    int column = 0;              // 0 left, 1 right, 2 below the body
    float y = 0.f;               // its first line's middle
    float sx = 0.f, sy = 0.f;    // where its line leaves the control
    float via[2][2] = {};
    int viaCount = 0;
};

// The labels, in two columns: the left one ending at leftX (text right-aligned), the right one
// starting at rightX, both between top and bottom, each line `size` pixels; labels that would
// overlap are spread apart, and a column too full for them is kept within its ends.
std::vector<LabelPlace> placeBrickLabels(const BrickFrame& f, const std::vector<BrickLabel>& labels, float leftX,
                                         float rightX, float top, float bottom, float size);
void drawBrickLabels(Canvas& c, const BrickFrame& f, const std::vector<BrickLabel>& labels,
                     const std::vector<LabelPlace>& places, float leftX, float rightX, float size, float columnW);

}  // namespace nr
