# SPDX-License-Identifier: GPL-3.0-or-later
"""Exports the guide's data for the app: src/ui/help/guide_data.cpp.

The app draws its controls card from the same Brick (brick.json) and the same control maps
(maps.json) as this guide, and its welcome card from the same gull (gull.py). The files here are
the one source of truth; the app gets them as tables compiled in, so it reads nothing at run time
and the Brick Pro build needs no Python.

    python3 guide/app_export.py            write src/ui/help/guide_data.cpp
    python3 guide/app_export.py --check    exit 1 if the checked-in file differs from a fresh export

The app's tests run --check (ctest "guide_export"), and tests/ui/test_guide_data.cpp compares the
JSON files with the tables field by field, so a change here that was not exported fails the build's
tests. The tables' shape is src/ui/help/guide_data.h. Standard library only.
"""

import argparse
import json
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
OUT = os.path.join(ROOT, "src", "ui", "help", "guide_data.cpp")
POSES = ("stand", "point", "fly", "head")

sys.dont_write_bytecode = True   # no __pycache__ left in guide/
sys.path.insert(0, HERE)
import gull  # noqa: E402  (the guide's own module, beside this file)


def cstr(s):
    """A C++ string literal; bytes outside ASCII as octal escapes, so a following digit is safe."""
    out = ['"']
    for b in (s or "").encode("utf-8"):
        ch = chr(b)
        if ch in '"\\':
            out.append("\\" + ch)
        elif 32 <= b < 127:
            out.append(ch)
        else:
            out.append("\\%03o" % b)
    out.append('"')
    return "".join(out)


def num(v):
    """A float literal: as short as it can be and still read back the same."""
    v = float(v)
    s = "%.6g" % v
    if "e" in s:
        s = repr(v)
    if "." not in s and "e" not in s:
        s += ".0"
    return s + "f"


def boolean(v):
    return "true" if v else "false"


# ---- the Brick ----------------------------------------------------------------------------

SHAPES = {"dpad-arm": "DpadArm", "circle": "Circle", "pill": "Pill", "stick": "Stick", "stick-press": "StickPress",
          "slider": "Slider", "side-key": "SideKey", "shoulder": "Shoulder", "port-block": "PortBlock"}
VIEWS = {"front": "Front", "side-right": "SideRight", "shoulders": "Shoulders"}
SIDES = {None: "None", "left": "Left", "right": "Right", "bottom": "Bottom"}


def mark_of(c):
    m = c.get("mark")
    if m in (None, "none"):
        return "Mark::None", ""
    if m in ("square", "triangle", "dots"):
        return "Mark::" + m.capitalize(), ""
    return "Mark::Letter", m


def control_row(c):
    co = c.get("callout") or {}
    via = co.get("via", [])
    if len(via) > 2:
        raise SystemExit("app_export: %s: a label's line may run through two points at most" % c["id"])
    mark, letter = mark_of(c)
    axes = c.get("axes", {})
    pts = ["{%s, %s}" % (num(p[0]), num(p[1])) for p in via] + ["{0.0f, 0.0f}"] * (2 - len(via))
    fields = [
        cstr(c["id"]), cstr(c["name"]), "View::" + VIEWS[c["view"]], "Shape::" + SHAPES[c["shape"]],
        num(c.get("cx", 0)), num(c.get("cy", 0)), num(c.get("r", 0)), num(c.get("cap_r", 0)),
        num(c.get("x", 0)), num(c.get("w", 0)), num(c.get("h", 0)),
        num(c.get("len", 0)), num(c.get("out", 0)),
        cstr(c.get("dir", "")), cstr(c.get("of", "")),
        mark, cstr(letter), cstr(c.get("colour", "")), cstr(axes.get("x", "")), cstr(axes.get("y", "")),
        boolean(c.get("unused", False)), "Side::" + SIDES[co.get("side")], str(len(via)),
        "{%s}" % ", ".join(pts),
    ]
    return "    {%s}," % ", ".join(fields)


