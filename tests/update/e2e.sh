#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Updates from end to end, on Linux, against a temporary folder standing in for the SD card:
#
#   the real launcher (packaging/launch.sh) and run.sh, under BusyBox ash when there is one
#   (else dash); the real updater (namireel --update-tool, the same code as the updates card),
#   with the real curl and tar, fetching file:// addresses (allowed for tests only); and the
#   real release tool (tools/release.py) making the archives and lane files.
#
# The versions it installs hold a stand-in program, a shell script that does what the test says:
# come up, crash, quit early, or cut the power. The cases:
#
#   a fresh install starts; an update is checked, installed, and taken up; the power is cut at
#   every step of the launcher's switch and of going back, and the next launch finishes it; a
#   version that crashes at start twice is gone back from, said so, and not offered again; a
#   version cut off by the power before it came up, twice, the same; quitting before coming up
#   does not count; going back by hand; a damaged download, a version that fails its self-test,
#   a path outside the app in the archive, a garbage lane file, and a downgrade change nothing; a
#   full card (when the system lets a test mount a small tmpfs); the updater killed at random
#   points; update/current missing or garbled. Throughout, the player's tapes, samples,
#   patches, exports, state.json, and args.txt must not change.
#
# Usage: sh tests/update/e2e.sh NAMIREEL_PROGRAM PROJECT_DIR [SHELL]
#
# On the Brick Pro, which has no Python, the releases are made beforehand on Linux:
#   NR_E2E_PREPARE_TO=DIR sh e2e.sh PROGRAM PROJECT   makes every release this test uses in DIR
#   NR_E2E_PREPARED=DIR NR_E2E_DIR=/tmp/... sh e2e.sh PROGRAM PROJECT sh   uses them
# PROJECT then needs only packaging/launch.sh, packaging/run.sh, third_party/cacert/cacert.pem,
# and this file. NR_E2E_NOISE sets the size of each version's filler file (300000 bytes).
set -u
prog=$1
proj=$2
shell_=${3:-}
if [ -z "$shell_" ]; then
    if command -v busybox >/dev/null 2>&1; then
        shell_="busybox ash"
    elif [ -x "$HOME/work/deps/busybox/usr/bin/busybox" ]; then
        shell_="$HOME/work/deps/busybox/usr/bin/busybox ash"
    else
        shell_=dash
    fi
fi
prepared=${NR_E2E_PREPARED:-}
prepare_to=${NR_E2E_PREPARE_TO:-}
noise=${NR_E2E_NOISE:-300000}
have_python=0
command -v python3 >/dev/null 2>&1 && have_python=1
if [ -z "$prepared" ] && [ "$have_python" = 0 ]; then
    echo "e2e: python3 is needed (tools/release.py), or NR_E2E_PREPARED"
    exit 1
fi
command -v curl >/dev/null 2>&1 || { echo "e2e: curl is needed"; exit 1; }

if [ -n "${NR_E2E_DIR:-}" ]; then
    T=$NR_E2E_DIR
    rm -rf "$T"
    mkdir -p "$T"
else
    T=$(mktemp -d /tmp/nr-e2e.XXXXXX)
fi
trap 'rm -rf "$T"' EXIT
echo "e2e: the launcher runs under: $shell_; work in $T${prepared:+; releases made beforehand in $prepared}"

pass=0
fail=0
ok() { pass=$((pass + 1)); echo "ok   $*"; }
bad() { fail=$((fail + 1)); echo "FAIL $*"; }
expect() { # DESCRIPTION COMMAND...
    d_=$1
    shift
    if "$@"; then ok "$d_"; else bad "$d_"; fi
}
same() { [ "$1" = "$2" ] || { echo "     got [$1], wanted [$2]"; return 1; }; }

sd=$T/sd
root=$sd/Apps/NamiReel
data=$sd/NamiReel
web=$T/web
fake=$T/fake
mkdir -p "$T/tmp" "$web" "$fake"
export NAMIREEL_DATA="$data" NAMIREEL_TMP="$T/tmp" NAMIREEL_SH="$shell_" NAMIREEL_FAKE="$fake"

