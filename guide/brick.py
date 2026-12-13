# SPDX-License-Identifier: GPL-3.0-or-later
"""Draws the Brick Pro as SVG from guide/brick.json.

Everything is in millimetres (the SVG's user units). One function, brick_svg(), draws the
front view with an optional screen picture, lit controls, stick arrows, the slider, labels,
and the small top view of the shoulder buttons. Standard library only.
"""

import json
import math
import os
from xml.sax.saxutils import escape

HERE = os.path.dirname(os.path.abspath(__file__))

INK = "#23212E"        # thin dark lines
PAPER = "#FBF8F1"      # the page
BODY = "#FFFEFB"       # the Brick's face
KEY = "#E9E5DE"        # a control at rest
GREY = "#8C8798"       # quiet detail: grilles, the badge, unused keys
LINE = 0.42            # outline width, mm
FINE = 0.28


def load(path=None):
    with open(path or os.path.join(HERE, "brick.json"), encoding="utf-8") as f:
        spec = json.load(f)
    spec["by_id"] = {c["id"]: c for c in spec["controls"]}
    return spec


def colour_of(spec, name):
    """A colour name (blue, green, white, orange, ink) to its value."""
    if name in (None, "", "ink"):
        return INK
    return spec["colours"].get(name, name)


def fmt(v):
    s = "%.2f" % v
    s = s.rstrip("0").rstrip(".")
    return s if s != "-0" else "0"


def text_colour_on(fill):
    """Ink or paper for writing on a filled control."""
    return PAPER if fill == INK else INK


# --- shapes -----------------------------------------------------------------------------

def dpad_arm_rect(spec, d):
    p = spec["dpad"]
    cx, cy, half, a = p["cx"], p["cy"], p["span"] / 2, p["arm"] / 2
    if d == "up":
        return cx - a, cy - half, 2 * a, half - a
    if d == "down":
        return cx - a, cy + a, 2 * a, half - a
    if d == "left":
        return cx - half, cy - a, half - a, 2 * a
    return cx + a, cy - a, half - a, 2 * a


def dpad_path(spec):
    p = spec["dpad"]
    cx, cy, h, a, r = p["cx"], p["cy"], p["span"] / 2, p["arm"] / 2, p["r"]
    # A cross with softly rounded arm ends.
    pts = [
        (cx - a, cy - h), (cx + a, cy - h), (cx + a, cy - a), (cx + h, cy - a), (cx + h, cy + a),
        (cx + a, cy + a), (cx + a, cy + h), (cx - a, cy + h), (cx - a, cy + a), (cx - h, cy + a),
        (cx - h, cy - a), (cx - a, cy - a)]
    # Round only the eight outer corners.
    outer = {0, 1, 3, 4, 6, 7, 9, 10}
    d = []
    n = len(pts)
    for i, (x, y) in enumerate(pts):
        if i in outer:
            px, py = pts[i - 1]
            nx, ny = pts[(i + 1) % n]
            def towards(ax, ay, bx, by, dist):
                L = math.hypot(bx - ax, by - ay)
                return ax + (bx - ax) * dist / L, ay + (by - ay) * dist / L
            x1, y1 = towards(x, y, px, py, r)
            x2, y2 = towards(x, y, nx, ny, r)
            d.append(("L" if d else "M") + "%s %s" % (fmt(x1), fmt(y1)))
            d.append("Q%s %s %s %s" % (fmt(x), fmt(y), fmt(x2), fmt(y2)))
        else:
            d.append(("L" if d else "M") + "%s %s" % (fmt(x), fmt(y)))
    return "".join(d) + "Z"


def body_path(spec):
    b = spec["body"]
    w, h, rt, rb = b["w"], b["h"], b["r_top"], b["r_bottom"]
    return ("M%s 0H%sQ%s 0 %s %sV%sQ%s %s %s %sH%sQ0 %s 0 %sV%sQ0 0 %s 0Z" % (
        fmt(rt), fmt(w - rt), fmt(w), fmt(w), fmt(rt), fmt(h - rb), fmt(w), fmt(h), fmt(w - rb), fmt(h),
        fmt(rb), fmt(h), fmt(h - rb), fmt(rt), fmt(rt)))


def control_centre(spec, c):
    """Where a control's label line starts, and roughly how big it is."""
    s = c["shape"]
    if s == "dpad-arm":
        x, y, w, h = dpad_arm_rect(spec, c["dir"])
        return x + w / 2, y + h / 2, max(w, h) / 2
    if s in ("circle", "stick"):
        return c["cx"], c["cy"], c["r"]
    if s == "pill":
        return c["cx"], c["cy"], c["w"] / 2
    if s == "stick-press":
        o = spec["by_id"][c["of"]]
        return o["cx"], o["cy"], o["cap_r"]
    if s in ("slider", "side-key"):
        return spec["body"]["w"] + c["out"] / 2, c["cy"], c["len"] / 2
    return 0, 0, 0