def brick_part(spec):
    b, g, s, bd, d, sv = spec["body"], spec["glass"], spec["screen"], spec["badge"], spec["dpad"], spec["shoulder_view"]
    if len(spec["grilles"]) != 2:
        raise SystemExit("app_export: the app draws two grilles")
    lines = ["const Control kControls[] = {",
             "    // id, name, view, shape, cx, cy, r, capR, x, w, h, len, out, dir, of, mark, letter, colour, axisX, axisY,",
             "    // unused, side, viaCount, via"]
    lines += [control_row(c) for c in spec["controls"]]
    lines.append("};")
    lines.append("")

    def box(o):
        return "{%s, %s, %s, %s, %s}" % (num(o["x"]), num(o["y"]), num(o["w"]), num(o["h"]), num(o.get("r", 0)))

    def grille(o):
        return "{%s, %s, {%d, %d}, %s, %s, %s}" % (num(o["cx"]), num(o["cy"]), o["rows"][0], o["rows"][1], num(o["pitch"]),
                                                    num(o["row_gap"]), num(o["dot_r"]))

    lines.append("}  // namespace")
    lines.append("")
    lines.append("const Brick kBrick = {")
    lines.append("    {%s, %s, %s, %s}," % (num(b["w"]), num(b["h"]), num(b["r_top"]), num(b["r_bottom"])))
    lines.append("    %s, %s, %s," % (box(g), box(dict(s, r=0)), box(bd)))
    lines.append("    {%s, %s}," % (grille(spec["grilles"][0]), grille(spec["grilles"][1])))
    lines.append("    {%s, %s, %s, %s, %s}," % (num(d["cx"]), num(d["cy"]), num(d["span"]), num(d["arm"]), num(d["r"])))
    lines.append("    {%s, %s, %s}," % (num(sv["w"]), num(sv["front_depth"]), num(sv["depth"])))
    lines.append("    kControls, %d," % len(spec["controls"]))
    lines.append("};")
    return lines


# ---- the maps -----------------------------------------------------------------------------

def maps_part(maps, control_ids):
    lines = []
    layer_tables = []
    for m in maps["maps"]:
        for li, layer in enumerate(m["layers"]):
            name = "k%s_%s" % (ident(m["id"]), ident(layer["id"]))
            rows = []
            for e in layer["entries"]:
                c = e["control"]
                if c not in control_ids and c not in ("ls-x", "ls-y", "rs-x", "rs-y"):
                    raise SystemExit("app_export: maps.json, %s/%s: no control %r in brick.json" % (m["id"], layer["id"], c))
                rows.append("    {%s, %s, %s, %s}," % (cstr(c), cstr(e["label"]), boolean(e.get("essential", False)),
                                                    cstr(e.get("how", ""))))
            lines.append("const Entry %s[] = {" % name)
            lines += rows
            lines.append("};")
            layer_tables.append((m, li, layer, name))
    lines.append("")
    for m in maps["maps"]:
        lines.append("const Layer kLayers_%s[] = {" % ident(m["id"]))
        for mm, li, layer, name in layer_tables:
            if mm is not m:
                continue
            held = list(layer.get("held", []))
            if len(held) > 2:
                raise SystemExit("app_export: %s/%s: two held buttons at most" % (m["id"], layer["id"]))
            for h in held:
                if h not in control_ids:
                    raise SystemExit("app_export: %s/%s: no control %r to hold" % (m["id"], layer["id"], h))
            hs = [cstr(h) for h in held] + ['""'] * (2 - len(held))
            lines.append("    {%s, %s, %s, %s, {%s}, %d, %s, %s, %d}," % (
                cstr(layer["id"]), cstr(layer.get("tab", "")), cstr(layer.get("title", "")), cstr(layer.get("slider", "any")),
                ", ".join(hs), len(held), cstr(layer.get("note", "")), name, len(layer["entries"])))
        lines.append("};")
    lines.append("")
    lines.append("}  // namespace")
    lines.append("")
    lines.append("const Map kMaps[] = {")
    for m in maps["maps"]:
        lines.append("    {%s, %s, %s, kLayers_%s, %d}," % (cstr(m["id"]), cstr(m.get("room", "")), cstr(m.get("name", "")),
                                                        ident(m["id"]), len(m["layers"])))
    lines.append("};")
    lines.append("const int kMapCount = %d;" % len(maps["maps"]))
    return lines


