#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# NamiReel's launcher for the TrimUI Brick Pro's stock firmware: /mnt/SDCARD/Apps/NamiReel/
# launch.sh, which MainUI starts. It chooses which version of the app runs, changes versions
# when the app has installed an update or asks to go back, and goes back by itself when a new
# version does not come up. It is never replaced by an update, so it is kept small.
#
# The app folder (src/update/app_folder.h has the same list):
#
#   launch.sh, config.json, icon.png, README.txt, args-example.txt; args.txt and lane.txt (the
#   player's: never touched)
#   v<version>/       one version, whole: namireel, run.sh, assets/, cacert.pem, MANIFEST, ...
#   update/current    the version that runs
#   update/previous   the one kept to go back to
#   update/pending    from the app: "install <version>" (already in v<version>/, checked) or "back"
#   update/trial      "<version> <starts>": a new version not yet seen to come up
#   update/up         from the app: "<version>", written once it is up and running
#   update/skip       versions gone back from: never offered by themselves again
#   update/note       "back <from> <to> auto|hand", for the app to say once
#   update/journal    what this script is changing, so a change cut off by the power is made
#                     again from the start at the next launch
#
# Every file is written whole to <name>.tmp, flushed, and renamed over the old one. No folder is
# ever renamed while it is the one that runs, and NamiReel/ itself is never renamed: a version
# changes by rewriting update/current, so whenever the power is cut the folder still holds this
# launcher and at least one whole version. If current is missing or names a version that is not
# whole, the previous one runs, or else the newest whole one.
#
# A new version is on trial until it writes update/up (it does so after two seconds of running).
# A start that ends before that, by a crash or the power, counts against it; after two such
# starts the launcher goes back to the previous version and leaves a note the app shows. A
# version that fails at once is started again straight away, so the player never needs to
# launch it twice. Quitting normally before it is up does not count.
#
# The script runs from a copy in /tmp, so nothing it reads can change under it.
#
# NAMIREEL_DATA (the data folder), NAMIREEL_TMP (/tmp), NAMIREEL_SH (the shell), and
# NAMIREEL_DIE_AT (a step at which to stop dead, as a power cut would) are for the tests in
# tests/update/e2e.sh; none is ever set on a device.
sh_=${NAMIREEL_SH:-/bin/sh}
if [ -z "${NAMIREEL_LAUNCH_COPY:-}" ]; then
    root=$(cd "$(dirname "$0")" && pwd) || exit 1
    copy=${NAMIREEL_TMP:-/tmp}/namireel-launch.$$.sh
    if cp "$0" "$copy" 2>/dev/null; then
        NAMIREEL_LAUNCH_COPY=$copy
        export NAMIREEL_LAUNCH_COPY
        exec $sh_ "$copy" "$root"
    fi
    # No copy could be made: carry on from here.
else
    root=$1
    rm -f "$NAMIREEL_LAUNCH_COPY"
fi
unset NAMIREEL_LAUNCH_COPY
[ -d "$root" ] || exit 1

upd=$root/update
data=${NAMIREEL_DATA:-/mnt/SDCARD/NamiReel}
log=$data/logs/launcher.log
mkdir -p "$upd" "$data/logs" 2>/dev/null
if [ -f "$log" ] && [ "$(wc -c <"$log")" -gt 100000 ]; then
    tail -n 300 "$log" >"$log.tmp" && mv -f "$log.tmp" "$log"
fi

say() {
    echo "$(date '+%F %T') launcher: $*" >>"$log" 2>/dev/null
}

die_at() {
    if [ "${NAMIREEL_DIE_AT:-}" = "$1" ]; then
        say "test: stopping dead at $1"
        kill -9 $$
    fi
}

is_version() {
    case $1 in
    '' | *[!0-9.]* | .* | *. | *..*) return 1 ;;
    esac
    return 0
}

# The first line of a file if it is a version, else nothing.
version_in() {
    vi_=$(head -n 1 "$1" 2>/dev/null | tr -d '\r\t ')
    if is_version "$vi_"; then echo "$vi_"; fi
}

# A version state file; when the file itself is gone, its .tmp (a rename cut off by the power).
read_state() {
    rs_=$(version_in "$upd/$1")
    if [ -z "$rs_" ] && [ ! -f "$upd/$1" ]; then rs_=$(version_in "$upd/$1.tmp"); fi
    echo "$rs_"
}

first_line() {
    head -n 1 "$1" 2>/dev/null | tr -d '\r'
}

# put NAME TEXT...: written whole, flushed, then renamed over the old file, and flushed again.
put() {
    p_=$upd/$1
    shift
    printf '%s\n' "$*" >"$p_.tmp" && sync && mv -f "$p_.tmp" "$p_" && sync
}

