# SPDX-License-Identifier: GPL-3.0-or-later
"""The Brick layout review sheet: the drawing large, every control named as the guide names it.

    python3 guide/review.py OUT_DIR

writes OUT_DIR/brick-layout.html (render it to brick-layout.png with guide/render.sh). The owner
holds his Brick beside it and checks each control's place, shape, and name.
"""

import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import brick  # noqa: E402
from brick import fmt, INK, GREY  # noqa: E402


def side_detail(spec):
    """The right edge, turned to face us: the slider above the power key."""
    b = spec["body"]
    out = []
    # The right edge as a long narrow face: top at the top. The thin part (behind the screen) is
    # 12 mm deep; below the step the body is 24.8 mm deep.
    thin, thick, step_y = 12.0, 24.8, 60.0
    out.append('<path d="M0 0H%sV%sH%sV%sH0Z" fill="#FFFEFB" stroke="%s" stroke-width="0.42" stroke-linejoin="round"/>' % (
        fmt(thin), fmt(step_y), fmt(thick), fmt(b["h"]), INK))
    out.append('<text x="-1.5" y="2.6" font-size="3.2" text-anchor="end" fill="%s">top</text>' % GREY)
    out.append('<text x="-1.5" y="%s" font-size="3.2" text-anchor="end" fill="%s">bottom</text>' % (fmt(b["h"]), GREY))
    out.append('<text x="%s" y="-2" font-size="3.2" text-anchor="middle" fill="%s">front</text>' % (fmt(1.5), GREY))
    out.append('<text x="%s" y="%s" font-size="3.2" text-anchor="middle" fill="%s">back</text>' % (fmt(thick - 1), fmt(step_y + 5), GREY))
    for c in spec["controls"]:
        if c.get("view") != "side-right":
            continue
        y0 = c["cy"] - c["len"] / 2
        if c["shape"] == "slider":
            out.append('<rect x="3.2" y="%s" width="5.6" height="%s" rx="1.2" fill="#E9E5DE" stroke="%s" stroke-width="0.42"/>' % (
                fmt(y0), fmt(c["len"]), INK))
            out.append('<rect x="3.9" y="%s" width="4.2" height="%s" rx="0.8" fill="%s"/>' % (fmt(y0 + 0.7), fmt(c["len"] / 2 - 1.0), INK))
            out.append('<text x="%s" y="%s" font-size="3.8" font-weight="600" fill="%s">slider</text>' % (fmt(thin + 3), fmt(c["cy"] - 1.2), INK))
            out.append('<text x="%s" y="%s" font-size="3.2" fill="%s">up: PLAY</text>' % (fmt(thin + 3), fmt(c["cy"] + 2.6), INK))
            out.append('<text x="%s" y="%s" font-size="3.2" fill="%s">down: EDIT</text>' % (fmt(thin + 3), fmt(c["cy"] + 6.4), INK))
        else:
            out.append('<rect x="4" y="%s" width="4" height="%s" rx="1.6" fill="none" stroke="%s" stroke-width="0.32"/>' % (
                fmt(y0), fmt(c["len"]), GREY))
            out.append('<text x="%s" y="%s" font-size="3.2" fill="%s">power (the app</text>' % (fmt(thin + 3), fmt(c["cy"] + 0.4), GREY))
            out.append('<text x="%s" y="%s" font-size="3.2" fill="%s">does not use it)</text>' % (fmt(thin + 3), fmt(c["cy"] + 4.2), GREY))
    # The shoulder buttons poke out of the step, towards the top.
    out.append('<rect x="%s" y="%s" width="%s" height="3" rx="0.6" fill="#E9E5DE" stroke="%s" stroke-width="0.32"/>' % (
        fmt(thin + 0.4), fmt(step_y - 3), fmt(thick - thin - 1.2), INK))
    out.append('<text x="%s" y="%s" font-size="3.2" fill="%s">the shoulders</text>' % (fmt(thick + 3), fmt(step_y - 0.6), INK))
    return out