def rays(cx, cy, r, colour=INK, n=8, length=1.6, gap=0.9, start=0.0, width=0.36, only=None):
    """Short strokes round a lit control. `only` keeps the rays inside an angle range (degrees)."""
    out = []
    for i in range(n):
        ang = start + 360.0 * i / n
        if only and not (only[0] <= ang <= only[1]):
            continue
        a = math.radians(ang)
        x1, y1 = cx + math.cos(a) * (r + gap), cy + math.sin(a) * (r + gap)
        x2, y2 = cx + math.cos(a) * (r + gap + length), cy + math.sin(a) * (r + gap + length)
        out.append('<line x1="%s" y1="%s" x2="%s" y2="%s" stroke="%s" stroke-width="%s" stroke-linecap="round"/>' % (
            fmt(x1), fmt(y1), fmt(x2), fmt(y2), colour, fmt(width)))
    return '<g class="bk-rays">' + "".join(out) + "</g>"


def hold_ring(cx, cy, r, label="hold", side="right", font=1.9):
    """A ring round a control that is held, filling as a hold does, and a small word."""
    rr = r + 1.25
    circ = 2 * math.pi * rr
    out = ['<circle cx="%s" cy="%s" r="%s" fill="none" stroke="%s" stroke-width="0.32" stroke-dasharray="0.7 0.7" opacity="0.55"/>' % (
        fmt(cx), fmt(cy), fmt(rr), INK)]
    out.append('<circle class="bk-holdring" cx="%s" cy="%s" r="%s" fill="none" stroke="%s" stroke-width="0.6" stroke-linecap="round" '
               'stroke-dasharray="%s %s" transform="rotate(-90 %s %s)" style="--len:%s"/>' % (
                   fmt(cx), fmt(cy), fmt(rr), INK, fmt(circ * 0.72), fmt(circ), fmt(cx), fmt(cy), fmt(circ)))
    if label:
        if side == "right":
            tx, anchor = cx + rr + 0.8, "start"
        elif side == "left":
            tx, anchor = cx - rr - 0.8, "end"
        else:
            tx, anchor = cx, "middle"
        ty = {"top": cy - rr - 0.6, "bottom": cy + rr + font * 0.95}.get(side, cy + font * 0.35)
        out.append('<text x="%s" y="%s" font-size="%s" font-weight="600" letter-spacing="0.12" text-anchor="%s" fill="%s" '
                   'class="bk-word">%s</text>' % (fmt(tx), fmt(ty), fmt(font), anchor, INK, escape(label.upper())))
    return "".join(out)


def mark_svg(c, cx, cy, r, fill_text):
    """The print on a cap: a letter, or the icon of Select, Start, Menu."""
    m = c.get("mark", "none")
    if m in ("none", None):
        return ""
    if m == "square":
        s = r * 0.62
        return '<rect x="%s" y="%s" width="%s" height="%s" rx="%s" fill="none" stroke="%s" stroke-width="0.3"/>' % (
            fmt(cx - s / 2), fmt(cy - s / 2), fmt(s), fmt(s), fmt(s * 0.22), fill_text)
    if m == "triangle":
        s = r * 0.42
        return '<path d="M%s %sL%s %sL%s %sZ" fill="%s"/>' % (
            fmt(cx - s * 0.75), fmt(cy - s), fmt(cx + s * 1.0), fmt(cy), fmt(cx - s * 0.75), fmt(cy + s), fill_text)
    if m == "dots":
        # Our own mark for the Menu button: three small dots in a triangle.
        d = r * 0.3
        out = []
        for ang in (-90, 30, 150):
            a = math.radians(ang)
            out.append('<circle cx="%s" cy="%s" r="%s" fill="%s"/>' % (
                fmt(cx + math.cos(a) * d), fmt(cy + math.sin(a) * d), fmt(r * 0.2), fill_text))
        return "".join(out)
    # A letter.
    return '<text x="%s" y="%s" font-size="%s" font-weight="600" text-anchor="middle" fill="%s">%s</text>' % (
        fmt(cx), fmt(cy + r * 0.42), fmt(r * 1.15), fill_text, escape(m))


def arrow(x1, y1, x2, y2, colour, width=0.9, head=1.5, outline=False, cls="bk-arrow"):
    ang = math.atan2(y2 - y1, x2 - x1)
    hx1 = x2 - math.cos(ang - 0.5) * head
    hy1 = y2 - math.sin(ang - 0.5) * head
    hx2 = x2 - math.cos(ang + 0.5) * head
    hy2 = y2 - math.sin(ang + 0.5) * head
    d = "M%s %sL%s %sM%s %sL%s %sL%s %s" % (fmt(x1), fmt(y1), fmt(x2), fmt(y2), fmt(hx1), fmt(hy1), fmt(x2), fmt(y2), fmt(hx2), fmt(hy2))
    out = []
    if outline:
        out.append('<path d="%s" fill="none" stroke="%s" stroke-width="%s" stroke-linecap="round" stroke-linejoin="round"/>' % (
            d, INK, fmt(width + 0.55)))
    out.append('<path d="%s" fill="none" stroke="%s" stroke-width="%s" stroke-linecap="round" stroke-linejoin="round"/>' % (
        d, colour, fmt(width)))
    return '<g class="%s">%s</g>' % (cls, "".join(out))