# ---- versions with a stand-in program ----
# make_dist VERSION: a staged folder as packaging/stage.sh makes it, in $T/dist-VERSION/NamiReel.
make_dist() {
    v=$1
    d=$T/dist-$v/NamiReel
    s=$d/v$v
    rm -rf "$T/dist-$v"
    mkdir -p "$s/assets/fonts" "$s/licenses" "$d/update"
    cp "$proj/packaging/launch.sh" "$d/launch.sh"
    printf '{\n    "label": "NamiReel",\n    "icon": "icon.png",\n    "launch": "launch.sh",\n    "description": "test"\n}\n' >"$d/config.json"
    printf 'icon' >"$d/icon.png"
    printf 'readme\n' >"$d/README.txt"
    printf '#--audio-period 128\n' >"$d/args-example.txt"
    printf '%s\n' "$v" >"$d/update/current"
    sed "s/@PROG@/namireel/g" "$proj/packaging/run.sh" >"$s/run.sh"
    cat >"$s/namireel" <<EOF
#!/bin/sh
# A stand-in for namireel $v: \$NAMIREEL_FAKE/behaviour-$v says what it does.
v=$v
EOF
    cat >>"$s/namireel" <<'EOF'
b=$(cat "$NAMIREEL_FAKE/behaviour-$v" 2>/dev/null)
case ${1:-} in
--version) echo "NamiReel $v"; exit 0 ;;
--self-test-input)
    [ "$b" = selftest-fails ] && { echo "self-test: FAILED"; exit 1; }
    [ "$b" = slow-selftest ] && sleep 1
    echo "self-test: ok"; exit 0 ;;
esac
root=
while [ $# -gt 0 ]; do
    [ "$1" = --app-root ] && root=$2
    shift
done
echo "$v" >>"$NAMIREEL_FAKE/runs"
case $b in
crash) kill -SEGV $$ ;;
quit-early) exit 0 ;;
powercut)
    # Everything stops at once: the launcher (run.sh's parent), run.sh, and this.
    launcher=$(cut -d' ' -f4 "/proc/$PPID/stat")
    kill -9 "$launcher" "$PPID" $$ ;;
*)
    printf '%s\n' "$v" >"$root/update/up"
    exit 0 ;;
esac
EOF
    printf 'font' >"$s/assets/fonts/a.ttf"
    # Something of a size, so a small card fills up.
    head -c "$noise" /dev/urandom >"$s/assets/noise.bin"
    printf 'licence\n' >"$s/licenses/NamiReel-GPL-3.0.txt"
    cp "$proj/third_party/cacert/cacert.pem" "$s/cacert.pem"
    printf 'version=%s\nupdate_url=https://example.invalid/namireel/update\n' "$v" >"$s/build.txt"
    chmod 755 "$d/launch.sh" "$s/run.sh" "$s/namireel"
    (cd "$s" && find . -type f ! -name MANIFEST | sed 's|^\./||' | LC_ALL=C sort | while IFS= read -r f; do sha256sum "$f"; done >MANIFEST)
}

# make_evil DIR: DIR/evil.tar.gz, a release of 0.8.8 with one more entry that climbs out of the app
# folder to the player's state.json.
make_evil() {
    make_dist 0.8.8
    rm -rf "$T/evil"
    mkdir -p "$T/evil"
    cp -a "$T/dist-0.8.8/NamiReel" "$T/evil/NamiReel"
    python3 - "$T/evil" "$1/evil.tar.gz" <<'EOF'
import io, sys, tarfile
src, out = sys.argv[1], sys.argv[2]
with tarfile.open(out, "w:gz") as t:
    t.add(src + "/NamiReel", arcname="NamiReel")
    data = b"overwritten"
    info = tarfile.TarInfo("NamiReel/../../NamiReel/state.json")
    info.size = len(data)
    t.addfile(info, io.BytesIO(data))
EOF
}

# publish VERSION [LANE]: release.py makes the archive and lane file; the download address is then
# pointed at the file here (the tool writes only https:// ones).
publish() {
    v=$1
    lane=${2:-test}
    if [ -n "$prepared" ]; then
        rm -rf "$T/out-$v"
        cp -a "$prepared/out-$v" "$T/out-$v"
    else
        make_dist "$v"
        printf 'what is new in %s\nline two\nline three\n' "$v" >"$T/notes"
        python3 "$proj/tools/release.py" cut --dist "$T/dist-$v/NamiReel" --out "$T/out-$v" --notes "$T/notes" \
            --release-base https://example.invalid/releases/download >"$T/release.log" 2>&1 ||
            { cat "$T/release.log"; return 1; }
    fi
    mkdir -p "$web/dl/v$v"
    cp "$T/out-$v/namireel-$v-brick.tar.gz" "$web/dl/v$v/"
    if [ "$lane" = stable ] && [ -z "$prepared" ]; then
        python3 "$proj/tools/release.py" promote --out "$T/out-$v" >>"$T/release.log" 2>&1 || { cat "$T/release.log"; return 1; }
    fi
    sed "s|https://example.invalid/releases/download|file://$web/dl|" "$T/out-$v/$lane.json" >"$web/$lane.json"
}

