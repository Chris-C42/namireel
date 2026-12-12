# SPDX-License-Identifier: GPL-3.0-or-later
"""QR codes as SVG for the guide, made with Project Nayuki's QR Code generator library
(third_party/qrcodegen.py: MIT, unmodified).

    qr_svg(text, ecc="M", ...)   an <svg> string: viewBox in modules, quiet zone included, no
                                 width or height (CSS sizes it), every dark module in one <path>
    qr_matrix(text, ecc="M")     the modules as rows of booleans (True = dark), no quiet zone
    encode(text, ecc="M")        the library's QrCode (get_version(), get_size(), ...)

ecc is "L", "M", "Q" or "H". The library may raise it a level when that costs no size, as its
encode_text() does by default. Standard library only; needs Python 3.10 or later (the library's).

    python3 guide/qr.py TEXT [ECC] > code.svg
"""

import html
import os
import sys

THIRD_PARTY = os.path.join(os.path.dirname(os.path.abspath(__file__)), "third_party")
if THIRD_PARTY not in sys.path:
    sys.path.insert(0, THIRD_PARTY)  # first, so the vendored copy wins over any installed one

from qrcodegen import QrCode  # noqa: E402

ECC = {"L": QrCode.Ecc.LOW, "M": QrCode.Ecc.MEDIUM, "Q": QrCode.Ecc.QUARTILE, "H": QrCode.Ecc.HIGH}
ECC_NAME = {v.ordinal: k for k, v in ECC.items()}
QUIET = 4  # modules of light margin the standard asks for


def encode(text, ecc="M"):
    if ecc not in ECC:
        raise ValueError("ecc must be one of L, M, Q, H, not %r" % (ecc,))
    return QrCode.encode_text(text, ECC[ecc])


def ecc_of(code):
    """The letter of the error correction level a QrCode was actually made with."""
    return ECC_NAME[code.get_error_correction_level().ordinal]


def qr_matrix(text, ecc="M"):
    code = encode(text, ecc)
    n = code.get_size()
    return [[code.get_module(x, y) for x in range(n)] for y in range(n)]


def _runs(row):
    """(start, length) of each run of dark modules in a row."""
    x, n = 0, len(row)
    while x < n:
        if row[x]:
            start = x
            while x < n and row[x]:
                x += 1
            yield start, x - start
        else:
            x += 1


def qr_svg(text, ecc="M", border=QUIET, cls="qr", title=None, ink="#23212E", paper="#FFFEFB"):
    if border < QUIET:
        raise ValueError("the quiet zone must be at least %d modules" % QUIET)
    rows = qr_matrix(text, ecc)
    side = len(rows) + 2 * border
    d = "".join("M%d %dh%dv1h-%dz" % (x + border, y + border, w, w)
                for y, row in enumerate(rows) for x, w in _runs(row))
    label = html.escape(title if title else "QR code: " + text, quote=True)
    attrs = ' class="%s"' % html.escape(cls, quote=True) if cls else ""
    return ('<svg xmlns="http://www.w3.org/2000/svg"%s viewBox="0 0 %d %d" role="img" aria-label="%s">'
            '%s<rect width="%d" height="%d" fill="%s"/>'
            '<path fill="%s" shape-rendering="crispEdges" d="%s"/></svg>'
            % (attrs, side, side, label, "<title>%s</title>" % label if title else "",
               side, side, html.escape(paper, quote=True), html.escape(ink, quote=True), d))


if __name__ == "__main__":
    if not 2 <= len(sys.argv) <= 3:
        sys.exit("usage: qr.py TEXT [L|M|Q|H]")
    print(qr_svg(sys.argv[1], *sys.argv[2:]))