DIRS = {
    "right": (1, 0), "left": (-1, 0), "up": (0, -1), "down": (0, 1),
    "up-right": (0.7071, -0.7071), "up-left": (-0.7071, -0.7071),
    "down-right": (0.7071, 0.7071), "down-left": (-0.7071, 0.7071),
}


def stick_arrow(spec, stick, direction, flick=False):
    """An arrow out of a stick in its axis colour: what pushing that way moves."""
    c = spec["by_id"][stick]
    dx, dy = DIRS[direction]
    if dy == 0:
        colour = colour_of(spec, c["axes"]["x"])
    elif dx == 0:
        colour = colour_of(spec, c["axes"]["y"])
    else:
        colour = INK
    r0 = c["r"] + 0.8
    r1 = c["r"] + 6.2
    out = arrow(c["cx"] + dx * r0, c["cy"] + dy * r0, c["cx"] + dx * r1, c["cy"] + dy * r1, colour,
                width=1.1, head=1.9, outline=(colour.upper() == spec["colours"]["white"].upper()),
                cls="bk-arrow" + (" bk-flick" if flick else ""))
    # The cap leans the way it is pushed.
    cx, cy = c["cx"] + dx * 1.4, c["cy"] + dy * 1.4
    # --dx/--dy let the flick loop (guide.css) carry the cap from the middle out and back.
    cap = ('<circle class="bk-cap-pushed" cx="%s" cy="%s" r="%s" fill="none" stroke="%s" stroke-width="0.35" stroke-dasharray="0.8 0.6" '
           'style="--dx:%s;--dy:%s"/>') % (fmt(cx), fmt(cy), fmt(c["cap_r"]), INK, fmt(dx), fmt(dy))
    return cap + out


# --- the views --------------------------------------------------------------------------