drop() {
    for d_ in "$@"; do rm -f "$upd/$d_"; done
    sync
}

# A version that can run: its folder holds run.sh, the program, and its MANIFEST.
slot_ok() {
    is_version "$1" && [ -s "$root/v$1/run.sh" ] && [ -s "$root/v$1/namireel" ] && [ -s "$root/v$1/MANIFEST" ]
}

# True when version $1 is higher than $2.
newer() {
    a_=$1
    b_=$2
    while [ -n "$a_" ] || [ -n "$b_" ]; do
        x_=${a_%%.*}
        y_=${b_%%.*}
        [ -n "$x_" ] || x_=0
        [ -n "$y_" ] || y_=0
        [ "$x_" -gt "$y_" ] && return 0
        [ "$x_" -lt "$y_" ] && return 1
        case $a_ in *.*) a_=${a_#*.} ;; *) a_= ;; esac
        case $b_ in *.*) b_=${b_#*.} ;; *) b_= ;; esac
    done
    return 1
}

add_skip() {
    if grep -qxF "$1" "$upd/skip" 2>/dev/null; then return 0; fi
    { cat "$upd/skip" 2>/dev/null; echo "$1"; } >"$upd/skip.tmp" && sync && mv -f "$upd/skip.tmp" "$upd/skip" && sync
}

clear_trash() {
    for t_ in "$root"/trash-*; do
        [ -e "$t_" ] || continue
        rm -rf "$t_"
    done
    sync
}

