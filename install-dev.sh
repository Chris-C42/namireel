#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Installs the staged Brick Pro app folders (dist/brick/, made by "wsl-build.sh device") into
# /mnt/SDCARD/Apps/ on the handheld over SSH (dev use).
#
# The stock firmware has no unzip, and its SFTP server cannot create folders for "scp -r", so
# each folder is streamed with tar. A folder is replaced as a whole, so files dropped from the
# package do not linger; an args.txt in it is kept, and the app's lane.txt (the update lane). The
# app's earlier versions and its update state go with the folder: a dev install starts its
# update history afresh. Data and logs live in /mnt/SDCARD/NamiReel/ and are not touched. After
# copying, each program runs its input self-test on the device (no screen, no sound) to show
# that it loads and runs there.
#
# It never starts the app, and never touches the CPU governor, Wi-Fi, or the display. Start a
# device session as the workspace notes say (tools/brick-awake.sh on) before using it.
#
# Usage, from Git Bash on the PC (needs the "brick" SSH alias, see docs/dev-access.md):
#   sh projects/namireel/install-dev.sh [--yes] [NamiReelTestCard] [NamiReel]
# With no folder named, both are installed (whichever are staged). Without --yes it only says
# what it would do.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
host=${BRICK_HOST:-brick}
dist=$here/dist/brick
apps=/mnt/SDCARD/Apps

yes=0
folders=
for a in "$@"; do
    case $a in
    --yes) yes=1 ;;
    NamiReelTestCard|NamiReel) folders="$folders $a" ;;
    -h|--help) sed -n '3,18p' "$0"; exit 0 ;;
    *) echo "install-dev.sh: unknown argument $a (folders: NamiReelTestCard, NamiReel)" >&2; exit 2 ;;
    esac
done
if [ -z "$folders" ]; then
    for f in NamiReelTestCard NamiReel; do
        [ -d "$dist/$f" ] && folders="$folders $f"
    done
fi
[ -n "$folders" ] || { echo "nothing staged in $dist; run wsl-build.sh device first" >&2; exit 1; }

# Where the program is inside the staged folder: the app keeps it in its version's folder.
program_path() {
    case $1 in
    NamiReelTestCard) echo namireel_testcard ;;
    NamiReel) echo "v$(head -n 1 "$dist/NamiReel/update/current" 2>/dev/null | tr -d '\r')/namireel" ;;
    esac
}

echo "Will install on $host (ssh), into $apps:"
for f in $folders; do
    [ -d "$dist/$f" ] || { echo "  $f is not staged in $dist; run wsl-build.sh device" >&2; exit 1; }
    prog=$(program_path "$f")
    [ -f "$dist/$f/$prog" ] || { echo "  $dist/$f has no $prog" >&2; exit 1; }
    echo "  $f: replace $apps/$f with $dist/$f ($(du -sk "$dist/$f" | cut -f1) KB), keeping its args.txt and lane.txt;"
    echo "     then run '$prog --self-test-input' there (no screen, no sound)"
done
echo "It first checks that neither program is running, and it does not start anything."
if [ "$yes" != 1 ]; then
    echo "Nothing done. Add --yes to go ahead."
    exit 1
fi

if ssh -o BatchMode=yes -o ConnectTimeout=10 "$host" 'pidof namireel namireel_testcard' >/dev/null; then
    echo "NamiReel or its test card is running on the device; leave it first (Select + Start held)" >&2
    exit 1
fi

for f in $folders; do
    prog=$(program_path "$f")
    # $f is one of two fixed names, and $prog a path made from the staged version, so both are
    # safe inside the remote command.
    tar -C "$dist" -cf - "$f" |
        ssh -o BatchMode=yes "$host" "set -e
            d=$apps/$f
            mkdir -p $apps
            keep=/tmp/namireel-keep.\$\$
            rm -rf \"\$keep\"
            mkdir -p \"\$keep\"
            for k in args.txt lane.txt; do
                if [ -f \"\$d/\$k\" ]; then cp \"\$d/\$k\" \"\$keep/\$k\"; fi
            done
            rm -rf \"\$d\"
            tar -C $apps -xf -
            for k in args.txt lane.txt; do
                if [ -f \"\$keep/\$k\" ]; then mv -f \"\$keep/\$k\" \"\$d/\$k\"; fi
            done
            rm -rf \"\$keep\"
            sync"
    echo "installed $f"
    ssh -o BatchMode=yes "$host" "LD_LIBRARY_PATH=/usr/trimui/lib $apps/$f/$prog --self-test-input"
done
echo "Done. Start them from the Apps menu on the device."
echo "A newly added app shows up in the Apps menu only after the device is rebooted."