launch() { # [DIE_AT]: runs the launcher as MainUI would; its exit status
    if [ -n "${1:-}" ]; then
        NAMIREEL_DIE_AT=$1 $shell_ "$root/launch.sh" >/dev/null 2>&1
    else
        $shell_ "$root/launch.sh" >/dev/null 2>&1
    fi
}
tool() { # COMMAND [options]: the updater, headless
    t_=$1
    shift
    "$prog" --update-tool "$t_" --app-root "$root" --data "$data" --update-url "file://$web" --allow-file "$@" >"$T/tool.log" 2>&1
}
st() { head -n 1 "$root/update/$1" 2>/dev/null; }
last_run() { tail -n 1 "$fake/runs" 2>/dev/null; }
runs_since() { tail -n +"$(( $1 + 1 ))" "$fake/runs" 2>/dev/null | tr '\n' ' ' | sed 's/ $//'; }
run_count() { if [ -f "$fake/runs" ]; then wc -l <"$fake/runs" | tr -d ' '; else echo 0; fi; }
behave() { printf '%s\n' "$2" >"$fake/behaviour-$1"; }
whole() { [ -s "$root/v$1/run.sh" ] && [ -s "$root/v$1/namireel" ] && [ -s "$root/v$1/MANIFEST" ]; }
clean() { [ ! -e "$root/update/journal" ] && [ ! -e "$root/update/pending" ] && [ -z "$(ls "$root/update" | grep '\.tmp$')" ]; }
snapshot() { rm -rf "$T/snap-$1"; cp -a "$sd" "$T/snap-$1"; cp "$fake/runs" "$T/snap-$1.runs" 2>/dev/null || :; }
restore() {
    rm -rf "$sd"
    cp -a "$T/snap-$1" "$sd"
    if [ -f "$T/snap-$1.runs" ]; then cp "$T/snap-$1.runs" "$fake/runs"; else rm -f "$fake/runs"; fi
}
player_sum() {
    (cd "$sd" && find NamiReel/tapes NamiReel/samples NamiReel/patches NamiReel/exports NamiReel/state.json \
        Apps/NamiReel/args.txt Apps/NamiReel/lane.txt -type f -exec sha256sum {} \; | LC_ALL=C sort -k 2) | sha256sum
}
nothing_in() { # FOLDER...: each is empty or not there
    for d_ in "$@"; do
        if [ -n "$(ls -A "$d_" 2>/dev/null)" ]; then
            echo "     left in $d_: $(ls -A "$d_" | tr '\n' ' ')"
            return 1
        fi
    done
}

# ---- making the releases beforehand, for a device without Python ----
if [ -n "$prepare_to" ]; then
    rm -rf "$prepare_to"
    mkdir -p "$prepare_to"
    for v in 0.8.0 0.7.9 0.8.1 0.8.2 0.8.3 0.8.4 0.8.5 0.8.6 0.8.7 0.8.9 0.8.10; do
        publish "$v" || exit 1
        cp -a "$T/out-$v" "$prepare_to/out-$v"
    done
    make_evil "$prepare_to"
    echo "e2e: releases made in $prepare_to"
    exit 0
fi

# ---- a card with 0.8.0 on it, and the player's things ----
make_dist 0.8.0
mkdir -p "$sd/Apps"
cp -a "$T/dist-0.8.0/NamiReel" "$root"
mkdir -p "$data/tapes/reef wave/takes" "$data/samples" "$data/patches" "$data/exports"
printf '{"tape":1}' >"$data/tapes/reef wave/project.json"
head -c 5000 /dev/urandom >"$data/tapes/reef wave/takes/take-1.wav"
printf 'wav' >"$data/samples/kick.wav"
printf '{}' >"$data/patches/pad.json"
printf 'mix' >"$data/exports/reef wave.wav"
printf '{"lastTape":"reef wave"}' >"$data/state.json"
echo '--audio-period 128' >"$root/args.txt"
printf 'test\n' >"$root/lane.txt"
before=$(player_sum)

