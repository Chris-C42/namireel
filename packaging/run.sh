#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Runs one NamiReel program on the TrimUI Brick Pro's stock firmware. packaging/stage.sh fills
# in which program.
#
#   NamiReel/v<version>/run.sh ROOT   the app: started by NamiReel/launch.sh, which chooses the
#                                    version (ROOT is the app folder, NamiReel/)
#   NamiReelTestCard/launch.sh        the test card: this same script, as its own launcher
#
# - Never touches the CPU governor, frequency limits, Wi-Fi, or the display configuration.
#   (It reads the governor's name for the log; reading changes nothing.)
# - Holds /tmp/stay_awake while the program runs, as stock apps do, so the device does not
#   fall asleep while nobody touches it. Removes it afterwards only if it made it.
# - Everything the program prints goes to /mnt/SDCARD/NamiReel/logs/<program>.log; the three
#   runs before it are kept as .log.1 (newest) to .log.3.
# - Extra options come from args.txt in ROOT (or beside this file): separated by spaces or new
#   lines, "#" starts a comment (see args-example.txt).
# - Exits with the program's exit status.
#
# NAMIREEL_DATA and NAMIREEL_TMP stand in for /mnt/SDCARD/NamiReel and /tmp in the tests; they
# are never set on a device.
prog=@PROG@
here=$(cd "$(dirname "$0")" && pwd) || exit 1
root=${1:-$here}
cd "$here" || exit 1

data=${NAMIREEL_DATA:-/mnt/SDCARD/NamiReel}
tmp=${NAMIREEL_TMP:-/tmp}
logs=$data/logs
mkdir -p "$logs"
log=$logs/$prog.log
for n in 2 1; do
    [ -f "$log.$n" ] && mv -f "$log.$n" "$log.$((n + 1))"
done
[ -f "$log" ] && mv -f "$log" "$log.1"

stay=$tmp/stay_awake
stay_awake_owned=0
cleanup()
{
    if [ "$stay_awake_owned" = 1 ]; then
        rm -f "$stay"
    fi
    echo "$(date '+%F %T') launcher: done" >>"$log"
}
trap cleanup EXIT
trap 'exit 129' HUP
trap 'exit 130' INT
trap 'exit 143' TERM

if [ ! -e "$stay" ]; then
    echo 1 >"$stay" && stay_awake_owned=1
fi

# The device's SDL2 (with its Mali fbdev video driver) lives here.
export LD_LIBRARY_PATH="/usr/trimui/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"

extra=
if [ -f "$root/args.txt" ]; then
    # Windows line ends and comments out, lines joined.
    extra=$(sed -e 's/\r//g' -e 's/#.*//' "$root/args.txt" | tr '\n' ' ')
fi

{
    echo "$(date '+%F %T') launcher: $prog from $here (pid $$)"
    echo "launcher: firmware $(cat /etc/version 2>/dev/null), kernel $(uname -r)"
    if [ "$stay_awake_owned" = 1 ]; then
        echo "launcher: holding $stay"
    else
        echo "launcher: $stay was already there; leaving it alone"
    fi
    echo "launcher: CPU governor $(cat /sys/devices/system/cpu/cpu0/cpufreq/scaling_governor 2>/dev/null) (not changed)"
    if pidof MainUI >/dev/null 2>&1; then
        echo "launcher: MainUI is running"
    else
        echo "launcher: MainUI is not running"
    fi
    echo "launcher: playback device before start: $(head -n 1 /proc/asound/card0/pcm0p/sub0/status 2>/dev/null)"
    echo "launcher: args.txt: ${extra:-(none)}"
} >>"$log"

bin=$here/$prog
# FAT32 has no exec bits, but the stock SD-card mount shows every file as executable, which is
# how other apps run their programs from here too. Should that ever change, run a copy in /tmp.
if [ ! -x "$bin" ]; then
    echo "launcher: $bin is not executable here; running a copy from $tmp" >>"$log"
    cp "$bin" "$tmp/$prog" && chmod 755 "$tmp/$prog" && bin=$tmp/$prog
fi

# Started by NamiReel/launch.sh: the program learns where its app folder is, for updates.
if [ -n "${1:-}" ]; then
    set -- --app-root "$root"
else
    set --
fi
# $extra is split into words on purpose.
"$bin" --fullscreen --data "$data" --assets "$here/assets" "$@" $extra >>"$log" 2>&1
rc=$?
echo "$(date '+%F %T') launcher: $prog exited with $rc" >>"$log"
exit "$rc"