def ident(s):
    return re.sub(r"[^A-Za-z0-9]", "_", s)


# ---- the gull -----------------------------------------------------------------------------

ELEMENT = re.compile(r"<(path|circle|text)\b([^>]*?)/?>")
ATTR = re.compile(r'([A-Za-z_:][-A-Za-z0-9_:.]*)="([^"]*)"')
NUMBER = re.compile(r"[-+]?(?:\d+\.?\d*|\.\d+)(?:[eE][-+]?\d+)?")
PAINTS = {"NONE": "None", gull.INK.upper(): "Ink", gull.BELLY.upper(): "Belly", gull.WING.upper(): "Wing"}


def attrs(text):
    """An element's attributes; where one is given twice, the first wins, as browsers do."""
    out = {}
    for k, v in ATTR.findall(text):
        out.setdefault(k, v)
    return out


def paint(v):
    key = v.upper() if v else "NONE"
    if key not in PAINTS:
        raise SystemExit("app_export: the gull uses a colour the app does not know: %r" % v)
    return "Paint::" + PAINTS[key]


def path_ops(d):
    """SVG path data to absolute M, L, Q, C, Z."""
    tokens = re.findall(r"[MmLlHhVvCcQqZz]|" + NUMBER.pattern, d)
    ops = []
    i, cmd = 0, None
    x = y = sx = sy = 0.0

    def take(n):
        nonlocal i
        vals = [float(t) for t in tokens[i:i + n]]
        if len(vals) != n or any(t.isalpha() for t in tokens[i:i + n]):
            raise SystemExit("app_export: the gull's path data is not understood: %r" % d)
        i += n
        return vals

    while i < len(tokens):
        t = tokens[i]
        if t.isalpha():
            cmd = t
            i += 1
            if cmd in "Zz":
                ops.append(("Z", []))
                x, y = sx, sy
                continue
        elif cmd is None:
            raise SystemExit("app_export: path data starts with a number: %r" % d)
        rel = cmd.islower()
        c = cmd.upper()
        if c == "M":
            px, py = take(2)
            x, y = (x + px, y + py) if rel else (px, py)
            sx, sy = x, y
            ops.append(("M", [x, y]))
            cmd = "l" if rel else "L"   # further pairs are lines
        elif c == "L":
            px, py = take(2)
            x, y = (x + px, y + py) if rel else (px, py)
            ops.append(("L", [x, y]))
        elif c == "H":
            (px,) = take(1)
            x = x + px if rel else px
            ops.append(("L", [x, y]))
        elif c == "V":
            (py,) = take(1)
            y = y + py if rel else py
            ops.append(("L", [x, y]))
        elif c == "Q":
            v = take(4)
            if rel:
                v = [v[0] + x, v[1] + y, v[2] + x, v[3] + y]
            x, y = v[2], v[3]
            ops.append(("Q", v))
        elif c == "C":
            v = take(6)
            if rel:
                v = [v[0] + x, v[1] + y, v[2] + x, v[3] + y, v[4] + x, v[5] + y]
            x, y = v[4], v[5]
            ops.append(("C", v))
        else:
            raise SystemExit("app_export: the gull's path uses %r, which the app does not draw" % cmd)
    return ops