# Every version folder but the current and the previous is put aside and removed.
prune() {
    k1_=$(read_state current)
    k2_=$(read_state previous)
    for f_ in "$root"/v*; do
        [ -d "$f_" ] || continue
        n_=${f_##*/v}
        is_version "$n_" || continue
        if [ "$n_" = "$k1_" ] || [ "$n_" = "$k2_" ]; then continue; fi
        say "removing $n_: neither the current nor the previous version"
        mv "$f_" "$root/trash-v$n_" 2>/dev/null && sync
    done
    clear_trash
}

# switch_to FROM TO: TO becomes current, on trial; FROM ("-" for none) becomes previous.
switch_to() {
    sf_=$1
    st_=$2
    say "switching from $sf_ to $st_"
    put journal "switch $sf_ $st_" || return 1
    die_at switch-1
    if [ "$sf_" != "$st_" ] && slot_ok "$sf_"; then put previous "$sf_"; fi
    die_at switch-2
    put current "$st_"
    die_at switch-3
    put trial "$st_ 0"
    die_at switch-4
    drop up pending
    die_at switch-5
    drop journal
    die_at switch-6
    prune
    die_at switch-7
}

# go_back FROM TO HOW: TO becomes current again; FROM is kept as previous and never offered by itself
# again; HOW (auto, hand) goes into the note for the app.
go_back() {
    bf_=$1
    bt_=$2
    say "going back from $bf_ to $bt_ ($3)"
    put journal "back $bf_ $bt_ $3" || return 1
    die_at back-1
    put previous "$bf_"
    die_at back-2
    put current "$bt_"
    die_at back-3
    add_skip "$bf_"
    die_at back-4
    put note "back $bf_ $bt_ $3"
    die_at back-5
    drop trial up pending
    die_at back-6
    drop journal
    die_at back-7
}

# A change the power cut off is made again from the start; every step can be made twice.
finish_journal() {
    j_=$(first_line "$upd/journal")
    [ -n "$j_" ] || return 0
    say "finishing what the last launch began: $j_"
    set -- $j_
    case ${1:-} in
    switch)
        if [ $# -eq 3 ] && slot_ok "$3"; then switch_to "$2" "$3"; return; fi
        ;;
    back)
        if [ $# -eq 4 ] && slot_ok "$3"; then go_back "$2" "$3" "$4"; return; fi
        ;;
    esac
    say "the journal cannot be finished; leaving it"
    drop journal
}

# A request that cannot be acted on goes. If even that fails (a card that cannot be written),
# it is not looked at again in this launch, so the app is not started over and over for it.
give_up_pending() {
    drop pending
    if [ -e "$upd/pending" ]; then pending_stuck=1; fi
}

# What the app asked for when it quit (or before the power went).
take_pending() {
    tp_=$(first_line "$upd/pending")
    [ -n "$tp_" ] || return 0
    cur=$(read_state current)
    set -- $tp_
    case ${1:-} in
    install)
        if [ $# -eq 2 ] && slot_ok "$2" && [ "$2" != "$cur" ]; then
            switch_to "${cur:--}" "$2" && return
            # The journal could not be written (a full or read-only card): no change was begun.
            say "could not begin the change to $2; it is left for another time"
            give_up_pending
            return
        fi
        ;;
    back)
        pv_=$(read_state previous)
        if [ $# -eq 1 ] && slot_ok "$pv_" && [ "$pv_" != "$cur" ] && [ -n "$cur" ]; then
            go_back "$cur" "$pv_" hand && return
            say "could not begin going back to $pv_; it is left for another time"
            give_up_pending
            return
        fi
        ;;
    esac
    say "ignoring update/pending: $tp_"
    give_up_pending
}

# Sets cur to the version to run, mending update/current if it has to.
choose() {
    cur=$(read_state current)
    slot_ok "$cur" && return 0
    bad_=$cur
    cur=
    pv_=$(read_state previous)
    if slot_ok "$pv_"; then
        cur=$pv_
    else
        for f_ in "$root"/v*; do
            n_=${f_##*/v}
            slot_ok "$n_" || continue
            if [ -z "$cur" ] || newer "$n_" "$cur"; then cur=$n_; fi
        done
    fi
    if [ -n "$cur" ]; then
        say "update/current names ${bad_:-nothing} that can run; running $cur"
        put current "$cur"
        drop trial
    fi
}

# Leftovers of writes the power cut off. A .tmp whose file is missing was being renamed into its
# place: for current, previous, trial, skip, and note it is put there. Beside its file it is a
# write that never got that far, and goes. The app's pending and up and the journal count only
# once renamed, so theirs go too.
tidy() {
    for n_ in current previous trial skip note; do
        [ -f "$upd/$n_.tmp" ] || continue
        if [ ! -f "$upd/$n_" ] && [ -s "$upd/$n_.tmp" ]; then
            mv -f "$upd/$n_.tmp" "$upd/$n_"
        else
            rm -f "$upd/$n_.tmp"
        fi
    done
    rm -f "$upd/pending.tmp" "$upd/up.tmp" "$upd/journal.tmp"
    sync
}

say "launch from $root"
finish_journal
tidy
clear_trash
starts=0
turns=0
pending_stuck=
while :; do
    # Whatever happens below, this loop ends: no fault may leave the device waiting on it.
    turns=$((turns + 1))
    if [ "$turns" -gt 12 ]; then
        say "went round $((turns - 1)) times without settling; stopping"
        exit 1
    fi
    if [ -z "$pending_stuck" ]; then take_pending; fi
    choose
    if [ -z "$cur" ]; then
        say "no version here can run"
        exit 1
    fi

    # A new version on trial.
    tv=
    tn=0
    tl_=$(first_line "$upd/trial")
    [ -n "$tl_" ] || tl_=$(first_line "$upd/trial.tmp")
    if [ -n "$tl_" ]; then
        set -- $tl_
        tv=${1:-}
        tn=${2:-0}
        case $tn in '' | *[!0-9]*) tn=0 ;; esac
    fi
    if [ -n "$tv" ] && [ "$tv" != "$cur" ]; then
        drop trial
        tv=
    fi
    if [ -n "$tv" ] && [ "$(version_in "$upd/up")" = "$cur" ]; then
        say "$cur came up last time: it stays"
        drop trial up
        tv=
    fi
    if [ -n "$tv" ] && [ "$tn" -ge 2 ]; then
        pv_=$(read_state previous)
        if slot_ok "$pv_" && [ "$pv_" != "$cur" ]; then
            say "$cur did not come up in $tn starts"
            if go_back "$cur" "$pv_" auto; then continue; fi
            # Nothing could be written, so nothing is changed: the previous version runs this
            # once, and the next launch tries again.
            say "could not write the change; running $pv_ this once"
            cur=$pv_
            tv=
        else
            say "$cur did not come up in $tn starts, and there is nothing to go back to"
            drop trial
            tv=
        fi
    fi
    if [ -n "$tv" ]; then
        tn=$((tn + 1))
        put trial "$cur $tn"
    fi
    drop up

    starts=$((starts + 1))
    if [ "$starts" -gt 4 ]; then
        say "started $((starts - 1)) times in one launch; stopping"
        exit 1
    fi
    if [ -n "$tv" ]; then say "starting $cur (new: start $tn)"; else say "starting $cur"; fi
    $sh_ "$root/v$cur/run.sh" "$root"
    rc=$?
    say "$cur exited with $rc"
    die_at after-run

    if [ -s "$upd/pending" ] && [ -z "$pending_stuck" ]; then continue; fi
    if [ -n "$tv" ]; then
        if [ "$(version_in "$upd/up")" = "$cur" ]; then
            say "$cur came up: it stays"
            drop trial up
        elif [ "$rc" -eq 0 ]; then
            # Left by the player before it was up: that start does not count.
            put trial "$cur $((tn - 1))"
        else
            say "$cur stopped before it came up"
            continue
        fi
    fi
    exit "$rc"
done
