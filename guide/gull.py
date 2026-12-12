# SPDX-License-Identifier: GPL-3.0-or-later
"""The guide's gull, drawn once in a few poses: thin ink lines with round caps.

gull_svg(pose) returns an <svg> (viewBox 0 0 100 100). Poses: stand, point, fly, head (just the
head, for the "why" lines), sleep.
"""

INK = "#23212E"
BELLY = "#FFFEFB"
WING = "#E4E0EA"

STROKE = 'fill="none" stroke="%s" stroke-width="2.6" stroke-linecap="round" stroke-linejoin="round"' % INK
THIN = 'fill="none" stroke="%s" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"' % INK


def _body(wing_path, legs=True, tilt=0, beak_open=False):
    parts = []
    # The body: a plump teardrop leaning forward, tail to the left, head to the right.
    parts.append('<path d="M20 58 C 26 44, 46 38, 62 40 C 70 41, 74 46, 72 54 C 70 64, 56 70, 42 70 '
                 'C 32 70, 24 66, 14 66 L 22 61 Z" fill="%s" %s/>' % (BELLY, STROKE))
    # The tail: dark tip.
    parts.append('<path d="M14 66 L 22 61 L 21 66 Z" fill="%s" stroke="%s" stroke-width="1.6" stroke-linejoin="round"/>' % (INK, INK))
    # The head.
    parts.append('<circle cx="68" cy="34" r="11" fill="%s" %s/>' % (BELLY, STROKE))
    # The eye, and a brow that makes it look a bit too interested in your chips.
    parts.append('<circle cx="71" cy="32" r="1.9" fill="%s"/>' % INK)
    parts.append('<path d="M67 28.4 L 74 29.6" %s/>' % THIN)
    # The beak: long, with the gonys spot as a small notch.
    if beak_open:
        parts.append('<path d="M78 35 L 92 33 L 80 37 Z" fill="%s" %s/>' % (BELLY, THIN))
        parts.append('<path d="M79 38 L 90 40 L 79 40.5" %s/>' % THIN)
    else:
        parts.append('<path d="M78 34 L 93 36.5 L 78.5 39 Z" fill="%s" %s/>' % (BELLY, THIN))
        parts.append('<path d="M88 37.2 L 88.6 38.6" %s/>' % THIN)
    parts.append(wing_path)
    if legs:
        parts.append('<path d="M44 70 L 42 84 M 52 69 L 53 84" %s/>' % STROKE)
        parts.append('<path d="M37 85 L 46 85 M 49 85 L 58 85" %s/>' % STROKE)
    g = "".join(parts)
    if tilt:
        g = '<g transform="rotate(%s 50 60)">%s</g>' % (tilt, g)
    return g


FOLDED_WING = ('<path d="M64 47 C 52 43, 34 46, 10 57 C 28 61, 48 61, 61 56 Z" fill="%s" %s/>'
               '<path d="M10 57 L 22 55.2 L 19 59.4 Z" fill="%s" stroke="%s" stroke-width="1.6" stroke-linejoin="round"/>'
               '<path d="M40 51 C 46 50, 52 50, 57 51" %s/>' % (WING, STROKE, INK, INK, THIN))


def gull_svg(pose="stand", size=None, cls="gull", title=None):
    if pose == "point":
        # One wing held out forward, under the beak: "that one".
        wing = ('<path d="M44 54 C 56 50, 76 50, 97 54 C 80 58, 62 62, 46 62 Z" fill="%s" %s/>'
                '<path d="M97 54 L 90 51.5 M 97 54 L 90 57" %s/>'
                '<path d="M30 58 C 26 60, 20 62, 12 62" %s/>' % (WING, STROKE, THIN, THIN))
        inner = _body(wing, beak_open=True)
    elif pose == "fly":
        # The seaside's own letter M: two long bent wings and a small body between them.
        inner = ('<path d="M6 46 C 18 30, 32 28, 44 44 C 48 40, 52 40, 56 44 C 68 28, 82 30, 94 46" fill="none" %s/>'
                 '<path d="M44 44 C 46 52, 54 52, 56 44" fill="%s" %s/>'
                 '<path d="M6 46 L 12 43 M 94 46 L 88 43" %s/>' % (STROKE.replace('fill="none" ', ''), BELLY, THIN, STROKE))
    elif pose == "sleep":
        wing = FOLDED_WING
        inner = _body(wing).replace('<circle cx="71" cy="32" r="1.9" fill="%s"/>' % INK,
                                    '<path d="M68.5 32.5 Q 71 34.5 73.5 32.5" %s/>' % THIN)
        inner += ('<text x="80" y="20" font-size="10" font-weight="600" fill="%s" font-family="Barlow, system-ui, sans-serif">z</text>'
                  '<text x="88" y="12" font-size="7" font-weight="600" fill="%s" font-family="Barlow, system-ui, sans-serif">z</text>' % (INK, INK))
    elif pose == "head":
        parts = ['<circle cx="44" cy="52" r="24" fill="%s" %s/>' % (BELLY, STROKE.replace("2.6", "4")),
                 '<circle cx="50" cy="46" r="4" fill="%s"/>' % INK,
                 '<path d="M41 37 L 57 40" %s/>' % STROKE.replace("2.6", "3.6"),
                 '<path d="M66 50 L 97 55 L 67 61 Z" fill="%s" %s/>' % (BELLY, STROKE.replace("2.6", "3.4")),
                 '<path d="M88 57 L 89 60" %s/>' % STROKE.replace("2.6", "3.4")]
        inner = "".join(parts)
    else:
        inner = _body(FOLDED_WING)
    size_attr = ' width="%s" height="%s"' % (size, size) if size else ""
    t = "<title>%s</title>" % title if title else ""
    hidden = "" if title else ' aria-hidden="true"'
    return '<svg xmlns="http://www.w3.org/2000/svg" class="%s gull-%s" viewBox="0 0 100 100"%s%s>%s%s</svg>' % (
        cls, pose, size_attr, hidden, t, inner)