# ---- 1. it starts ----
launch
expect "a fresh card starts 0.8.0 (exit 0)" same "$?" 0
expect "... and ran 0.8.0" same "$(last_run)" 0.8.0
expect "... and nothing is on trial" test ! -e "$root/update/trial"
expect "... and its copy in /tmp is gone" test -z "$(ls "$T/tmp" | grep namireel-launch)"
expect "... and the log says so" grep -q "starting 0.8.0" "$data/logs/launcher.log"
expect "... and run.sh kept its log" grep -q "launcher: namireel from" "$data/logs/namireel.log"

# ---- 2. the lane: garbage, nothing newer, a downgrade ----
printf 'garbage, not JSON' >"$web/test.json"
tool check
expect "a garbage lane file is no answer (exit 4)" same "$?" 4
publish 0.8.0
tool check
expect "the same version is nothing newer (exit 3)" same "$?" 3
publish 0.7.9
tool check
expect "an older version is never offered (exit 3)" same "$?" 3
rm -f "$web/test.json"
tool check
expect "no lane file at all is no answer (exit 4)" same "$?" 4
expect "... and leaves nothing in the data folder" test -z "$(ls "$data/update" 2>/dev/null | grep -v '^download$')"

# ---- 3. an update: checked, installed, taken up ----
publish 0.8.1
tool check
expect "0.8.1 is offered on the test lane (lane.txt)" same "$?" 0
expect "... with its notes" grep -q "note: what is new in 0.8.1" "$T/tool.log"
tool install
expect "installing 0.8.1 works (exit 0)" same "$?" 0
expect "... it is whole beside 0.8.0" whole 0.8.1
expect "... pending says install 0.8.1" same "$(st pending)" "install 0.8.1"
expect "... current is still 0.8.0" same "$(st current)" 0.8.0
expect "... the download and the unpacked copy are gone" nothing_in "$data/update/download" "$data/update/unpack"
snapshot installed
launch
expect "the launcher takes it up and starts 0.8.1" same "$(last_run)" 0.8.1
expect "... current 0.8.1, previous 0.8.0" same "$(st current) $(st previous)" "0.8.1 0.8.0"
expect "... it came up, so its trial is over" test ! -e "$root/update/trial"
expect "... and nothing is left half done" clean
expect "... both versions are whole" sh -c "[ -s '$root/v0.8.0/namireel' ] && [ -s '$root/v0.8.1/namireel' ]"
expect "... the player's things are as they were" same "$(player_sum)" "$before"
snapshot on081

# Promoting it to the stable lane names the very same download.
if [ "$have_python" = 1 ] && [ -z "$prepared" ]; then
python3 "$proj/tools/release.py" promote --out "$T/out-0.8.1" >"$T/release.log" 2>&1
expect "release.py promote makes stable.json" same "$?" 0
only_lane_differs() {
    python3 - "$1" "$2" <<'EOF'
import json, sys
a = json.load(open(sys.argv[1]))
b = json.load(open(sys.argv[2]))
la, lb = a.pop("lane"), b.pop("lane")
sys.exit(0 if a == b and la == "test" and lb == "stable" else 1)
EOF
}
expect "... which differs from test.json in its lane alone" only_lane_differs "$T/out-0.8.1/test.json" "$T/out-0.8.1/stable.json"
python3 "$proj/tools/release.py" check "$T/out-0.8.1/stable.json" --lane stable >"$T/release.log" 2>&1
expect "... and reads as the app would read it" same "$?" 0
python3 "$proj/tools/release.py" check "$T/out-0.8.1/stable.json" --lane test >"$T/release.log" 2>&1
expect "... and is refused as a test lane file" same "$?" 1
expect "the archive is made the same way twice" sh -c "python3 '$proj/tools/release.py' cut --dist '$T/dist-0.8.1/NamiReel' --out '$T/again' --notes '$T/notes' --release-base https://example.invalid/releases/download >/dev/null && cmp -s '$T/again/namireel-0.8.1-brick.tar.gz' '$T/out-0.8.1/namireel-0.8.1-brick.tar.gz'"
fi