def front_view(spec, lit, screen, slider, sticks, show_power=True, uid="b"):
    b = spec["body"]
    out = []
    out.append('<path d="%s" fill="%s" stroke="%s" stroke-width="%s"/>' % (body_path(spec), BODY, INK, fmt(LINE)))
    g = spec["glass"]
    out.append('<rect x="%s" y="%s" width="%s" height="%s" rx="%s" fill="%s" stroke="%s" stroke-width="%s"/>' % (
        fmt(g["x"]), fmt(g["y"]), fmt(g["w"]), fmt(g["h"]), fmt(g["r"]), "#2A2833", INK, fmt(FINE)))
    s = spec["screen"]
    if screen:
        href, full = screen if isinstance(screen, tuple) else (screen, None)
        img = '<image href="%s" x="%s" y="%s" width="%s" height="%s" preserveAspectRatio="none"/>' % (
            escape(href, {'"': "&quot;"}), fmt(s["x"]), fmt(s["y"]), fmt(s["w"]), fmt(s["h"]))
        if full:
            img = '<a href="%s" class="bk-zoom" aria-label="the screen, full size">%s</a>' % (escape(full, {'"': "&quot;"}), img)
        out.append(img)
    else:
        out.append('<rect x="%s" y="%s" width="%s" height="%s" fill="%s"/>' % (
            fmt(s["x"]), fmt(s["y"]), fmt(s["w"]), fmt(s["h"]), spec["colours"]["screen_bg"]))
    out.append('<rect x="%s" y="%s" width="%s" height="%s" fill="none" stroke="%s" stroke-width="0.2" opacity="0.6"/>' % (
        fmt(s["x"]), fmt(s["y"]), fmt(s["w"]), fmt(s["h"]), INK))

    # Quiet landmarks: the badge and the two speaker grilles.
    bd = spec["badge"]
    out.append('<rect x="%s" y="%s" width="%s" height="%s" rx="%s" fill="none" stroke="%s" stroke-width="0.22"/>' % (
        fmt(bd["x"]), fmt(bd["y"]), fmt(bd["w"]), fmt(bd["h"]), fmt(bd["r"]), GREY))
    for gr in spec["grilles"]:
        for row, count in enumerate(gr["rows"]):
            y = gr["cy"] + (row - 0.5) * gr["row_gap"]
            for i in range(count):
                x = gr["cx"] + (i - (count - 1) / 2) * gr["pitch"]
                out.append('<circle cx="%s" cy="%s" r="%s" fill="%s"/>' % (fmt(x), fmt(y), fmt(gr["dot_r"]), GREY))

    # The D-pad: the cross, then any lit arm on top.
    out.append('<path d="%s" fill="%s" stroke="%s" stroke-width="%s" stroke-linejoin="round"/>' % (dpad_path(spec), KEY, INK, fmt(LINE)))
    p = spec["dpad"]
    out.append('<circle cx="%s" cy="%s" r="%s" fill="none" stroke="%s" stroke-width="0.25"/>' % (fmt(p["cx"]), fmt(p["cy"]), fmt(p["arm"] * 0.28), GREY))
    for d in ("up", "down", "left", "right"):
        st = lit.get(d)
        x, y, w, h = dpad_arm_rect(spec, d)
        # A small arrowhead on each arm, as moulded.
        ax, ay = x + w / 2, y + h / 2
        dx, dy = DIRS[d]
        tip = 1.0
        tri = "M%s %sL%s %sL%s %sZ" % (
            fmt(ax + dx * tip), fmt(ay + dy * tip),
            fmt(ax - dx * 0.4 + dy * 0.9), fmt(ay - dy * 0.4 + dx * 0.9),
            fmt(ax - dx * 0.4 - dy * 0.9), fmt(ay - dy * 0.4 - dx * 0.9))
        if st:
            fill = colour_of(spec, st.get("colour"))
            inset = 0.0
            out.append('<rect class="bk-lit" x="%s" y="%s" width="%s" height="%s" rx="0.9" fill="%s" stroke="%s" stroke-width="%s"/>' % (
                fmt(x + inset), fmt(y + inset), fmt(w), fmt(h), fill, INK, fmt(LINE)))
            out.append('<path d="%s" fill="%s"/>' % (tri, text_colour_on(fill)))
        else:
            out.append('<path d="%s" fill="%s"/>' % (tri, GREY))

    # Round and pill-shaped controls.
    for c in spec["controls"]:
        if c.get("view") != "front" or c["shape"] not in ("circle", "pill"):
            continue
        st = lit.get(c["id"])
        fill = colour_of(spec, st.get("colour")) if st else KEY
        width = LINE if st else (LINE * 0.85)
        if c["shape"] == "circle":
            out.append('<circle class="%s" cx="%s" cy="%s" r="%s" fill="%s" stroke="%s" stroke-width="%s"/>' % (
                "bk-lit" if st else "bk-key", fmt(c["cx"]), fmt(c["cy"]), fmt(c["r"]), fill, INK, fmt(width)))
        else:
            out.append('<rect class="%s" x="%s" y="%s" width="%s" height="%s" rx="%s" fill="%s" stroke="%s" stroke-width="%s"/>' % (
                "bk-lit" if st else "bk-key", fmt(c["cx"] - c["w"] / 2), fmt(c["cy"] - c["h"] / 2), fmt(c["w"]), fmt(c["h"]),
                fmt(c["h"] / 2), fill, INK, fmt(width)))
        r = c.get("r", c.get("h", 2) / 2)
        out.append(mark_svg(c, c["cx"], c["cy"], r, text_colour_on(fill) if st else INK))

    # The sticks: a grey ring with the cap in it.
    for sid in ("ls", "rs"):
        c = spec["by_id"][sid]
        press = lit.get("l3" if sid == "ls" else "r3")
        st = lit.get(sid)
        out.append('<circle cx="%s" cy="%s" r="%s" fill="%s" stroke="%s" stroke-width="%s"/>' % (
            fmt(c["cx"]), fmt(c["cy"]), fmt(c["r"]), KEY, INK, fmt(LINE * 0.85)))
        cap_fill = colour_of(spec, press.get("colour")) if press else (colour_of(spec, st.get("colour")) if st and st.get("colour") else BODY)
        out.append('<circle class="%s" cx="%s" cy="%s" r="%s" fill="%s" stroke="%s" stroke-width="%s"/>' % (
            "bk-lit" if press else "bk-cap", fmt(c["cx"]), fmt(c["cy"]), fmt(c["cap_r"]), cap_fill, INK, fmt(LINE)))
        # The four small direction marks on the cap.
        mark = text_colour_on(cap_fill) if press else GREY
        for dx, dy in ((0, -1), (0, 1), (-1, 0), (1, 0)):
            mx, my = c["cx"] + dx * c["cap_r"] * 0.72, c["cy"] + dy * c["cap_r"] * 0.72
            out.append('<path d="M%s %sL%s %sL%s %sZ" fill="%s"/>' % (
                fmt(mx + dx * 0.45), fmt(my + dy * 0.45),
                fmt(mx - dx * 0.2 + dy * 0.4), fmt(my - dy * 0.2 + dx * 0.4),
                fmt(mx - dx * 0.2 - dy * 0.4), fmt(my - dy * 0.2 - dx * 0.4), mark))

    # Side keys on the right edge: the slider, and the power key under it.
    for c in spec["controls"]:
        if c.get("view") != "side-right":
            continue
        if c.get("unused") and not show_power:
            continue
        x0 = b["w"]
        y0 = c["cy"] - c["len"] / 2
        st = lit.get(c["id"])
        if c["shape"] == "slider":
            fill = colour_of(spec, st.get("colour")) if st else KEY
            out.append('<rect class="%s" x="%s" y="%s" width="%s" height="%s" rx="0.6" fill="%s" stroke="%s" stroke-width="%s"/>' % (
                "bk-lit" if st else "bk-key", fmt(x0 - 0.2), fmt(y0), fmt(c["out"] + 0.2), fmt(c["len"]), fill, INK, fmt(LINE * 0.85)))
            if slider in ("play", "edit"):
                ky = y0 + 0.6 if slider == "play" else y0 + c["len"] / 2 + 0.2
                out.append('<rect class="bk-knob bk-knob-%s" x="%s" y="%s" width="%s" height="%s" rx="0.5" fill="%s"/>' % (
                    slider, fmt(x0 + 0.15), fmt(ky), fmt(c["out"] + 0.55), fmt(c["len"] / 2 - 0.8), INK if not st else text_colour_on(fill)))
        else:
            out.append('<rect x="%s" y="%s" width="%s" height="%s" rx="0.6" fill="none" stroke="%s" stroke-width="0.3"/>' % (
                fmt(x0 - 0.2), fmt(y0), fmt(c["out"] + 0.2), fmt(c["len"]), GREY))

    # Lit decorations last, so they sit over everything.
    for cid, st in lit.items():
        c = spec["by_id"].get(cid)
        if not c or c.get("view") not in ("front", "side-right"):
            continue
        cx, cy, r = control_centre(spec, c)
        how = st.get("how", "tap")
        if c["shape"] in ("circle", "pill", "dpad-arm", "stick-press"):
            hr = r + 2.4
            if c["shape"] == "dpad-arm":
                hr = r + 1.2
            out.insert(1, '<circle class="bk-halo" cx="%s" cy="%s" r="%s" fill="%s" opacity="0.13"/>' % (fmt(cx), fmt(cy), fmt(hr), INK))
        if c["shape"] == "dpad-arm":
            x, y, w, h = dpad_arm_rect(spec, c["dir"])
            dx, dy = DIRS[c["dir"]]
            tipx, tipy = cx + dx * (max(w, h) / 2), cy + dy * (max(w, h) / 2)
            base = math.degrees(math.atan2(dy, dx))
            if how in ("hold", "held"):
                out.append(hold_ring(cx, cy, max(w, h) / 2 + 0.2, st.get("word", "hold"),
                                     side="left" if c["dir"] in ("left", "up", "down") else "right"))
            else:
                out.append(rays(tipx - dx * 0.2, tipy - dy * 0.2, 0.2, n=5, start=base - 60, length=1.4, gap=0.9,
                                only=None))
            continue
        if c["shape"] == "stick-press":
            o = spec["by_id"][c["of"]]
            out.append(rays(o["cx"], o["cy"], o["r"], n=12, length=1.2, gap=0.7))
            if how in ("hold", "held"):
                out.append(hold_ring(o["cx"], o["cy"], o["r"], st.get("word", "hold"), side="left" if cid == "l3" else "right"))
            else:
                word = st.get("word", "click")
                out.append('<text x="%s" y="%s" font-size="1.9" font-weight="600" letter-spacing="0.12" text-anchor="middle" fill="%s" class="bk-word">%s</text>' % (
                    fmt(o["cx"]), fmt(o["cy"] + o["r"] + 3.6), INK, escape(word.upper())))
            continue
        if c["shape"] == "stick":
            continue
        if c["shape"] in ("slider", "side-key"):
            out.append(rays(cx + 0.6, cy, c["len"] / 2, n=6, start=-60, length=1.3, gap=0.6, only=(-61, 61)))
            continue
        if how in ("hold", "held"):
            side = "left" if cx < spec["body"]["w"] / 2 else "right"
            if c["shape"] == "pill":
                side = "top"
            elif abs(cx - spec["body"]["w"] / 2) < 1.0:
                side = "bottom"   # Select, between Menu and Start: a word either side would run into them
            out.append(hold_ring(cx, cy, r, st.get("word", "hold"), side=side))
        else:
            n = 8 if c["shape"] == "circle" else 6
            if c["shape"] == "pill":
                out.append(rays(cx, cy, r, n=6, start=-150, length=1.2, gap=0.5, only=(-151, -29)))
            else:
                out.append(rays(cx, cy, r, n=n, length=1.3 if r < 3 else 1.6, gap=0.7))

    for sid, d in (sticks or {}).items():
        dirs = d if isinstance(d, (list, tuple)) else [d]
        for one in dirs:
            flick = False
            if one.startswith("flick-"):
                one, flick = one[6:], True
            out.append(stick_arrow(spec, sid, one, flick))
    return "".join(out)