def main():
    out_dir = sys.argv[1] if len(sys.argv) > 1 else "."
    os.makedirs(out_dir, exist_ok=True)
    spec = brick.load()
    labels = {}
    for c in spec["controls"]:
        if c.get("view") in ("front", "side-right") and c["shape"] not in ("stick-press",):
            look = c.get("look", "")
            if c["id"] in ("ls", "rs"):
                look = "press it in: " + ("L3" if c["id"] == "ls" else "R3")
            if c["group"] == "D-pad":
                labels[c["id"]] = ("D-pad " + c["name"].lower(), "")
            elif c["group"] == "face":
                labels[c["id"]] = (c["name"], "lettered on the cap")
            else:
                labels[c["id"]] = (c["name"], look)
    short = {
        "f1": ("F1", "left grey bar"),
        "f2": ("F2", "right grey bar"),
        "menu": ("Menu", "maker's logo"),
        "select": ("Select", "square"),
        "start": ("Start", "triangle"),
        "slider": ("slider", "up PLAY, down EDIT"),
        "power": ("power", "not used"),
        "ls": ("left stick", "press in: L3"),
        "rs": ("right stick", "press in: R3"),
    }
    labels.update(short)
    layer = brick.label_layer(spec, labels, left_x=-6.0, font=2.7, min_gap=4.6, sub_font=2.1)
    front = brick.brick_svg(spec, slider="play", screen=None, shoulders=False, margin=(34, 38, 6, 13),
                            label_layer=layer, width="100%", title="The Brick Pro from the front")

    # The top view, larger, with every shoulder labelled.
    v = spec["shoulder_view"]
    top_svg_parts = [brick.shoulder_view(spec, {}, 0.0)]
    top_svg_parts.append(brick.shoulder_labels(spec, {"l1": ("L1", "outer"), "l2": ("L2", "inner"),
                                                      "r2": ("R2", "inner"), "r1": ("R1", "outer")}, -3.0, font=2.8))
    top_svg_parts.append('<text x="%s" y="%s" font-size="3.2" text-anchor="middle" fill="%s">USB-C</text>' % (
        fmt(43.3), fmt(11.4), GREY))
    top_svg_parts.append('<text x="%s" y="%s" font-size="3.2" text-anchor="middle" fill="%s">the top edge of the screen part (front)</text>' % (
        fmt(43.3), fmt(v["depth"] + 3.4), GREY))
    top = ('<svg xmlns="http://www.w3.org/2000/svg" viewBox="-4 -13 94.6 42" width="100%%" '
           'font-family="Barlow, system-ui, sans-serif">%s</svg>') % "".join(top_svg_parts)
    side = ('<svg xmlns="http://www.w3.org/2000/svg" viewBox="-14 -8 92 145" width="100%%" '
            'font-family="Barlow, system-ui, sans-serif">%s</svg>') % "".join(side_detail(spec))

    html = """<!DOCTYPE html>
<html lang="en"><head><meta charset="utf-8"><title>Brick Pro layout: please check</title>
<style>
@font-face { font-family: Barlow; src: url("../site/fonts/Barlow-Regular.ttf"); font-weight: 400; }
@font-face { font-family: Barlow; src: url("../site/fonts/Barlow-SemiBold.ttf"); font-weight: 600; }
body { margin: 0; background: #FBF8F1; color: #23212E; font-family: Barlow, system-ui, sans-serif; }
.sheet { width: 1600px; padding: 36px 44px; box-sizing: border-box; display: grid; grid-template-columns: 860px 1fr; gap: 28px; }
h1 { font-size: 34px; margin: 0 0 4px; font-weight: 600; letter-spacing: 0.5px; }
p { font-size: 18px; line-height: 1.4; margin: 6px 0; }
h2 { font-size: 22px; margin: 18px 0 6px; font-weight: 600; }
.note { font-size: 16px; color: #5B5868; }
ol { font-size: 17px; line-height: 1.45; padding-left: 22px; margin: 6px 0; }
.box { border: 1.5px solid #23212E; border-radius: 10px; padding: 10px 14px; background: #FFFEFB; }
</style></head><body><div class="sheet">
<div>
<h1>Brick Pro layout: please check</h1>
<p>Hold your Brick beside this drawing. Every control the guide names is here, with the name the guide uses for it.</p>
%(front)s
</div>
<div>
<h2>From above: the shoulder buttons</h2>
<p class="note">They sit on the back, on the step behind the screen. Drawn as your index fingers find them: left is left.</p>
<div class="box">%(top)s</div>
<h2>The right edge</h2>
<div style="display:grid;grid-template-columns:400px 1fr;gap:14px;align-items:start">
<div class="box">%(side)s</div>
<div>
<p class="note">Seen from the right, the front to the left.</p>
<h2>Please check</h2>
<ol>
<li>The slider: on the right edge, above the power key, about a fifth of the way down (beside the upper half of the screen)? Up is PLAY?</li>
<li>F1 is the left grey bar and F2 the right one?</li>
<li>The three small buttons at the bottom: Menu (logo), Select (square), Start (triangle), left to right?</li>
<li>Shoulders, left to right: L1 wide, L2 narrow, the port, R2 narrow, R1 wide?</li>
<li>Anything out of place, too big, or too small?</li>
</ol>
<p class="note">Measured from your front photo (straightened using the screen) and checked against review photos of the side and back. The maker's wordmark and logo are left out on purpose; Menu wears a mark of our own (three dots).</p>
</div></div>
</div>
</div></body></html>
""" % {"front": front, "top": top, "side": side}
    path = os.path.join(out_dir, "brick-layout.html")
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write(html)
    print("wrote", path)


if __name__ == "__main__":
    main()