# ---- 4. the power cut at every step of the switch ----
for step in switch-1 switch-2 switch-3 switch-4 switch-5 switch-6 switch-7 after-run; do
    restore installed
    launch "$step"
    rc=$?
    n=$(run_count)
    launch
    rc2=$?
    expect "power cut at $step: the next launch starts 0.8.1 (exit $rc then $rc2)" same "$(last_run) $rc2" "0.8.1 0"
    expect "... current 0.8.1, previous 0.8.0, nothing half done" sh -c "[ '$(st current) $(st previous)' = '0.8.1 0.8.0' ]"
    expect "... clean" clean
    expect "... no trial left" test ! -e "$root/update/trial"
    expect "... the player's things are as they were" same "$(player_sum)" "$before"
    expect "... both versions whole" sh -c "[ -s '$root/v0.8.0/namireel' ] && [ -s '$root/v0.8.1/namireel' ]"
done

# ---- 5. going back by hand, and the power cut at every step of it ----
restore on081
tool back
expect "asking to go back works (exit 0)" same "$?" 0
expect "... pending says back" same "$(st pending)" back
snapshot backasked
for step in "" back-1 back-2 back-3 back-4 back-5 back-6 back-7; do
    restore backasked
    if [ -n "$step" ]; then launch "$step"; fi
    launch
    expect "going back${step:+ (power cut at $step)}: 0.8.0 runs" same "$(last_run)" 0.8.0
    expect "... current 0.8.0, previous 0.8.1, 0.8.1 skipped" sh -c "[ '$(st current) $(st previous)' = '0.8.0 0.8.1' ] && grep -qx 0.8.1 '$root/update/skip'"
    expect "... the note for the app" same "$(st note)" "back 0.8.1 0.8.0 hand"
    expect "... clean" clean
done
tool check
expect "a version gone back from is not offered again (exit 3)" same "$?" 3

# ---- 6. a version that crashes at start, twice ----
restore on081
behave 0.8.2 crash
publish 0.8.2
tool install
expect "0.8.2 installs (it passes its self-test)" same "$?" 0
n=$(run_count)
launch
expect "it crashes twice, and the launcher goes back to 0.8.1 in the same launch" same "$(runs_since "$n")" "0.8.2 0.8.2 0.8.1"
expect "... current 0.8.1, previous 0.8.2, 0.8.2 skipped" sh -c "[ '$(st current) $(st previous)' = '0.8.1 0.8.2' ] && grep -qx 0.8.2 '$root/update/skip'"
expect "... and the note says it went back by itself" same "$(st note)" "back 0.8.2 0.8.1 auto"
expect "... clean" clean
tool check
expect "0.8.2 is not offered again (exit 3)" same "$?" 3
behave 0.8.3 ok
publish 0.8.3
tool check
expect "the version after it is (exit 0)" same "$?" 0
tool install
launch
expect "0.8.3 runs, and 0.8.2 is cleared away" sh -c "[ '$(last_run)' = 0.8.3 ] && [ ! -e '$root/v0.8.2' ] && [ '$(st previous)' = 0.8.1 ]"
snapshot on083

# ---- 7. a new version cut off by the power before it comes up, twice ----
behave 0.8.4 powercut
publish 0.8.4
tool install
expect "0.8.4 installs" same "$?" 0
launch
expect "first start of 0.8.4: the power goes" same "$(st trial)" "0.8.4 1"
launch
expect "second start: the power goes again" same "$(st trial)" "0.8.4 2"
n=$(run_count)
launch
expect "the third launch goes back to 0.8.3 without trying 0.8.4 again" same "$(runs_since "$n")" "0.8.3"
expect "... and says so" same "$(st note)" "back 0.8.4 0.8.3 auto"

# ---- 8. quitting before it is up does not count ----
restore on083
behave 0.8.5 quit-early
publish 0.8.5
tool install
launch
launch
launch
expect "quitting early three times leaves 0.8.5 on trial, not gone back from" sh -c "[ '$(st current)' = 0.8.5 ] && [ '$(st trial)' = '0.8.5 0' ]"
behave 0.8.5 ok
launch
expect "... and once it comes up the trial is over" sh -c "[ '$(st current)' = 0.8.5 ] && [ ! -e '$root/update/trial' ]"