def shoulder_view(spec, lit, y0):
    """The top view: the thin part behind the screen in front, the shoulder row on the step behind it."""
    v = spec["shoulder_view"]
    w, fd, dep = v["w"], v["front_depth"], v["depth"]
    out = []
    top = y0
    # The step (back, thick part) is the upper band; the screen's top edge is the lower band.
    out.append('<rect x="0" y="%s" width="%s" height="%s" rx="2.2" fill="%s" stroke="%s" stroke-width="%s"/>' % (
        fmt(top), fmt(w), fmt(dep), BODY, INK, fmt(LINE)))
    out.append('<line x1="0.6" y1="%s" x2="%s" y2="%s" stroke="%s" stroke-width="%s"/>' % (
        fmt(top + dep - fd), fmt(w - 0.6), fmt(top + dep - fd), INK, fmt(FINE)))
    # The light bar along the screen part's top edge.
    out.append('<rect x="%s" y="%s" width="%s" height="1.0" rx="0.5" fill="none" stroke="%s" stroke-width="0.22"/>' % (
        fmt(w * 0.3), fmt(top + dep - fd / 2 - 0.5), fmt(w * 0.4), GREY))
    by = top + 1.6
    bh = dep - fd - 3.0
    for c in spec["controls"]:
        if c.get("view") != "shoulders":
            continue
        st = lit.get(c["id"])
        if c["shape"] == "port-block":
            out.append('<rect x="%s" y="%s" width="%s" height="%s" rx="0.8" fill="none" stroke="%s" stroke-width="0.25"/>' % (
                fmt(c["x"] + 0.3), fmt(by + 1.0), fmt(c["w"] - 0.6), fmt(bh - 1.0), GREY))
            out.append('<rect x="%s" y="%s" width="9" height="2.6" rx="1.3" fill="none" stroke="%s" stroke-width="0.25"/>' % (
                fmt(c["x"] + c["w"] / 2 - 4.5), fmt(by + bh / 2 - 0.8), GREY))
            continue
        fill = colour_of(spec, st.get("colour")) if st else KEY
        out.append('<rect class="%s" x="%s" y="%s" width="%s" height="%s" rx="1.0" fill="%s" stroke="%s" stroke-width="%s"/>' % (
            "bk-lit" if st else "bk-key", fmt(c["x"]), fmt(by), fmt(c["w"]), fmt(bh), fill, INK, fmt(LINE if st else LINE * 0.85)))
        out.append('<text x="%s" y="%s" font-size="2.6" font-weight="600" text-anchor="middle" fill="%s">%s</text>' % (
            fmt(c["x"] + c["w"] / 2), fmt(by + bh / 2 + 0.95), text_colour_on(fill) if st else INK, escape(c["mark"])))
        if st:
            cx = c["x"] + c["w"] / 2
            how = st.get("how", "tap")
            if how in ("hold", "held"):
                word = st.get("word", "hold").upper()
                out.append('<text x="%s" y="%s" font-size="1.9" font-weight="600" letter-spacing="0.12" text-anchor="middle" fill="%s" class="bk-word">%s</text>' % (
                    fmt(cx), fmt(by - 1.2), INK, escape(word)))
                out.append('<rect x="%s" y="%s" width="%s" height="%s" rx="1.6" fill="none" stroke="%s" stroke-width="0.32" stroke-dasharray="0.7 0.7" opacity="0.6"/>' % (
                    fmt(c["x"] - 0.9), fmt(by - 0.9), fmt(c["w"] + 1.8), fmt(bh + 1.8), INK))
            else:
                for i in range(5):
                    x = c["x"] + c["w"] * (0.1 + 0.2 * i)
                    out.append('<line x1="%s" y1="%s" x2="%s" y2="%s" stroke="%s" stroke-width="0.36" stroke-linecap="round"/>' % (
                        fmt(x), fmt(by - 0.8), fmt(x), fmt(by - 2.2), INK))
    return "".join(out)