def gull_part():
    lines = []
    poses = []
    for pose in POSES:
        svg = gull.gull_svg(pose)
        if "<g " in svg or "transform=" in svg:
            raise SystemExit("app_export: the gull's %s pose is turned or moved; the app draws it as it is" % pose)
        parts = []
        for k, (tag, body) in enumerate(ELEMENT.findall(svg)):
            if tag == "text":
                continue
            a = attrs(body)
            fill, stroke = paint(a.get("fill")), paint(a.get("stroke"))
            width = num(a.get("stroke-width", "0") if a.get("stroke") not in (None, "none") else "0")
            if tag == "circle":
                parts.append("    {true, %s, %s, %s, nullptr, 0, %s, %s, %s}," % (
                    num(a["cx"]), num(a["cy"]), num(a["r"]), fill, stroke, width))
                continue
            ops = path_ops(a["d"])
            name = "kGull_%s_%d" % (pose, k)
            lines.append("const PathOp %s[] = {" % name)
            for op, v in ops:
                vals = v + [0.0] * (6 - len(v))
                lines.append("    {'%s', {%s}}," % (op, ", ".join(num(n) for n in vals)))
            lines.append("};")
            parts.append("    {false, 0.0f, 0.0f, 0.0f, %s, %d, %s, %s, %s}," % (name, len(ops), fill, stroke, width))
        lines.append("const GullPart kGullParts_%s[] = {" % pose)
        lines += parts
        lines.append("};")
        poses.append((pose, len(parts)))
    lines.append("")
    lines.append("}  // namespace")
    lines.append("")
    lines.append("const GullPose kGullPoses[] = {")
    for pose, n in poses:
        lines.append("    {%s, kGullParts_%s, %d}," % (cstr(pose), pose, n))
    lines.append("};")
    lines.append("const int kGullPoseCount = %d;" % len(poses))
    return lines


# ---- the file -----------------------------------------------------------------------------

def export():
    with open(os.path.join(HERE, "brick.json"), encoding="utf-8") as f:
        spec = json.load(f)
    with open(os.path.join(HERE, "maps.json"), encoding="utf-8") as f:
        maps = json.load(f)
    ids = {c["id"] for c in spec["controls"]}
    out = [
        "// SPDX-License-Identifier: GPL-3.0-or-later",
        "// Written by guide/app_export.py from guide/brick.json, guide/maps.json, and guide/gull.py. Do not edit:",
        "// change those files and run `python3 guide/app_export.py`. The tables' shape is guide_data.h.",
        '#include "ui/help/guide_data.h"',
        "",
        "namespace nr {",
        "namespace guide {",
        "",
        "// ---- brick.json ----",
        "",
        "namespace {",
        "",
    ]
    out += brick_part(spec)
    out += ["", "// ---- maps.json ----", "", "namespace {", ""]
    out += maps_part(maps, ids)
    out += ["", "// ---- gull.py ----", "", "namespace {", ""]
    out += gull_part()
    out += ["", "}  // namespace guide", "}  // namespace nr", ""]
    return "\n".join(out)


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--check", action="store_true", help="compare with the checked-in file instead of writing it")
    ap.add_argument("--out", default=OUT, help="where to write (default: src/ui/help/guide_data.cpp)")
    args = ap.parse_args()
    text = export()
    if args.check:
        try:
            with open(args.out, encoding="utf-8", newline="") as f:
                have = f.read()
        except OSError:
            have = None
        if have != text:
            print("app_export: %s is not what guide/ holds now: run `python3 guide/app_export.py` and commit it"
                  % os.path.relpath(args.out, ROOT))
            return 1
        print("app_export: %s matches guide/" % os.path.relpath(args.out, ROOT))
        return 0
    with open(args.out, "w", encoding="utf-8", newline="\n") as f:
        f.write(text)
    print("app_export: wrote %s" % os.path.relpath(args.out, ROOT))
    return 0


if __name__ == "__main__":
    sys.exit(main())