# ---- 9. installs that must change nothing ----
restore on083
publish 0.8.6
# One byte in the middle changed: the same size, another SHA-256.
f_=$web/dl/v0.8.6/namireel-0.8.6-brick.tar.gz
half_=$(( $(wc -c <"$f_") / 2 ))
cp "$f_" "$T/undamaged.tgz"
printf 'x' | dd of="$f_" bs=1 seek="$half_" conv=notrunc 2>/dev/null
if cmp -s "$f_" "$T/undamaged.tgz"; then printf 'y' | dd of="$f_" bs=1 seek="$half_" conv=notrunc 2>/dev/null; fi
tool install
expect "a damaged download is refused (exit 1)" same "$?" 1
expect "... it says why" grep -q "damaged" "$T/tool.log"
expect "... no new version, nothing pending" sh -c "[ ! -e '$root/v0.8.6' ] && [ ! -e '$root/update/pending' ]"
expect "... nothing left in the data folder" nothing_in "$data/update/download" "$data/update/unpack"

behave 0.8.7 selftest-fails
publish 0.8.7
tool install
expect "a version that fails its self-test is refused" same "$?" 1
expect "... it says why" grep -q "did not pass its checks" "$T/tool.log"
expect "... and is not kept" sh -c "[ ! -e '$root/v0.8.7' ] && [ ! -e '$root/update/pending' ] && [ ! -e '$data/update/unpack' ]"

# An archive with a path that climbs out of the app folder.
if [ -n "$prepared" ]; then cp "$prepared/evil.tar.gz" "$T/evil.tar.gz"; else make_evil "$T"; fi
mkdir -p "$web/dl/v0.8.8"
cp "$T/evil.tar.gz" "$web/dl/v0.8.8/namireel-0.8.8-brick.tar.gz"
printf '{"format": 1, "app": "namireel", "platform": "brick", "lane": "test", "version": "0.8.8", "notes": ["evil"], "url": "file://%s/dl/v0.8.8/namireel-0.8.8-brick.tar.gz", "size": %s, "sha256": "%s"}' \
    "$web" "$(wc -c <"$T/evil.tar.gz" | tr -d ' ')" "$(sha256sum "$T/evil.tar.gz" | cut -d' ' -f1)" >"$web/test.json"
tool install
expect "an archive with a path outside the app is refused before unpacking" sh -c "[ \$(grep -c 'outside NamiReel' '$T/tool.log') -ge 1 ] && [ ! -e '$root/v0.8.8' ] && [ ! -e '$data/update/unpack' ]"
expect "... the player's state.json is untouched" sh -c "! grep -q overwritten '$data/state.json'"

# ---- 10. a full card ----
restore on083
publish 0.8.9
if unshare -rm true 2>/dev/null; then
    mkdir -p "$data/update"
    unshare -rm sh -c "mount -t tmpfs -o size=200k tmpfs '$data/update' && '$prog' --update-tool install --app-root '$root' --data '$data' --update-url 'file://$web' --allow-file" >"$T/tool.log" 2>&1
    rc=$?
    expect "a card too full for the download refuses (exit $rc)" same "$rc" 1
    expect "... and says so" grep -q "not enough room" "$T/tool.log"
    # Room for the download, but the unpacking runs out.
    mkdir -p "$data/update/unpack"
    unshare -rm sh -c "mount -t tmpfs -o size=64k tmpfs '$data/update/unpack' && '$prog' --update-tool install --app-root '$root' --data '$data' --update-url 'file://$web' --allow-file" >"$T/tool.log" 2>&1
    rc=$?
    expect "a card that fills up while unpacking fails cleanly (exit $rc)" same "$rc" 1
    expect "... with tar's word for it" grep -q "tar could not unpack" "$T/tool.log"
    expect "... and changes nothing" sh -c "[ ! -e '$root/v0.8.9' ] && [ ! -e '$root/update/pending' ] && [ '$(st current)' = 0.8.3 ]"
    launch
    expect "... and the launcher still starts 0.8.3" same "$(last_run)" 0.8.3
else
    echo "skip a full card: this system does not let a test mount a small tmpfs (unshare -rm)"
fi