def needs_shoulders(spec, lit):
    return any(spec["by_id"].get(k, {}).get("view") == "shoulders" for k in lit)


def brick_svg(spec, lit=None, screen=None, slider=None, sticks=None, shoulders=None, width=None,
              margin=(5.0, 9.0, 5.0, 5.0), extra="", title="", cls="brick", label_layer=None):
    """The whole drawing as an <svg> element.

    lit: {control id: {"colour": blue|green|white|orange|ink, "how": tap|hold|held, "word": ...}}
    screen: "img.jpg" or ("img.jpg", "full.png") to place in the screen (the second is the tap target)
    slider: "play" | "edit" | None
    sticks: {"ls"|"rs": "right" | ["up", "flick-left"], ...}
    shoulders: draw the top view of the shoulder row (default: when a shoulder button is lit)
    margin: (left, right, top, bottom) around the body, in mm
    extra: more SVG drawn in the same coordinates (labels, notes)
    """
    lit = lit or {}
    if shoulders is None:
        shoulders = needs_shoulders(spec, lit)
    b = spec["body"]
    ml, mr, mt, mb = margin
    top_extra = 0.0
    parts = []
    if shoulders:
        dep = spec["shoulder_view"]["depth"]
        top_extra = dep + 7.0
        parts.append(shoulder_view(spec, lit, -top_extra))
        parts.append('<text x="%s" y="%s" font-size="2.3" fill="%s" text-anchor="middle" class="bk-caption">%s</text>' % (
            fmt(b["w"] / 2), fmt(-top_extra + dep + 4.3), GREY, "from above: the shoulder buttons, on the back"))
    parts.append(front_view(spec, lit, screen, slider, sticks))
    if label_layer:
        parts.append(label_layer)
    parts.append(extra)
    vx, vy = -ml, -mt - top_extra
    vw, vh = b["w"] + ml + mr, b["h"] + mt + mb + top_extra
    size = ' width="%s"' % width if width else ""
    t = "<title>%s</title>" % escape(title) if title else ""
    return ('<svg xmlns="http://www.w3.org/2000/svg" class="%s" viewBox="%s %s %s %s"%s role="img" '
            'font-family="Barlow, \'Barlow\', system-ui, sans-serif">%s%s</svg>') % (
        cls, fmt(vx), fmt(vy), fmt(vw), fmt(vh), size, t, "".join(parts))


