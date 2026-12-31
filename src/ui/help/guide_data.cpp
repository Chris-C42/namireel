// SPDX-License-Identifier: GPL-3.0-or-later
// Written by guide/app_export.py from guide/brick.json, guide/maps.json, and guide/gull.py. Do not edit:
// change those files and run `python3 guide/app_export.py`. The tables' shape is guide_data.h.
#include "ui/help/guide_data.h"

namespace nr {
namespace guide {

// ---- brick.json ----

namespace {

const Control kControls[] = {
    // id, name, view, shape, cx, cy, r, capR, x, w, h, len, out, dir, of, mark, letter, colour, axisX, axisY,
    // unused, side, viaCount, via
    {"up", "Up", View::Front, Shape::DpadArm, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, "up", "", Mark::None, "", "", "", "", false, Side::Left, 0, {{0.0f, 0.0f}, {0.0f, 0.0f}}},
    {"down", "Down", View::Front, Shape::DpadArm, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, "down", "", Mark::None, "", "", "", "", false, Side::Left, 0, {{0.0f, 0.0f}, {0.0f, 0.0f}}},
    {"left", "Left", View::Front, Shape::DpadArm, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, "left", "", Mark::None, "", "", "", "", false, Side::Left, 0, {{0.0f, 0.0f}, {0.0f, 0.0f}}},
    {"right", "Right", View::Front, Shape::DpadArm, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, "right", "", Mark::None, "", "", "", "", false, Side::Left, 1, {{26.4f, 95.0f}, {0.0f, 0.0f}}},
    {"x", "X", View::Front, Shape::Circle, 69.45f, 74.05f, 3.55f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, "", "", Mark::Letter, "X", "green", "", "", false, Side::Right, 0, {{0.0f, 0.0f}, {0.0f, 0.0f}}},
    {"y", "Y", View::Front, Shape::Circle, 61.85f, 81.65f, 3.55f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, "", "", Mark::Letter, "Y", "blue", "", "", false, Side::Right, 1, {{61.85f, 95.3f}, {0.0f, 0.0f}}},
    {"a", "A", View::Front, Shape::Circle, 77.05f, 81.65f, 3.55f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, "", "", Mark::Letter, "A", "orange", "", "", false, Side::Right, 0, {{0.0f, 0.0f}, {0.0f, 0.0f}}},
    {"b", "B", View::Front, Shape::Circle, 69.45f, 89.25f, 3.55f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, "", "", Mark::Letter, "B", "white", "", "", false, Side::Right, 0, {{0.0f, 0.0f}, {0.0f, 0.0f}}},
    {"f1", "F1", View::Front, Shape::Pill, 37.1f, 73.45f, 0.0f, 0.0f, 0.0f, 7.4f, 2.0f, 0.0f, 0.0f, "", "", Mark::None, "", "", "", "", false, Side::Left, 1, {{37.1f, 68.6f}, {0.0f, 0.0f}}},
    {"f2", "F2", View::Front, Shape::Pill, 49.5f, 73.45f, 0.0f, 0.0f, 0.0f, 7.4f, 2.0f, 0.0f, 0.0f, "", "", Mark::None, "", "", "", "", false, Side::Right, 1, {{49.5f, 68.6f}, {0.0f, 0.0f}}},
    {"ls", "left stick", View::Front, Shape::Stick, 24.9f, 105.65f, 7.7f, 6.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, "", "", Mark::None, "", "", "blue", "green", false, Side::Left, 0, {{0.0f, 0.0f}, {0.0f, 0.0f}}},
    {"rs", "right stick", View::Front, Shape::Stick, 61.7f, 105.65f, 7.7f, 6.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, "", "", Mark::None, "", "", "white", "orange", false, Side::Right, 0, {{0.0f, 0.0f}, {0.0f, 0.0f}}},
    {"l3", "L3", View::Front, Shape::StickPress, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, "", "ls", Mark::None, "", "", "", "", false, Side::None, 0, {{0.0f, 0.0f}, {0.0f, 0.0f}}},
    {"r3", "R3", View::Front, Shape::StickPress, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, "", "rs", Mark::None, "", "", "", "", false, Side::None, 0, {{0.0f, 0.0f}, {0.0f, 0.0f}}},
    {"menu", "Menu", View::Front, Shape::Circle, 33.2f, 122.7f, 2.4f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, "", "", Mark::Dots, "", "", "", "", false, Side::Left, 1, {{33.2f, 127.4f}, {0.0f, 0.0f}}},
    {"select", "Select", View::Front, Shape::Circle, 43.3f, 122.7f, 2.4f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, "", "", Mark::Square, "", "", "", "", false, Side::Bottom, 0, {{0.0f, 0.0f}, {0.0f, 0.0f}}},
    {"start", "Start", View::Front, Shape::Circle, 53.4f, 122.7f, 2.4f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, "", "", Mark::Triangle, "", "", "", "", false, Side::Right, 1, {{53.4f, 127.4f}, {0.0f, 0.0f}}},
    {"slider", "slider", View::SideRight, Shape::Slider, 0.0f, 23.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 10.0f, 1.3f, "", "", Mark::None, "", "", "", "", false, Side::Right, 0, {{0.0f, 0.0f}, {0.0f, 0.0f}}},
    {"power", "power", View::SideRight, Shape::SideKey, 0.0f, 39.6f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 6.0f, 1.0f, "", "", Mark::None, "", "", "", "", true, Side::Right, 0, {{0.0f, 0.0f}, {0.0f, 0.0f}}},
    {"l1", "L1", View::Shoulders, Shape::Shoulder, 0.0f, 0.0f, 0.0f, 0.0f, 0.5f, 18.3f, 0.0f, 0.0f, 0.0f, "", "", Mark::Letter, "L1", "", "", "", false, Side::None, 0, {{0.0f, 0.0f}, {0.0f, 0.0f}}},
    {"l2", "L2", View::Shoulders, Shape::Shoulder, 0.0f, 0.0f, 0.0f, 0.0f, 19.2f, 11.9f, 0.0f, 0.0f, 0.0f, "", "", Mark::Letter, "L2", "", "", "", false, Side::None, 0, {{0.0f, 0.0f}, {0.0f, 0.0f}}},
    {"usb2", "USB-C", View::Shoulders, Shape::PortBlock, 0.0f, 0.0f, 0.0f, 0.0f, 31.4f, 23.8f, 0.0f, 0.0f, 0.0f, "", "", Mark::None, "", "", "", "", true, Side::None, 0, {{0.0f, 0.0f}, {0.0f, 0.0f}}},
    {"r2", "R2", View::Shoulders, Shape::Shoulder, 0.0f, 0.0f, 0.0f, 0.0f, 55.5f, 11.9f, 0.0f, 0.0f, 0.0f, "", "", Mark::Letter, "R2", "", "", "", false, Side::None, 0, {{0.0f, 0.0f}, {0.0f, 0.0f}}},
    {"r1", "R1", View::Shoulders, Shape::Shoulder, 0.0f, 0.0f, 0.0f, 0.0f, 67.8f, 18.3f, 0.0f, 0.0f, 0.0f, "", "", Mark::Letter, "R1", "", "", "", false, Side::None, 0, {{0.0f, 0.0f}, {0.0f, 0.0f}}},
};

}  // namespace

const Brick kBrick = {
    {86.6f, 129.9f, 2.5f, 5.0f},
    {1.5f, 1.0f, 83.6f, 65.4f, 1.5f}, {3.8f, 3.6f, 79.0f, 59.3f, 0.0f}, {3.2f, 70.6f, 6.7f, 2.5f, 0.8f},
    {{14.7f, 122.3f, {6, 7}, 1.45f, 1.2f, 0.38f}, {71.9f, 122.3f, {6, 7}, 1.45f, 1.2f, 0.38f}},
    {17.15f, 81.65f, 20.7f, 7.7f, 1.3f},
    {86.6f, 12.0f, 24.8f},
    kControls, 24,
};

// ---- maps.json ----

namespace {

const Entry kalways_base[] = {
    {"start", "play / stop", true, ""},
    {"f1", "record", true, ""},
    {"f2", "undo", true, ""},
    {"menu", "tap: sheet, hold: rooms", true, ""},
    {"slider", "PLAY up, EDIT down", true, ""},
    {"select", "shift", false, "held"},
    {"l2", "EDIT: borrow PLAY", false, "held"},
    {"r2", "PLAY: borrow EDIT", false, "held"},
};
const Entry kalways_menu[] = {
    {"up", "SOUND", true, ""},
    {"right", "TAPE", true, ""},
    {"down", "MIX", true, ""},
    {"left", "NOTES", true, ""},
    {"l1", "track before", true, ""},
    {"r1", "track after", true, ""},
    {"ls", "flick: rooms", false, ""},
    {"rs", "flick: rooms", false, ""},
};
const Entry kalways_select[] = {
    {"f1", "record, other mode", false, ""},
    {"f2", "redo", true, ""},
    {"start", "hold 1 s: quit", false, "hold"},
};
const Entry ksound_edit[] = {
    {"ls-x", "blue", true, ""},
    {"ls-y", "green", true, ""},
    {"rs-x", "white", true, ""},
    {"rs-y", "orange", true, ""},
    {"l1", "page before", true, ""},
    {"r1", "page after", true, ""},
    {"r2", "row 2", true, "tap"},
    {"l2", "borrow PLAY", true, "held"},
    {"left", "nudge -1", false, ""},
    {"right", "nudge +1", false, ""},
    {"up", "nudge +10", false, ""},
    {"down", "nudge -10", false, ""},
    {"y", "touch blue", false, ""},
    {"x", "touch green", false, ""},
    {"b", "touch white", false, ""},
    {"a", "touch orange", false, ""},
    {"l3", "depth A", false, "tap"},
    {"r3", "depth B", false, "tap"},
    {"select", "hold: pick list", true, "held"},
};
const Entry ksound_select[] = {
    {"up", "module: up the list", true, ""},
    {"down", "module: down the list", true, ""},
    {"left", "patch before", false, ""},
    {"right", "patch after", false, ""},
    {"y", "reset blue", false, ""},
    {"x", "reset green", false, ""},
    {"b", "reset white", false, ""},
    {"a", "reset orange", false, ""},
    {"r1", "roll the page", true, ""},
    {"l1", "back a roll", false, ""},
    {"f2", "redo", false, ""},
};
const Entry ksound_patch[] = {
    {"up", "highlight up", true, ""},
    {"down", "highlight down", true, ""},
    {"left", "filter", true, ""},
    {"right", "filter", false, ""},
    {"a", "load", true, ""},
    {"x", "save as new", false, ""},
    {"b", "hold: delete", false, "hold"},
    {"l2", "try it", false, "held"},
    {"rs-x", "slot", false, ""},
    {"select", "hold: slots", true, "held"},
};
const Entry ksound_patch_select[] = {
    {"up", "slot before", true, ""},
    {"down", "slot after", true, ""},
    {"a", "keep in slot", true, ""},
    {"b", "hold: empty it", false, "hold"},
    {"x", "rename patch", false, ""},
    {"y", "to the top", false, ""},
    {"left", "patch before", false, ""},
    {"right", "patch after", false, ""},
    {"f2", "redo", false, ""},
};
const Entry ktape_edit[] = {
    {"ls-x", "position", true, ""},
    {"ls-y", "loop length", true, ""},
    {"rs-x", "speed", false, ""},
    {"rs-y", "click", false, ""},
    {"left", "step back", false, ""},
    {"right", "step on", false, ""},
    {"up", "track above", true, ""},
    {"down", "track below", true, ""},
    {"l1", "bar back", true, ""},
    {"r1", "bar on", true, ""},
    {"a", "loop on / off", true, ""},
    {"b", "copy, hold: lift", true, ""},
    {"x", "split, hold: print", false, ""},
    {"y", "copy", false, ""},
    {"l3", "to the start", true, ""},
    {"r3", "speed 1.00", false, ""},
    {"r2", "row 2", false, "held"},
    {"l2", "borrow PLAY", false, "held"},
    {"select", "hold + move: select", true, "held"},
};
const Entry ktape_r2[] = {
    {"ls-x", "tempo", true, ""},
    {"ls-y", "loop start", false, ""},
    {"rs-x", "zoom", true, ""},
    {"rs-y", "snap", false, ""},
    {"a", "toy: re-roll", false, ""},
    {"x", "toy: vary", false, ""},
    {"y", "toy, hold: to notes", false, "hold"},
};
const Entry ktape_select[] = {
    {"y", "drop, hold: over", true, ""},
    {"x", "join, hold: bounce", false, ""},
    {"a", "marker, hold: delete", false, ""},
    {"b", "sample it", false, ""},
    {"l1", "marker before", false, ""},
    {"r1", "marker after", false, ""},
    {"l3", "loop: 2 bars", false, ""},
    {"r3", "click off", false, ""},
    {"r2", "clip: follow chords", false, "held"},
    {"up", "stretch up", false, ""},
    {"down", "stretch down", true, ""},
    {"f1", "punch, other mode", false, ""},
};
const Entry ktape_lane[] = {
    {"ls-x", "position", false, ""},
    {"ls-y", "which chord", true, ""},
    {"rs-x", "length", true, ""},
    {"rs-y", "click", false, ""},
    {"left", "step back", false, ""},
    {"right", "step on", true, ""},
    {"up", "chord lane", false, ""},
    {"down", "to track 1", true, ""},
    {"a", "place / clock", true, ""},
    {"b", "copy, hold: lift", true, ""},
    {"x", "split", false, ""},
    {"y", "copy", false, ""},
};
const Entry ktape_clip[] = {
    {"ls-x", "follow chords", true, ""},
    {"ls-y", "written on", true, ""},
};
const Entry ktape_clock[] = {
    {"ls-x", "voice 1", true, ""},
    {"ls-y", "voice 2", true, ""},
    {"rs-x", "voice 3", true, ""},
    {"rs-y", "voice 4", true, ""},
    {"left", "chord before", true, ""},
    {"right", "chord after", true, ""},
    {"up", "colour + up: octave", false, ""},
    {"down", "octave down", false, ""},
    {"a", "hear it", true, ""},
    {"y", "duplicate", true, ""},
    {"b", "done", true, ""},
    {"x", "voice 2", false, ""},
    {"select", "+ colour: back", false, "held"},
};
const Entry kmix_edit[] = {
    {"ls-x", "blue: level", true, ""},
    {"ls-y", "green: level", true, ""},
    {"rs-x", "white: level", true, ""},
    {"rs-y", "orange: level", true, ""},
    {"y", "mute blue", true, "tap"},
    {"x", "mute green", false, "tap"},
    {"b", "mute white", false, "tap"},
    {"a", "mute orange", false, "tap"},
    {"left", "track before", false, ""},
    {"right", "track after", false, ""},
    {"up", "section before", true, ""},
    {"down", "section after", true, ""},
    {"l1", "page before", false, ""},
    {"r1", "page after", true, ""},
    {"r2", "row 2", true, "held"},
    {"l2", "borrow PLAY", false, "held"},
};
const Entry kmix_r2[] = {
    {"ls-x", "blue: pan", true, ""},
    {"ls-y", "green: pan", false, ""},
    {"rs-x", "white: pan", false, ""},
    {"rs-y", "orange: pan", false, ""},
};
const Entry kmix_select[] = {
    {"y", "solo blue", true, ""},
    {"x", "solo green", false, ""},
    {"b", "solo white", false, ""},
    {"a", "solo orange", false, ""},
    {"up", "effect before", false, ""},
    {"down", "effect after", false, ""},
};
const Entry knotes_edit[] = {
    {"ls-x", "time", true, ""},
    {"ls-y", "pitch / pad", true, ""},
    {"rs-x", "length", true, ""},
    {"rs-y", "velocity", true, ""},
    {"left", "step back", false, ""},
    {"right", "step on", true, ""},
    {"up", "row up", true, ""},
    {"down", "row down", false, ""},
    {"a", "note, hold: drag", true, ""},
    {"b", "delete", true, ""},
    {"x", "quantize", false, ""},
    {"y", "copy", false, ""},
    {"l1", "bar back", false, ""},
    {"r1", "bar on", false, ""},
    {"l3", "lock mode", false, "tap"},
    {"r3", "moves", false, "tap"},
    {"r2", "view row", true, "held"},
    {"l2", "borrow PLAY", false, "held"},
    {"select", "hold + move: select", false, "held"},
};
const Entry knotes_r2[] = {
    {"ls-x", "position / step", false, ""},
    {"ls-y", "rows", false, ""},
    {"rs-x", "grid / steps", true, ""},
    {"rs-y", "bars / repeats", true, ""},
};
const Entry knotes_select[] = {
    {"a", "new pattern", true, ""},
    {"x", "toys / select clip", true, ""},
    {"y", "paste", true, ""},
    {"r2", "clip: follow chords", false, "held"},
    {"b", "hold: delete clip", false, "hold"},
    {"l1", "clip before", false, ""},
    {"r1", "clip after", false, ""},
};
const Entry knotes_clip[] = {
    {"ls-x", "follow chords", true, ""},
    {"ls-y", "written on", true, ""},
};
const Entry knotes_moves[] = {
    {"ls-x", "time", true, ""},
    {"ls-y", "height", true, ""},
    {"rs-x", "which move", true, ""},
    {"rs-y", "bend", true, ""},
    {"left", "step back", false, ""},
    {"right", "step on", true, ""},
    {"up", "higher", false, ""},
    {"down", "lower", false, ""},
    {"a", "point, hold: drag", true, ""},
    {"x", "hold: draw", true, "held"},
    {"b", "delete", true, ""},
    {"y", "copy", false, ""},
    {"l1", "page before", false, ""},
    {"r1", "page after", true, ""},
    {"r3", "back to notes", true, "tap"},
    {"l3", "lock mode", false, "tap"},
};
const Entry knotes_moves_select[] = {
    {"right", "select", true, ""},
    {"x", "select all", false, ""},
    {"y", "paste", true, ""},
    {"b", "hold: clear move", false, "hold"},
    {"l1", "move before", false, ""},
    {"r1", "move after", true, ""},
};
const Entry knotes_toy[] = {
    {"ls-x", "blue", true, ""},
    {"ls-y", "green", true, ""},
    {"rs-x", "white", true, ""},
    {"rs-y", "orange", true, ""},
    {"left", "step down", false, ""},
    {"right", "step up", false, ""},
    {"up", "ten up", false, ""},
    {"down", "ten down", false, ""},
    {"a", "re-roll", true, ""},
    {"x", "vary", true, ""},
    {"l1", "page before", false, ""},
    {"r1", "page after", true, ""},
    {"r2", "row 2", true, "held"},
    {"r3", "moves", false, "tap"},
    {"select", "more", true, "held"},
};
const Entry knotes_toy_r2[] = {
    {"ls-x", "blue, row 2", true, ""},
    {"ls-y", "green, row 2", false, ""},
    {"rs-x", "white, row 2", false, ""},
    {"rs-y", "orange, row 2", true, ""},
};
const Entry knotes_toy_select[] = {
    {"a", "hold: to notes", true, "hold"},
    {"b", "hold: delete toy", false, "hold"},
    {"left", "leave, before", false, ""},
    {"right", "leave, after", true, ""},
    {"l1", "clip before", false, ""},
    {"r1", "clip after", false, ""},
};
const Entry knotes_play[] = {
    {"down", "key 1", true, ""},
    {"a", "key 8", false, ""},
    {"ls-x", "rest", true, ""},
    {"l2", "tie", true, ""},
    {"l1", "octave down", false, ""},
    {"r1", "octave up", false, ""},
    {"r2", "borrow EDIT", false, "held"},
};
const Entry ksheet_open[] = {
    {"up", "row up", true, ""},
    {"down", "row down", true, ""},
    {"left", "value -", true, ""},
    {"right", "value +", true, ""},
    {"l1", "tempo -10", false, ""},
    {"r1", "tempo +10", false, ""},
    {"a", "run it", true, ""},
    {"b", "close", true, ""},
};
const Entry kplay_keys[] = {
    {"down", "1", true, ""},
    {"left", "2", false, ""},
    {"up", "3", false, ""},
    {"right", "4", false, ""},
    {"b", "5", false, ""},
    {"y", "6", false, ""},
    {"x", "7", false, ""},
    {"a", "8", true, ""},
    {"l1", "octave down", true, ""},
    {"r1", "octave up", true, ""},
    {"l2", "sustain", false, "held"},
    {"r2", "borrow EDIT", false, "held"},
    {"ls-x", "pitch bend", true, ""},
    {"ls-y", "modulation", false, ""},
    {"rs-x", "blue offset", false, ""},
    {"rs-y", "green offset", false, ""},
    {"select", "hold: perform", true, "held"},
};
const Entry kplay_keys_select[] = {
    {"down", "slot 1", true, ""},
    {"left", "slot 2", false, ""},
    {"up", "slot 3", false, ""},
    {"right", "slot 4", false, ""},
    {"b", "slot 5", false, ""},
    {"y", "slot 6", false, ""},
    {"x", "slot 7", false, ""},
    {"a", "slot 8", true, ""},
    {"ls-x", "strum", false, ""},
    {"ls-y", "speed", false, ""},
    {"rs-x", "slop", false, ""},
    {"rs-y", "octave", false, ""},
    {"l1", "chords", false, ""},
    {"l2", "arpeggio", false, ""},
    {"r2", "tap: phrase, lane", false, ""},
};
const Entry kplay_pads[] = {
    {"down", "pad 1", true, ""},
    {"left", "pad 2", false, ""},
    {"up", "pad 3", false, ""},
    {"right", "pad 4", false, ""},
    {"b", "pad 5", false, ""},
    {"y", "pad 6", false, ""},
    {"x", "pad 7", false, ""},
    {"a", "pad 8", false, ""},
    {"l1", "pads 1-8", false, ""},
    {"r1", "pads 9-16", true, ""},
    {"select", "hold: slots", false, "held"},
};
const Entry kplay_pads_select[] = {
    {"down", "slot 1", true, ""},
    {"left", "slot 2", false, ""},
    {"up", "slot 3", false, ""},
    {"right", "slot 4", false, ""},
    {"b", "slot 5", false, ""},
    {"y", "slot 6", false, ""},
    {"x", "slot 7", false, ""},
    {"a", "slot 8", true, ""},
    {"f2", "redo", false, ""},
};
const Entry kplay_chords[] = {
    {"down", "I", true, ""},
    {"left", "ii", false, ""},
    {"up", "iii", false, ""},
    {"right", "IV", false, ""},
    {"b", "V", false, ""},
    {"y", "vi", false, ""},
    {"x", "vii", false, ""},
    {"a", "I up", false, ""},
    {"rs", "bend (D-pad chords)", true, ""},
    {"ls", "bend (face chords)", false, ""},
    {"l1", "add 6", false, ""},
    {"r1", "add 7", false, ""},
    {"l2", "add maj7", false, ""},
    {"r2", "add 9", false, ""},
    {"l3", "voicing down", false, ""},
    {"r3", "voicing up", false, ""},
};
const Entry kplay_chords_select[] = {
    {"left", "list back", false, ""},
    {"right", "list on", false, ""},
    {"down", "sound it", false, ""},
    {"up", "list, hold: clock", true, ""},
    {"a", "keep", true, ""},
    {"x", "replace", false, ""},
    {"b", "hold: delete", false, "hold"},
    {"y", "latch", false, ""},
    {"l1", "keys", false, ""},
    {"l2", "arpeggio", false, ""},
    {"r2", "+ button: slots", false, "held"},
    {"l3", "octave down", false, ""},
    {"r3", "octave up", false, ""},
};

const Layer kLayers_always[] = {
    {"base", "Nothing held", "In every room", "any", {"", ""}, 0, "", kalways_base, 8},
    {"menu", "[Menu] held", "[Menu] held: rooms and tracks", "any", {"menu", ""}, 1, "A compass shows while Menu is held. Once it has shown, letting go without a direction opens nothing; a quick tap of Menu is the system sheet.", kalways_menu, 8},
    {"select", "[Select] held", "[Select] held", "any", {"select", ""}, 1, "", kalways_select, 3},
};
const Layer kLayers_sound[] = {
    {"edit", "EDIT", "SOUND, slider at EDIT", "edit", {"", ""}, 0, "", ksound_edit, 19},
    {"select", "[Select] held", "SOUND, [Select] held", "edit", {"select", ""}, 1, "After 0.4 s the pick list shows the modules that fit the page's slot, the one in it marked.", ksound_select, 11},
    {"patch", "PATCH page", "SOUND, the PATCH page", "edit", {"", ""}, 0, "The last page. A patch is the whole track sound: instrument, both effects, both sources, and the octave.", ksound_patch, 10},
    {"patch-select", "PATCH page, [Select] held", "SOUND, the PATCH page, [Select] held", "edit", {"select", ""}, 1, "The track's eight quick slots, in place of the patch's details. At PLAY, Select + a button plays with them.", ksound_patch_select, 9},
};
const Layer kLayers_tape[] = {
    {"edit", "EDIT", "TAPE, slider at EDIT", "edit", {"", ""}, 0, "With no selection, an edit acts on the piece under the playhead on the focused track. Anything that takes work off the tape wants a hold.", ktape_edit, 19},
    {"r2", "[R2] held", "TAPE, [R2] held", "edit", {"r2", ""}, 1, "", ktape_r2, 7},
    {"select", "[Select] held", "TAPE, [Select] held", "edit", {"select", ""}, 1, "", ktape_select, 12},
    {"lane", "Chord lane", "TAPE, on the chord lane ([Up] from track 1)", "edit", {"", ""}, 0, "The row above the first track holds the song's chords. Clips that follow them move with them.", ktape_lane, 12},
    {"clip", "[Select] + [R2] held", "TAPE, [Select] and [R2] held: the clips' settings", "edit", {"select", "r2"}, 2, "They go to every clip the selection covers, or to the one under the playhead. Drum clips do not follow.", ktape_clip, 2},
    {"clock", "Clock face", "The clock face: one chord, four hands", "edit", {"", ""}, 0, "Opened by [A] on a lane chord, or [Select] + [Up] held on the chords. The rings are the chord before.", ktape_clock, 13},
};
const Layer kLayers_mix[] = {
    {"edit", "EDIT", "MIX, slider at EDIT", "edit", {"", ""}, 0, "", kmix_edit, 16},
    {"r2", "[R2] held", "MIX, [R2] held", "edit", {"r2", ""}, 1, "", kmix_r2, 4},
    {"select", "[Select] held", "MIX, [Select] held", "edit", {"select", ""}, 1, "", kmix_select, 6},
};
const Layer kLayers_notes[] = {
    {"edit", "EDIT", "NOTES, slider at EDIT", "edit", {"", ""}, 0, "", knotes_edit, 19},
    {"r2", "[R2] held", "NOTES, [R2] held: the view", "edit", {"r2", ""}, 1, "On a pattern the row is its shape instead: step length, rows, the number of steps, and how many times it repeats.", knotes_r2, 4},
    {"select", "[Select] held", "NOTES, [Select] held", "edit", {"select", ""}, 1, "", knotes_select, 7},
    {"clip", "[Select] + [R2] held", "NOTES, [Select] and [R2] held: the clip's settings", "edit", {"select", "r2"}, 2, "For the clip under the cursor. The lane's chords stand over the notes, and a thin line shows where a note sounds when a chord moves it.", knotes_clip, 2},
    {"moves", "Moves ([R3])", "NOTES, the moves ([R3] tapped)", "edit", {"", ""}, 0, "A move is a curve for one parameter of the track's sound, kept in the clip. [F1] records them from the sticks in SOUND; here they are drawn and changed.", knotes_moves, 16},
    {"moves-select", "Moves, [Select] held", "NOTES, the moves, [Select] held", "edit", {"select", ""}, 1, "", knotes_moves_select, 6},
    {"toy", "On a toy", "NOTES, on a toy clip", "edit", {"", ""}, 0, "A ring, the bell buoys, or a rock pool: a clip that makes its own notes. Its picture takes the place of the notes, and the four colours are a page of it.", knotes_toy, 15},
    {"toy-r2", "On a toy, [R2] held", "NOTES, on a toy clip, [R2] held", "edit", {"r2", ""}, 1, "The second row of the page showing: on the first page a ring's steps, or the pebbles' bounce; on the last, the clip's length.", knotes_toy_r2, 4},
    {"toy-select", "On a toy, [Select] held", "NOTES, on a toy clip, [Select] held", "edit", {"select", ""}, 1, "", knotes_toy_select, 6},
    {"play", "PLAY: step entry", "NOTES, slider at PLAY, tape stopped", "play", {"", ""}, 0, "The keys (or pads) write what they play at the cursor and step on. With the tape running they just play.", knotes_play, 7},
};
const Layer kLayers_sheet[] = {
    {"open", "The sheet open", "The system sheet open", "any", {"", ""}, 0, "Every tape value changed while the sheet is open is one undo step when it closes. The player's settings are not undo steps; they are kept for next time.", ksheet_open, 8},
};
const Layer kLayers_play[] = {
    {"keys", "Keys", "PLAY: keys", "play", {"", ""}, 0, "The eight buttons are the scale's degrees, the eighth an octave up. This is the default layout, clockwise; the system sheet has three more. With a chord on the chord lane, the keys that are in it are filled.", kplay_keys, 17},
    {"keys-select", "Keys, [Select] held", "PLAY: keys, [Select] held", "play", {"select", ""}, 1, "The track's eight patch slots, kept with the tape. The sticks set the perform page.", kplay_keys_select, 15},
    {"pads", "Pads", "PLAY: pads (a drum track)", "play", {"", ""}, 0, "On a drum module the eight buttons are pads, whatever the note layout.", kplay_pads, 11},
    {"pads-select", "Pads, [Select] held", "PLAY: pads, [Select] held", "play", {"select", ""}, 1, "The track's eight patch slots, kept with the tape: whole drum sounds to switch between.", kplay_pads_select, 9},
    {"chords", "Chords", "PLAY: chords", "play", {"", ""}, 0, "Switched on with Select + L1 or R1. The buttons are the key's eight chords; the hint bar names each one as it would sound.", kplay_chords, 16},
    {"chords-select", "Chords, [Select] held", "PLAY: chords, [Select] held", "play", {"select", ""}, 1, "The progression list: chords kept in order, to play back one per press in list mode.", kplay_chords_select, 13},
};

}  // namespace

const Map kMaps[] = {
    {"always", "always", "Always", kLayers_always, 3},
    {"sound", "sound", "SOUND", kLayers_sound, 4},
    {"tape", "tape", "TAPE", kLayers_tape, 6},
    {"mix", "mix", "MIX", kLayers_mix, 3},
    {"notes", "notes", "NOTES", kLayers_notes, 10},
    {"sheet", "sheet", "System sheet", kLayers_sheet, 1},
    {"play", "play", "PLAY", kLayers_play, 6},
};
const int kMapCount = 7;

// ---- gull.py ----

namespace {

const PathOp kGull_stand_0[] = {
    {'M', {20.0f, 58.0f, 0.0f, 0.0f, 0.0f, 0.0f}},
    {'C', {26.0f, 44.0f, 46.0f, 38.0f, 62.0f, 40.0f}},
    {'C', {70.0f, 41.0f, 74.0f, 46.0f, 72.0f, 54.0f}},
    {'C', {70.0f, 64.0f, 56.0f, 70.0f, 42.0f, 70.0f}},
    {'C', {32.0f, 70.0f, 24.0f, 66.0f, 14.0f, 66.0f}},
    {'L', {22.0f, 61.0f, 0.0f, 0.0f, 0.0f, 0.0f}},
    {'Z', {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f}},
};
const PathOp kGull_stand_1[] = {
    {'M', {14.0f, 66.0f, 0.0f, 0.0f, 0.0f, 0.0f}},
    {'L', {22.0f, 61.0f, 0.0f, 0.0f, 0.0f, 0.0f}},
    {'L', {21.0f, 66.0f, 0.0f, 0.0f, 0.0f, 0.0f}},
    {'Z', {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f}},
};
const PathOp kGull_stand_4[] = {
    {'M', {67.0f, 28.4f, 0.0f, 0.0f, 0.0f, 0.0f}},
    {'L', {74.0f, 29.6f, 0.0f, 0.0f, 0.0f, 0.0f}},
};
const PathOp kGull_stand_5[] = {
    {'M', {78.0f, 34.0f, 0.0f, 0.0f, 0.0f, 0.0f}},
    {'L', {93.0f, 36.5f, 0.0f, 0.0f, 0.0f, 0.0f}},
    {'L', {78.5f, 39.0f, 0.0f, 0.0f, 0.0f, 0.0f}},
    {'Z', {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f}},
};
const PathOp kGull_stand_6[] = {
    {'M', {88.0f, 37.2f, 0.0f, 0.0f, 0.0f, 0.0f}},
    {'L', {88.6f, 38.6f, 0.0f, 0.0f, 0.0f, 0.0f}},
};
const PathOp kGull_stand_7[] = {
    {'M', {64.0f, 47.0f, 0.0f, 0.0f, 0.0f, 0.0f}},
    {'C', {52.0f, 43.0f, 34.0f, 46.0f, 10.0f, 57.0f}},
    {'C', {28.0f, 61.0f, 48.0f, 61.0f, 61.0f, 56.0f}},
    {'Z', {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f}},
};
const PathOp kGull_stand_8[] = {
    {'M', {10.0f, 57.0f, 0.0f, 0.0f, 0.0f, 0.0f}},
    {'L', {22.0f, 55.2f, 0.0f, 0.0f, 0.0f, 0.0f}},
    {'L', {19.0f, 59.4f, 0.0f, 0.0f, 0.0f, 0.0f}},
    {'Z', {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f}},
};
const PathOp kGull_stand_9[] = {
    {'M', {40.0f, 51.0f, 0.0f, 0.0f, 0.0f, 0.0f}},
    {'C', {46.0f, 50.0f, 52.0f, 50.0f, 57.0f, 51.0f}},
};
const PathOp kGull_stand_10[] = {
    {'M', {44.0f, 70.0f, 0.0f, 0.0f, 0.0f, 0.0f}},
    {'L', {42.0f, 84.0f, 0.0f, 0.0f, 0.0f, 0.0f}},
    {'M', {52.0f, 69.0f, 0.0f, 0.0f, 0.0f, 0.0f}},
    {'L', {53.0f, 84.0f, 0.0f, 0.0f, 0.0f, 0.0f}},
};
const PathOp kGull_stand_11[] = {
    {'M', {37.0f, 85.0f, 0.0f, 0.0f, 0.0f, 0.0f}},
    {'L', {46.0f, 85.0f, 0.0f, 0.0f, 0.0f, 0.0f}},
    {'M', {49.0f, 85.0f, 0.0f, 0.0f, 0.0f, 0.0f}},
    {'L', {58.0f, 85.0f, 0.0f, 0.0f, 0.0f, 0.0f}},
};
const GullPart kGullParts_stand[] = {
    {false, 0.0f, 0.0f, 0.0f, kGull_stand_0, 7, Paint::Belly, Paint::Ink, 2.6f},
    {false, 0.0f, 0.0f, 0.0f, kGull_stand_1, 4, Paint::Ink, Paint::Ink, 1.6f},
    {true, 68.0f, 34.0f, 11.0f, nullptr, 0, Paint::Belly, Paint::Ink, 2.6f},
    {true, 71.0f, 32.0f, 1.9f, nullptr, 0, Paint::Ink, Paint::None, 0.0f},
    {false, 0.0f, 0.0f, 0.0f, kGull_stand_4, 2, Paint::None, Paint::Ink, 2.0f},
    {false, 0.0f, 0.0f, 0.0f, kGull_stand_5, 4, Paint::Belly, Paint::Ink, 2.0f},
    {false, 0.0f, 0.0f, 0.0f, kGull_stand_6, 2, Paint::None, Paint::Ink, 2.0f},
    {false, 0.0f, 0.0f, 0.0f, kGull_stand_7, 4, Paint::Wing, Paint::Ink, 2.6f},
    {false, 0.0f, 0.0f, 0.0f, kGull_stand_8, 4, Paint::Ink, Paint::Ink, 1.6f},
    {false, 0.0f, 0.0f, 0.0f, kGull_stand_9, 2, Paint::None, Paint::Ink, 2.0f},
    {false, 0.0f, 0.0f, 0.0f, kGull_stand_10, 4, Paint::None, Paint::Ink, 2.6f},
    {false, 0.0f, 0.0f, 0.0f, kGull_stand_11, 4, Paint::None, Paint::Ink, 2.6f},
};
const PathOp kGull_point_0[] = {
    {'M', {20.0f, 58.0f, 0.0f, 0.0f, 0.0f, 0.0f}},
    {'C', {26.0f, 44.0f, 46.0f, 38.0f, 62.0f, 40.0f}},
    {'C', {70.0f, 41.0f, 74.0f, 46.0f, 72.0f, 54.0f}},
    {'C', {70.0f, 64.0f, 56.0f, 70.0f, 42.0f, 70.0f}},
    {'C', {32.0f, 70.0f, 24.0f, 66.0f, 14.0f, 66.0f}},
    {'L', {22.0f, 61.0f, 0.0f, 0.0f, 0.0f, 0.0f}},
    {'Z', {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f}},
};
const PathOp kGull_point_1[] = {
    {'M', {14.0f, 66.0f, 0.0f, 0.0f, 0.0f, 0.0f}},
    {'L', {22.0f, 61.0f, 0.0f, 0.0f, 0.0f, 0.0f}},
    {'L', {21.0f, 66.0f, 0.0f, 0.0f, 0.0f, 0.0f}},
    {'Z', {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f}},
};
const PathOp kGull_point_4[] = {
    {'M', {67.0f, 28.4f, 0.0f, 0.0f, 0.0f, 0.0f}},
    {'L', {74.0f, 29.6f, 0.0f, 0.0f, 0.0f, 0.0f}},
};
const PathOp kGull_point_5[] = {
    {'M', {78.0f, 35.0f, 0.0f, 0.0f, 0.0f, 0.0f}},
    {'L', {92.0f, 33.0f, 0.0f, 0.0f, 0.0f, 0.0f}},
    {'L', {80.0f, 37.0f, 0.0f, 0.0f, 0.0f, 0.0f}},
    {'Z', {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f}},
};
const PathOp kGull_point_6[] = {
    {'M', {79.0f, 38.0f, 0.0f, 0.0f, 0.0f, 0.0f}},
    {'L', {90.0f, 40.0f, 0.0f, 0.0f, 0.0f, 0.0f}},
    {'L', {79.0f, 40.5f, 0.0f, 0.0f, 0.0f, 0.0f}},
};
const PathOp kGull_point_7[] = {
    {'M', {44.0f, 54.0f, 0.0f, 0.0f, 0.0f, 0.0f}},
    {'C', {56.0f, 50.0f, 76.0f, 50.0f, 97.0f, 54.0f}},
    {'C', {80.0f, 58.0f, 62.0f, 62.0f, 46.0f, 62.0f}},
    {'Z', {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f}},
};
const PathOp kGull_point_8[] = {
    {'M', {97.0f, 54.0f, 0.0f, 0.0f, 0.0f, 0.0f}},
    {'L', {90.0f, 51.5f, 0.0f, 0.0f, 0.0f, 0.0f}},
    {'M', {97.0f, 54.0f, 0.0f, 0.0f, 0.0f, 0.0f}},
    {'L', {90.0f, 57.0f, 0.0f, 0.0f, 0.0f, 0.0f}},
};
const PathOp kGull_point_9[] = {
    {'M', {30.0f, 58.0f, 0.0f, 0.0f, 0.0f, 0.0f}},
    {'C', {26.0f, 60.0f, 20.0f, 62.0f, 12.0f, 62.0f}},
};
const PathOp kGull_point_10[] = {
    {'M', {44.0f, 70.0f, 0.0f, 0.0f, 0.0f, 0.0f}},
    {'L', {42.0f, 84.0f, 0.0f, 0.0f, 0.0f, 0.0f}},
    {'M', {52.0f, 69.0f, 0.0f, 0.0f, 0.0f, 0.0f}},
    {'L', {53.0f, 84.0f, 0.0f, 0.0f, 0.0f, 0.0f}},
};
const PathOp kGull_point_11[] = {
    {'M', {37.0f, 85.0f, 0.0f, 0.0f, 0.0f, 0.0f}},
    {'L', {46.0f, 85.0f, 0.0f, 0.0f, 0.0f, 0.0f}},
    {'M', {49.0f, 85.0f, 0.0f, 0.0f, 0.0f, 0.0f}},
    {'L', {58.0f, 85.0f, 0.0f, 0.0f, 0.0f, 0.0f}},
};
const GullPart kGullParts_point[] = {
    {false, 0.0f, 0.0f, 0.0f, kGull_point_0, 7, Paint::Belly, Paint::Ink, 2.6f},
    {false, 0.0f, 0.0f, 0.0f, kGull_point_1, 4, Paint::Ink, Paint::Ink, 1.6f},
    {true, 68.0f, 34.0f, 11.0f, nullptr, 0, Paint::Belly, Paint::Ink, 2.6f},
    {true, 71.0f, 32.0f, 1.9f, nullptr, 0, Paint::Ink, Paint::None, 0.0f},
    {false, 0.0f, 0.0f, 0.0f, kGull_point_4, 2, Paint::None, Paint::Ink, 2.0f},
    {false, 0.0f, 0.0f, 0.0f, kGull_point_5, 4, Paint::Belly, Paint::Ink, 2.0f},
    {false, 0.0f, 0.0f, 0.0f, kGull_point_6, 3, Paint::None, Paint::Ink, 2.0f},
    {false, 0.0f, 0.0f, 0.0f, kGull_point_7, 4, Paint::Wing, Paint::Ink, 2.6f},
    {false, 0.0f, 0.0f, 0.0f, kGull_point_8, 4, Paint::None, Paint::Ink, 2.0f},
    {false, 0.0f, 0.0f, 0.0f, kGull_point_9, 2, Paint::None, Paint::Ink, 2.0f},
    {false, 0.0f, 0.0f, 0.0f, kGull_point_10, 4, Paint::None, Paint::Ink, 2.6f},
    {false, 0.0f, 0.0f, 0.0f, kGull_point_11, 4, Paint::None, Paint::Ink, 2.6f},
};
const PathOp kGull_fly_0[] = {
    {'M', {6.0f, 46.0f, 0.0f, 0.0f, 0.0f, 0.0f}},
    {'C', {18.0f, 30.0f, 32.0f, 28.0f, 44.0f, 44.0f}},
    {'C', {48.0f, 40.0f, 52.0f, 40.0f, 56.0f, 44.0f}},
    {'C', {68.0f, 28.0f, 82.0f, 30.0f, 94.0f, 46.0f}},
};
const PathOp kGull_fly_1[] = {
    {'M', {44.0f, 44.0f, 0.0f, 0.0f, 0.0f, 0.0f}},
    {'C', {46.0f, 52.0f, 54.0f, 52.0f, 56.0f, 44.0f}},
};
const PathOp kGull_fly_2[] = {
    {'M', {6.0f, 46.0f, 0.0f, 0.0f, 0.0f, 0.0f}},
    {'L', {12.0f, 43.0f, 0.0f, 0.0f, 0.0f, 0.0f}},
    {'M', {94.0f, 46.0f, 0.0f, 0.0f, 0.0f, 0.0f}},
    {'L', {88.0f, 43.0f, 0.0f, 0.0f, 0.0f, 0.0f}},
};
const GullPart kGullParts_fly[] = {
    {false, 0.0f, 0.0f, 0.0f, kGull_fly_0, 4, Paint::None, Paint::Ink, 2.6f},
    {false, 0.0f, 0.0f, 0.0f, kGull_fly_1, 2, Paint::Belly, Paint::Ink, 2.0f},
    {false, 0.0f, 0.0f, 0.0f, kGull_fly_2, 4, Paint::None, Paint::Ink, 2.6f},
};
const PathOp kGull_head_2[] = {
    {'M', {41.0f, 37.0f, 0.0f, 0.0f, 0.0f, 0.0f}},
    {'L', {57.0f, 40.0f, 0.0f, 0.0f, 0.0f, 0.0f}},
};
const PathOp kGull_head_3[] = {
    {'M', {66.0f, 50.0f, 0.0f, 0.0f, 0.0f, 0.0f}},
    {'L', {97.0f, 55.0f, 0.0f, 0.0f, 0.0f, 0.0f}},
    {'L', {67.0f, 61.0f, 0.0f, 0.0f, 0.0f, 0.0f}},
    {'Z', {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f}},
};
const PathOp kGull_head_4[] = {
    {'M', {88.0f, 57.0f, 0.0f, 0.0f, 0.0f, 0.0f}},
    {'L', {89.0f, 60.0f, 0.0f, 0.0f, 0.0f, 0.0f}},
};
const GullPart kGullParts_head[] = {
    {true, 44.0f, 52.0f, 24.0f, nullptr, 0, Paint::Belly, Paint::Ink, 4.0f},
    {true, 50.0f, 46.0f, 4.0f, nullptr, 0, Paint::Ink, Paint::None, 0.0f},
    {false, 0.0f, 0.0f, 0.0f, kGull_head_2, 2, Paint::None, Paint::Ink, 3.6f},
    {false, 0.0f, 0.0f, 0.0f, kGull_head_3, 4, Paint::Belly, Paint::Ink, 3.4f},
    {false, 0.0f, 0.0f, 0.0f, kGull_head_4, 2, Paint::None, Paint::Ink, 3.4f},
};

}  // namespace

const GullPose kGullPoses[] = {
    {"stand", kGullParts_stand, 12},
    {"point", kGullParts_point, 12},
    {"fly", kGullParts_fly, 3},
    {"head", kGullParts_head, 5},
};
const int kGullPoseCount = 4;

}  // namespace guide
}  // namespace nr