# ---- 10b. a card that cannot be written at all: the launcher must still start something, once ----
ro_launch() { # runs the launcher with update/ read-only, and not for ever
    timeout 30 unshare -rm sh -c "mount --bind '$root/update' '$root/update' && mount -o remount,bind,ro '$root/update' && $shell_ '$root/launch.sh'" >/dev/null 2>&1
}
if unshare -rm sh -c "mkdir -p '$T/ro' && mount --bind '$T/ro' '$T/ro' && mount -o remount,bind,ro '$T/ro' && ! touch '$T/ro/x'" 2>/dev/null; then
    restore on081
    behave 0.8.2 ok
    publish 0.8.2
    tool install
    expect "0.8.2 is installed and waits for the launcher" same "$(st pending)" "install 0.8.2"
    snapshot ro082
    n=$(run_count)
    ro_launch
    rc=$?
    expect "a waiting install on a card that cannot be written: the launcher ends (exit $rc)" same "$rc" 0
    expect "... having started 0.8.1 once, not over and over" same "$(runs_since "$n")" "0.8.1"
    expect "... and changed nothing" sh -c "[ '$(st current)' = 0.8.1 ] && [ '$(st pending)' = 'install 0.8.2' ] && [ ! -e '$root/update/journal' ]"
    launch
    expect "... and once the card can be written again, 0.8.2 starts" same "$(last_run)" 0.8.2

    # A new version that failed twice, and the going back cannot be written.
    restore ro082
    rm -f "$root/update/pending"
    printf '0.8.2\n' >"$root/update/current"
    printf '0.8.1\n' >"$root/update/previous"
    printf '0.8.2 2\n' >"$root/update/trial"
    n=$(run_count)
    ro_launch
    rc=$?
    expect "going back on a card that cannot be written: the launcher ends (exit $rc)" same "$rc" 0
    expect "... having run the previous version once" same "$(runs_since "$n")" "0.8.1"
    expect "... with nothing changed" sh -c "[ '$(st current) $(st previous)' = '0.8.2 0.8.1' ] && [ '$(st trial)' = '0.8.2 2' ]"
    n=$(run_count)
    launch
    expect "... and once the card can be written again, it goes back properly" sh -c "[ '$(st current) $(st previous)' = '0.8.1 0.8.2' ] && grep -qx 0.8.2 '$root/update/skip'"
    expect "... and 0.8.1 runs" same "$(runs_since "$n")" "0.8.1"
else
    echo "skip a card that cannot be written: this system does not let a test mount read-only (unshare -rm)"
fi

# ---- 11. the updater killed at random points, then the launcher, then installing again ----
behave 0.8.10 slow-selftest
publish 0.8.10
for delay in 0.05 0.15 0.3 0.6 0.9 1.2; do
    restore on083
    "$prog" --update-tool install --app-root "$root" --data "$data" --update-url "file://$web" --allow-file >/dev/null 2>&1 &
    pid=$!
    sleep "$delay"
    kill -9 "$pid" 2>/dev/null
    wait "$pid" 2>/dev/null
    if command -v pkill >/dev/null 2>&1; then pkill -9 -f "v0.8.10/namireel --self-test-input" 2>/dev/null; else sleep 1.2; fi
    launch
    r_=$(last_run)
    expect "updater killed after ${delay}s: the next launch starts a whole version ($r_)" sh -c "[ '$r_' = 0.8.3 ] || [ '$r_' = 0.8.10 ]"
    expect "... nothing half done" clean
    if [ "$r_" = 0.8.3 ]; then
        tool install
        expect "... and installing again works" same "$?" 0
        launch
        expect "... and 0.8.10 runs" same "$(last_run)" 0.8.10
    fi
done

# ---- 12. update/current missing or garbled ----
restore on083
printf 'garbage\n' >"$root/update/current"
launch
expect "a garbled current: the previous version runs" same "$(last_run)" 0.8.1
expect "... and current is mended" same "$(st current)" 0.8.1
restore on083
rm -f "$root/update/current" "$root/update/previous"
launch
expect "no current and no previous: the newest whole version runs" same "$(last_run)" 0.8.3
restore on083
rm -f "$root/update/current"
printf '0.8.3\n' >"$root/update/current.tmp"
launch
expect "a rename cut off by the power: current.tmp is used" same "$(last_run)" 0.8.3
restore on083
rm -f "$root/v0.8.3/namireel"
launch
expect "the current version broken on the card: the previous one runs" same "$(last_run)" 0.8.1

# ---- the player's things, all along ----
expect "tapes, samples, patches, exports, state.json, args.txt, lane.txt are as they were" same "$(player_sum)" "$before"

echo "e2e: $pass passed, $fail failed (shell: $shell_)"
[ "$fail" -eq 0 ]