# --- labels -----------------------------------------------------------------------------

def control_box(spec, c):
    """A control's outline as ("circle", cx, cy, r) or ("rect", x, y, w, h)."""
    s = c["shape"]
    if s == "dpad-arm":
        return ("rect",) + dpad_arm_rect(spec, c["dir"])
    if s == "pill":
        return ("rect", c["cx"] - c["w"] / 2, c["cy"] - c["h"] / 2, c["w"], c["h"])
    if s in ("circle", "stick"):
        return ("circle", c["cx"], c["cy"], c["r"])
    if s == "stick-press":
        o = spec["by_id"][c["of"]]
        return ("circle", o["cx"], o["cy"], o["r"])
    if s in ("slider", "side-key"):
        w = spec["body"]["w"]
        return ("rect", w, c["cy"] - c["len"] / 2, c["out"] + 0.3, c["len"])
    return ("circle", 0, 0, 0)


def edge_point(box, tx, ty):
    """Where a line from the control's middle towards (tx, ty) leaves its outline."""
    if box[0] == "circle":
        _, cx, cy, r = box
        d = math.hypot(tx - cx, ty - cy) or 1.0
        return cx + (tx - cx) / d * r, cy + (ty - cy) / d * r
    _, x, y, w, h = box
    cx, cy = x + w / 2, y + h / 2
    dx, dy = tx - cx, ty - cy
    t = 1e9
    if dx:
        t = min(t, (w / 2) / abs(dx))
    if dy:
        t = min(t, (h / 2) / abs(dy))
    return cx + dx * t, cy + dy * t


