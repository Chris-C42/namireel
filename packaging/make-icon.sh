#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Draws a NamiReel icon for the stock Apps menu: a reel of tape wound from a wave (the wave
# swells as it winds outwards), in the palette of DESIGN.md section 8. 300 x 300 PNG, the size
# other apps on this firmware use.
#
#   sh make-icon.sh app OUT.png        the app
#   sh make-icon.sh testcard OUT.png   the test card: a smaller reel over the four control colours
#
# Needs rsvg-convert (librsvg), or ImageMagick as a fallback.
set -eu
kind=${1:?usage: make-icon.sh app|testcard OUT.png}
out=${2:?usage: make-icon.sh app|testcard OUT.png}
case $kind in app|testcard) ;; *) echo "make-icon.sh: unknown kind $kind" >&2; exit 2 ;; esac

svg=$(mktemp "${TMPDIR:-/tmp}/namireel-icon.XXXXXX")
trap 'rm -f "$svg"' EXIT

awk -v kind="$kind" 'BEGIN {
    pi = 3.14159265358979
    cx = 150; cy = 150; flange = 116
    if (kind == "testcard") { cy = 128; flange = 94 }
    r0 = flange * 0.36; r1 = flange * 0.86
    turns = 3.25; waves = 11; amp = flange * 0.05
    n = int(turns * 160)

    # The tape: an Archimedean spiral from the hub outwards, its radius rippled by a wave
    # whose height grows with each turn.
    path = ""
    for (i = 0; i <= n; i++) {
        t = i / n
        a = -pi / 2 + 2 * pi * turns * t
        r = r0 + (r1 - r0) * t + amp * t * sin(waves * a)
        path = path sprintf("%s%.2f %.2f ", i == 0 ? "M" : "L", cx + r * cos(a), cy + r * sin(a))
    }

    print "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"300\" height=\"300\" viewBox=\"0 0 300 300\">"
    print "  <defs><linearGradient id=\"tape\" x1=\"0\" y1=\"0\" x2=\"1\" y2=\"1\">"
    print "    <stop offset=\"0\" stop-color=\"#5B8CFF\"/><stop offset=\"1\" stop-color=\"#2EE6A6\"/>"
    print "  </linearGradient></defs>"
    print "  <rect x=\"8\" y=\"8\" width=\"284\" height=\"284\" rx=\"60\" fill=\"#0B0B0E\" stroke=\"#34324A\" stroke-width=\"4\"/>"
    printf "  <circle cx=\"%d\" cy=\"%d\" r=\"%d\" fill=\"#14141A\" stroke=\"#34324A\" stroke-width=\"3\"/>\n", cx, cy, flange
    printf "  <path d=\"%s\" fill=\"none\" stroke=\"url(#tape)\" stroke-width=\"%.1f\" stroke-linecap=\"round\" stroke-linejoin=\"round\"/>\n", path, flange * 0.055

    # The hub: a ring with three holes.
    hub = flange * 0.24
    printf "  <circle cx=\"%d\" cy=\"%d\" r=\"%.1f\" fill=\"#0B0B0E\" stroke=\"#B9B4D0\" stroke-width=\"%.1f\"/>\n", cx, cy, hub, flange * 0.035
    for (k = 0; k < 3; k++) {
        a = -pi / 2 + k * 2 * pi / 3
        printf "  <circle cx=\"%.2f\" cy=\"%.2f\" r=\"%.1f\" fill=\"none\" stroke=\"#B9B4D0\" stroke-width=\"%.1f\"/>\n", cx + cos(a) * hub * 0.55, cy + sin(a) * hub * 0.55, hub * 0.2, flange * 0.025
    }

    if (kind == "testcard") {
        split("#5B8CFF #2EE6A6 #F2EFE6 #FF7A3D", hue, " ")
        for (k = 0; k < 4; k++)
            printf "  <rect x=\"%d\" y=\"238\" width=\"46\" height=\"22\" rx=\"7\" fill=\"%s\"/>\n", 46 + k * 54, hue[k + 1]
    }
    print "</svg>"
}' >"$svg"

if command -v rsvg-convert >/dev/null 2>&1; then
    rsvg-convert -w 300 -h 300 -f png -o "$out" "$svg"
elif command -v magick >/dev/null 2>&1; then
    magick -background none "svg:$svg" -resize 300x300 -depth 8 -strip "$out"
else
    convert -background none "svg:$svg" -resize 300x300 -depth 8 -strip "$out"
fi
