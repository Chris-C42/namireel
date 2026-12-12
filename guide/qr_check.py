#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Checks guide/qr.py's codes without a decoder: the version and size, the three finder
patterns with their light separators, the timing patterns, the dark module, the format
information (both copies equal, its BCH check, its ECC level and mask), and that the SVG's path
draws exactly the matrix.

    python3 guide/qr_check.py                      the built-in cases (the guide's address, ...)
    python3 guide/qr_check.py TEXT VERSION [ECC]   one text that must make a code of that version

Exits non-zero with a message on the first failure.
"""

import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import qr  # noqa: E402

GUIDE_URL = "https://chris-c42.github.io/namireel/"
CASES = [  # text, ECC asked for, version expected, ECC expected (the library may raise it for free)
    (GUIDE_URL, "M", 3, "M"),
    (GUIDE_URL, "H", 5, "H"),
    ("Hello, world!", "L", 1, "M"),
]


def expect(ok, what):
    if not ok:
        sys.exit("qr_check: FAIL: " + what)


def check(text, ecc="M", version=None, ecc_out=None):
    code = qr.encode(text, ecc)
    m = qr.qr_matrix(text, ecc)
    n, v = len(m), code.get_version()
    expect(version is None or v == version, "%r: version %d, expected %s" % (text, v, version))
    expect(n == 4 * v + 17 == code.get_size() and all(len(r) == n for r in m), "size %d for version %d" % (n, v))

    def dark(x, y):
        return m[y][x]

    # Finders: centres 3 modules in from three corners; rings out from the centre are
    # dark, dark, light, dark, then the light separator (where it is inside the symbol).
    for cx, cy in ((3, 3), (n - 4, 3), (3, n - 4)):
        for y in range(max(cy - 4, 0), min(cy + 5, n)):
            for x in range(max(cx - 4, 0), min(cx + 5, n)):
                ring = max(abs(x - cx), abs(y - cy))
                expect(dark(x, y) == (ring in (0, 1, 3)), "finder at (%d,%d) wrong at (%d,%d)" % (cx, cy, x, y))
    for i in range(8, n - 8):
        expect(dark(i, 6) == dark(6, i) == (i % 2 == 0), "timing pattern wrong at %d" % i)
    expect(dark(8, n - 8), "the dark module is missing")

    # Format information: 5 data bits (ECC level, mask) and 10 BCH bits, masked with 0x5412.
    def bits(cells):
        return sum(dark(x, y) << i for i, (x, y) in enumerate(cells))
    first = [(8, i) for i in (0, 1, 2, 3, 4, 5, 7, 8)] + [(7, 8)] + [(x, 8) for x in (5, 4, 3, 2, 1, 0)]
    second = [(n - 1 - i, 8) for i in range(8)] + [(8, n - 7 + i) for i in range(7)]
    f = bits(first)
    expect(f == bits(second), "the two copies of the format information differ")
    f ^= 0x5412
    rem = data = f >> 10
    for _ in range(10):
        rem = (rem << 1) ^ ((rem >> 9) * 0x537)
    expect(f == (data << 10 | rem), "the format information fails its BCH check")
    level = "MLHQ"[data >> 3]
    expect(level == qr.ecc_of(code) and level == (ecc_out or level), "ECC level %s in the symbol" % level)
    expect(data & 7 == code.get_mask(), "mask %d in the symbol, %d in the code" % (data & 7, code.get_mask()))

    # The SVG: the frame, one path, and its runs cover exactly the dark modules.
    svg, b = qr.qr_svg(text, ecc), qr.QUIET
    expect('viewBox="0 0 %d %d"' % (n + 2 * b, n + 2 * b) in svg and svg.count("<path") == 1, "SVG frame")
    drawn = {(int(x) - b + i, int(y) - b) for x, y, w in re.findall(r"M(\d+) (\d+)h(\d+)", svg) for i in range(int(w))}
    expect(drawn == {(x, y) for y in range(n) for x in range(n) if m[y][x]}, "the SVG path is not the matrix")
    print("qr_check: ok  version %d, %dx%d, ECC %s, mask %d  %s" % (v, n, n, level, data & 7, text))


if __name__ == "__main__":
    if len(sys.argv) == 1:
        for case in CASES:
            check(*case)
    elif len(sys.argv) in (3, 4):
        check(sys.argv[1], (sys.argv[3:] or ["M"])[0], int(sys.argv[2]))
    else:
        sys.exit(__doc__)