def label_layer(spec, labels, left_x=-4.0, right_x=None, font=2.6, min_gap=3.4, sub_font=2.0, shoulders_y=None,
                colours=None):
    """Callout labels with leader lines, in a column each side of the body (and one below).

    labels: {control id: "text" or ("text", "second line")}. Where each label goes, and the way
    its line runs round other controls, is the control's "callout" in brick.json.
    colours: {control id: colour name} to put a small swatch of a control colour by the label.
    """
    b = spec["body"]
    if right_x is None:
        right_x = b["w"] + 5.5
    cols = {"left": [], "right": [], "bottom": []}
    for cid, text in labels.items():
        c = spec["by_id"][cid]
        if c.get("view") == "shoulders":
            continue
        co = c.get("callout") or {"side": "right"}
        box = control_box(spec, c)
        cx, cy, _ = control_centre(spec, c)
        via = [tuple(v) for v in co.get("via", [])]
        ty = via[-1][1] if via else cy
        cols[co["side"]].append([ty, cid, via, box, text])
    out = []
    line_step = font * 1.22

    def lines_of(text):
        """A label's lines as (colour or None, words, main?)."""
        if isinstance(text, list):
            return [(c, t, i == 0) for i, (c, t) in enumerate(text) if t]
        main, sub = (text if isinstance(text, tuple) else (text, ""))
        return [(None, main, True)] + ([(None, sub, False)] if sub else [])

    for side in ("left", "right"):
        items = sorted(cols[side], key=lambda it: it[0])
        ys = [it[0] for it in items]
        nlines = [len(lines_of(it[4])) for it in items]
        for _ in range(80):
            moved = False
            for i in range(1, len(ys)):
                need = min_gap + (nlines[i - 1] - 1) * line_step
                if ys[i] - ys[i - 1] < need - 1e-6:
                    push = (need - (ys[i] - ys[i - 1])) / 2
                    ys[i - 1] -= push
                    ys[i] += push
                    moved = True
            if not moved:
                break
        for (ty, cid, via, box, text), ly in zip(items, ys):
            tx = left_x if side == "left" else right_x
            anchor = "end" if side == "left" else "start"
            end_x = tx + (0.9 if side == "left" else -0.9)
            first = via[0] if via else (end_x, ly)
            sx, sy = edge_point(box, first[0], first[1] if via else box_mid_y(box))
            if not via:
                sy = box_mid_y(box)
            pts = [(sx, sy)] + via
            lastx, lasty = pts[-1]
            if abs(lasty - ly) > 0.05:
                elbow = end_x + (2.0 if side == "left" else -2.0)
                pts.append((elbow, lasty))
                pts.append((elbow + (1.2 if side == "left" else -1.2), ly))
            pts.append((end_x, ly))
            d = "M" + "L".join("%s %s" % (fmt(x), fmt(y)) for x, y in pts)
            out.append('<path d="%s" fill="none" stroke="%s" stroke-width="0.22" stroke-linejoin="round" opacity="0.8"/>' % (d, INK))
            out.append('<circle cx="%s" cy="%s" r="0.45" fill="%s"/>' % (fmt(sx), fmt(sy), INK))
            for i, (colour, words, is_main) in enumerate(lines_of(text)):
                y = ly + font * 0.35 + i * line_step
                x = tx
                if colour:
                    # A swatch of the control colour at the leader's end of the line.
                    sw = font * 0.62
                    scx = tx + (-sw * 0.6 if side == "left" else sw * 0.6)
                    fill = spec["colours"].get(colour, colour)
                    out.append('<circle cx="%s" cy="%s" r="%s" fill="%s" stroke="%s" stroke-width="0.22"/>' % (
                        fmt(scx), fmt(y - font * 0.34), fmt(sw / 2), fill, INK))
                    x = tx + (-sw * 1.45 if side == "left" else sw * 1.45)
                size = font if (is_main or colour) else sub_font
                weight = ' font-weight="600"' if (is_main or colour) else ""
                out.append('<text x="%s" y="%s" font-size="%s"%s text-anchor="%s" fill="%s">%s</text>' % (
                    fmt(x), fmt(y), fmt(size), weight, anchor, INK if (is_main or colour) else GREY, escape(words)))
    for ty, cid, via, box, text in cols["bottom"]:
        main, sub = (text if isinstance(text, tuple) else (text, ""))
        if box[0] == "circle":
            cx, bottom = box[1], box[2] + box[3]
        else:
            cx, bottom = box[1] + box[3] / 2, box[2] + box[4]
        ly = b["h"] + 3.2
        out.append('<path d="M%s %sL%s %s" fill="none" stroke="%s" stroke-width="0.22" opacity="0.8"/>' % (
            fmt(cx), fmt(bottom), fmt(cx), fmt(ly), INK))
        out.append('<circle cx="%s" cy="%s" r="0.45" fill="%s"/>' % (fmt(cx), fmt(bottom), INK))
        out.append('<text x="%s" y="%s" font-size="%s" font-weight="600" text-anchor="middle" fill="%s">%s</text>' % (
            fmt(cx), fmt(ly + font * 1.05), fmt(font), INK, escape(main)))
        if sub:
            out.append('<text x="%s" y="%s" font-size="%s" text-anchor="middle" fill="%s">%s</text>' % (
                fmt(cx), fmt(ly + font * 1.05 + sub_font * 1.3), fmt(sub_font), GREY, escape(sub)))
    return "".join(out)


def box_mid_y(box):
    return box[2] if box[0] == "circle" else box[2] + box[4] / 2


def shoulder_labels(spec, labels, y_top, font=2.4):
    """Labels for the shoulder row, above it: the outer buttons (L1, R1) on a higher line than
    the inner ones (L2, R2), each with a short tick down to its button, so neighbours never collide."""
    out = []
    v = spec["shoulder_view"]
    strip_top = y_top + 3.0 + 1.6     # where the buttons' tops are drawn (shoulder_view's by)
    for c in spec["controls"]:
        if c.get("view") != "shoulders" or c["id"] not in labels:
            continue
        text = labels[c["id"]]
        main, sub = (text if isinstance(text, tuple) else (text, ""))
        if not main:
            continue
        outer = c["id"] in ("l1", "r1")
        x = c["x"] + c["w"] / 2
        ly = y_top - (font * 1.5 if outer else 0.2) - (font * 0.9 if sub else 0)
        anchor = "middle"
        tx = x
        if outer:
            anchor = "start" if c["id"] == "l1" else "end"
            tx = c["x"] + 0.6 if c["id"] == "l1" else c["x"] + c["w"] - 0.6
        out.append('<path d="M%s %sL%s %s" stroke="%s" stroke-width="0.22" opacity="0.7"/>' % (
            fmt(x), fmt(ly + 0.9 + (font * 0.95 if sub else 0)), fmt(x), fmt(strip_top - 0.6), INK))
        out.append('<text x="%s" y="%s" font-size="%s" font-weight="600" text-anchor="%s" fill="%s">%s</text>' % (
            fmt(tx), fmt(ly), fmt(font), anchor, INK, escape(main)))
        if sub:
            out.append('<text x="%s" y="%s" font-size="%s" text-anchor="%s" fill="%s">%s</text>' % (
                fmt(tx), fmt(ly + font * 0.95), fmt(font * 0.8), anchor, GREY, escape(sub)))
    return "".join(out)
