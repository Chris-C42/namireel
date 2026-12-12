#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Renders the built guide with Microsoft Edge (headless), on Windows from Git Bash:
#
#   sh guide/render.sh card                 the printed card: dist/guide/namireel-card.pdf, and each
#                                           page of it as a picture in dist/guide/previews/
#   sh guide/render.sh review               the Brick layout review sheet: dist/guide/review/brick-layout.png
#   sh guide/render.sh page PAGE [W] [H]    one page of the site as a picture, W x H (default 390 x 2400):
#                                           dist/guide/previews/PAGE-W.png (PAGE as in the site: maps/tape.html)
#
# Build the site first (wsl-build.sh guide). Nothing here leaves the computer.
set -eu
here=$(cd "$(dirname "$0")/.." && pwd)
dist=$here/dist/guide
edge=${EDGE:-"/c/Program Files (x86)/Microsoft/Edge/Application/msedge.exe"}
[ -x "$edge" ] || { echo "no Edge at $edge (set EDGE)" >&2; exit 1; }
winpath() { cygpath -m "$1"; }
mkdir -p "$dist/previews"

shot() {  # shot URL OUT W H
    "$edge" --headless --disable-gpu --hide-scrollbars --allow-file-access-from-files --virtual-time-budget=4000 \
        --force-device-scale-factor=1 --window-size="$3,$4" --screenshot="$(winpath "$2")" "$1" >/dev/null 2>&1
    echo "wrote $2"
}

case ${1:-} in
card)
    "$edge" --headless --disable-gpu --allow-file-access-from-files --no-pdf-header-footer --virtual-time-budget=4000 \
        --print-to-pdf="$(winpath "$dist/namireel-card.pdf")" "file:///$(winpath "$dist/site/card/card.html")" >/dev/null 2>&1
    echo "wrote $dist/namireel-card.pdf"
    # Each side as a picture, for checking (the PDF is what gets printed): 8.5 x 11 in at 144 dpi.
    for side in a b; do
        "$edge" --headless --disable-gpu --hide-scrollbars --allow-file-access-from-files --virtual-time-budget=4000 \
            --force-device-scale-factor=1.5 --window-size=816,1056 \
            --screenshot="$(winpath "$dist/previews/card-$side.png")" "file:///$(winpath "$dist/site/card/card.html")?side=$side" >/dev/null 2>&1
        echo "wrote $dist/previews/card-$side.png"
    done
    ;;
review)
    python -I "$here/guide/review.py" "$dist/review"
    shot "file:///$(winpath "$dist/review/brick-layout.html")" "$dist/review/brick-layout.png" 1600 1340
    ;;
page)
    # Headless Edge will not make a window narrower than about 500 px, so the page goes in a frame
    # of the wanted width, and the picture is cut to it (Python with Pillow, on Windows).
    p=${2:?which page}
    w=${3:-390}
    h=${4:-2400}
    name=$(echo "$p" | sed 's,/,-,g; s,\.html$,,')
    frame=$dist/previews/_frame.html
    printf '<!DOCTYPE html><html><body style="margin:0;background:#fff"><iframe src="../site/%s" style="border:0;display:block;width:%spx;height:%spx"></iframe></body></html>' \
        "$p" "$w" "$h" > "$frame"
    ww=$w
    [ "$ww" -lt 600 ] && ww=600
    shot "file:///$(winpath "$frame")" "$dist/previews/$name-$w.png" "$ww" "$((h + 120))"
    python -I -c "import sys; from PIL import Image; im = Image.open(sys.argv[1]); im.crop((0, 0, int(sys.argv[2]), int(sys.argv[3]))).save(sys.argv[1])" \
        "$(winpath "$dist/previews/$name-$w.png")" "$w" "$h"
    ;;
*)
    sed -n '3,12p' "$0" >&2
    exit 2
    ;;
esac
