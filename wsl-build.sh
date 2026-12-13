#!/bin/sh
# Builds NamiReel inside the trimui-dev WSL distro.
#
# The source lives on a Windows drive, which is slow to read from WSL, so this mirrors the project
# into ~/work/<name>/src on the distro's own disk and builds there. Build trees stay in
# ~/work. Only finished packages and screenshots are copied back to dist/ (gitignored).
#
# Usage. Use --exec: plain "wsl --" runs the command through a login shell that expands $ early.
#   wsl -d trimui-dev --exec sh /mnt/DRIVE/PATH/namireel/wsl-build.sh [-w NAME] [command]
#
#   -w NAME            use ~/work/namireel-NAME, so several builds can run side by side
#   -o "PATHS"         after the first full copy, refresh only these project-relative paths
#                      (for working on one module while others are mid-change)
#   (no command)       Linux build of everything, then all tests
#   test [TARGET...]   build just these test programs (e.g. nr_dsp_tests) and run them
#   build [TARGET...]  build these targets (default: all) without running anything
#   shots [ARGS...]    run every script headless (Xvfb, Mesa software GL) and copy the PNGs and
#                      WAVs to dist/shots/. scripts/*.nrs run in namireel, scripts/testcard/*.nrs
#                      in namireel_testcard, scripts/gallery/*.nrs in nr_gallery. ARGS go to
#                      the program, e.g. "shots --force-fbo"
#   shots-only PROGRAM [ARGS...]   the same for one program's scripts
#   guide [SCRIPT...]  the guide (guide/README.md): run scripts/guide/*.nrs headless (or only the
#                      ones named, without .nrs), keeping each run's tape and exports, then build
#                      the site from the pictures: dist/guide/site/ (open index.html), the
#                      full-size pictures and sound in dist/guide/shots/, each script's tape and
#                      exports in dist/guide/tapes/SCRIPT/. NR_GUIDE_URL=https://... sets the
#                      guide's own address
#   guide-site         only rebuild the site from the last guide run's pictures
#   demo-tapes         make the demo tapes again (tools/make_demo_tapes.cpp) into
#                      packaging/demo-tapes/, then check them as the "demo_tapes" test does
#   demo-tapes-show    open each demo tape in the app headless (scripts/demo/*.nrs): pictures
#                      of its rooms and its "export mix" into dist/demo-tapes/ (shots/, wavs/);
#                      fails if the app's save of a tape differs from the file it opened
#   shots-check        run the test card's scripts three times: twice the same way and once
#                      with --force-fbo. Fails unless the rerun is identical and the
#                      off-screen pictures match to within rounding
#   windows            cross-build with MinGW-w64 into dist/windows/NamiReel/
#                      (namireel.exe, SDL2.dll, assets/, licenses/)
#   device             cross-build for the Brick Pro in the tg5040 toolchain container
#                      (cmake/tg5040.cmake), check the programs without running them, and stage
#                      the stock Apps folders in dist/brick/ (NamiReelTestCard/, and NamiReel/
#                      if it links). Install them with install-dev.sh
set -eu

here=$(cd "$(dirname "$0")" && pwd)
name=namireel
only=
while :; do
    case ${1:-} in
    -w) name=namireel-$2; shift 2 ;;
    -o) only=$2; shift 2 ;;
    *) break ;;
    esac
done
work=$HOME/work/$name
src=$work/src

# Mirror the project; never copy build output back in.
# Compare by content and do not carry modification times over: a changed file then always
# looks newer than what was built from the old one, even when the new copy is older.
sync="-rlc"
if [ -n "$only" ] && [ -f "$src/CMakeLists.txt" ]; then
    for p in $only; do
        if [ -d "$here/$p" ]; then
            mkdir -p "$src/$p"
            rsync $sync --delete "$here/$p/" "$src/$p/"
        elif [ -f "$here/$p" ]; then
            mkdir -p "$(dirname "$src/$p")"
            rsync $sync "$here/$p" "$src/$p"
        fi
    done
else
    mkdir -p "$src"
    rsync $sync --delete --exclude=/dist/ --exclude=/build/ "$here/" "$src/"
fi

cmd=${1:-all}
[ $# -gt 0 ] && shift

# The address the Brick Pro looks for updates at: NR_UPDATE_URL in CMakeLists.txt, or the
# NR_UPDATE_URL environment variable for a one-off build. Given to cmake on every configure, so a
# change to CMakeLists.txt is never hidden by an old cache.
update_url=${NR_UPDATE_URL-$(sed -n 's/^set(NR_UPDATE_URL "\([^"]*\)" CACHE.*/\1/p' "$src/CMakeLists.txt")}
# The players' guide, which the help cards' QR codes point at: NR_GUIDE_URL in CMakeLists.txt, or
# the NR_GUIDE_URL environment variable (which also gives the guide's site its address), the same way.
guide_url=${NR_GUIDE_URL-$(sed -n 's/^set(NR_GUIDE_URL "\([^"]*\)" CACHE.*/\1/p' "$src/CMakeLists.txt")}

configure_linux() {
    cmake -S "$src" -B "$work/build/linux" -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo \
        "-DNR_UPDATE_URL=$update_url" "-DNR_GUIDE_URL=$guide_url" ${NR_CMAKE_ARGS:-} > "$work/configure.log" 2>&1 || { cat "$work/configure.log"; exit 1; }
}

# run_scripts OUTDIR PROGRAM SCRIPTDIR [program args...]
# Runs every script in SCRIPTDIR headless through PROGRAM, writing its screenshots and
# <script>.wav into OUTDIR. A virtual X display and Mesa's software renderer: no GPU, the same
# pixels every time. Each run starts from an empty data folder so nothing carries over.
run_scripts() {
    rs_out=$1
    rs_prog=$2
    rs_dir=$3
    shift 3
    rm -rf "$rs_out"
    mkdir -p "$rs_out"
    for rs_script in "$rs_dir"/*.nrs; do
        [ -f "$rs_script" ] || { echo "no scripts in $rs_dir" >&2; exit 1; }
        rs_name=$(basename "$rs_script" .nrs)
        echo "== $rs_prog $rs_name $*"
        rm -rf "$work/shots-data"
        mkdir -p "$work/shots-data"
        LIBGL_ALWAYS_SOFTWARE=1 GALLIUM_DRIVER=llvmpipe SDL_VIDEODRIVER=x11             xvfb-run -a -s "-screen 0 1280x1024x24"             "$work/build/linux/bin/$rs_prog" --script "$rs_script" --shots "$rs_out"             --wav "$rs_out/$rs_name.wav" --data "$work/shots-data" "$@"
    done
}

# Which program runs which scripts: scripts/*.nrs and scripts/sound/*.nrs drive the app
# itself, and each helper program has its own folder.
shot_groups="namireel:scripts namireel:scripts/sound namireel:scripts/guide namireel_testcard:scripts/testcard nr_gallery:scripts/gallery"

# SDL2 for Windows: the official MinGW development package, kept outside the repo.
sdl_win_version=2.30.12
sdl_win_sha256=dddafbf0705a8cbe1f97c69680886ce147ed4d38f1d04e03523681298e081b0f
deps=$HOME/work/deps
sdl_win_root=$deps/SDL2-$sdl_win_version/x86_64-w64-mingw32

fetch_sdl_windows() {
    [ -f "$sdl_win_root/bin/SDL2.dll" ] && return 0
    fs_file=SDL2-devel-$sdl_win_version-mingw.tar.gz
    mkdir -p "$deps"
    if [ ! -f "$deps/$fs_file" ]; then
        echo "fetching $fs_file"
        curl -fL --retry 3 -sS -o "$deps/$fs_file.part" \
            "https://github.com/libsdl-org/SDL/releases/download/release-$sdl_win_version/$fs_file"
        mv "$deps/$fs_file.part" "$deps/$fs_file"
    fi
    echo "$sdl_win_sha256  $deps/$fs_file" | sha256sum -c - >/dev/null ||
        { echo "$deps/$fs_file does not match its expected SHA-256; delete it and retry" >&2; exit 1; }
    tar -xzf "$deps/$fs_file" -C "$deps"
}

# BusyBox for the update test (tests/update/e2e.sh runs the launcher under its ash, the shell the
# Brick Pro has): Ubuntu's busybox-static package, unpacked into ~/work/deps without root. Without
# it the test uses dash.
fetch_busybox() {
    [ -x "$deps/busybox/usr/bin/busybox" ] && return 0
    command -v apt-get >/dev/null 2>&1 && command -v dpkg-deb >/dev/null 2>&1 || return 0
    mkdir -p "$deps/busybox-dl"
    (cd "$deps/busybox-dl" && apt-get download busybox-static >/dev/null 2>&1) || return 0
    dpkg-deb -x "$deps/busybox-dl"/busybox-static_*.deb "$deps/busybox" || return 0
}

case $cmd in
all)
    configure_linux
    cmake --build "$work/build/linux"
    fetch_busybox || :
    ctest --test-dir "$work/build/linux" --output-on-failure
    ;;
build)
    configure_linux
    if [ $# -gt 0 ]; then cmake --build "$work/build/linux" --target "$@"; else cmake --build "$work/build/linux"; fi
    ;;
test)
    configure_linux
    if [ $# -eq 0 ]; then
        cmake --build "$work/build/linux"
        fetch_busybox || :
        ctest --test-dir "$work/build/linux" --output-on-failure
    else
        cmake --build "$work/build/linux" --target "$@"
        for t in "$@"; do
            echo "== $t"
            "$work/build/linux/bin/$t"
        done
    fi
    ;;
shots|shots-only)
    only_prog=
    if [ "$cmd" = shots-only ]; then
        only_prog=${1:?shots-only needs a program name}
        shift
    fi
    configure_linux
    rm -rf "$work/shots"
    mkdir -p "$work/shots"
    for group in $shot_groups; do
        prog=${group%%:*}
        dir=$src/${group#*:}
        [ -z "$only_prog" ] || [ "$only_prog" = "$prog" ] || continue
        ls "$dir"/*.nrs >/dev/null 2>&1 || continue
        cmake --build "$work/build/linux" --target "$prog"
        run_scripts "$work/shots-$prog" "$prog" "$dir" "$@"
        cp "$work/shots-$prog"/* "$work/shots/"
    done
    mkdir -p "$here/dist/shots"
    cp "$work/shots"/* "$here/dist/shots/"
    echo "copied to $here/dist/shots:"
    ls "$work/shots"
    ;;
guide|guide-site)
    gwork=$work/guide
    gshots=$gwork/shots
    # A run of every script starts clean, so nothing from a script since removed is kept.
    [ "$cmd" = guide ] && [ $# -eq 0 ] && rm -rf "$gshots" "$gwork/data"
    mkdir -p "$gshots"
    if [ "$cmd" = guide ]; then
        configure_linux
        cmake --build "$work/build/linux" --target namireel
        for gs in "$src"/scripts/guide/*.nrs; do
            gn=$(basename "$gs" .nrs)
            if [ $# -gt 0 ]; then
                case " $* " in *" $gn "*) ;; *) continue ;; esac
            fi
            echo "== guide $gn"
            # Each script starts from an empty data folder, kept afterwards for its tape.
            gdata=$gwork/data/$gn
            rm -rf "$gdata"
            mkdir -p "$gdata"
            rm -f "$gshots/$gn"-*.png "$gshots/$gn.wav"
            LIBGL_ALWAYS_SOFTWARE=1 GALLIUM_DRIVER=llvmpipe SDL_VIDEODRIVER=x11 \
                xvfb-run -a -s "-screen 0 1280x1024x24" \
                "$work/build/linux/bin/namireel" --script "$gs" --shots "$gshots" \
                --wav "$gshots/$gn.wav" --data "$gdata"
        done
    fi
    rm -rf "$gwork/site"
    python3 "$src/guide/build.py" --shots "$gshots" --out "$gwork/site" ${NR_GUIDE_URL:+--url "$NR_GUIDE_URL"}
    mkdir -p "$here/dist/guide"
    rm -rf "$here/dist/guide/site" "$here/dist/guide/shots" "$here/dist/guide/tapes"
    cp -r "$gwork/site" "$here/dist/guide/site"
    cp -r "$gshots" "$here/dist/guide/shots"
    mkdir -p "$here/dist/guide/tapes"
    for gd in "$gwork"/data/*; do
        gt=$here/dist/guide/tapes/$(basename "$gd")
        mkdir -p "$gt"
        [ -d "$gd/tapes" ] && cp -r "$gd/tapes/." "$gt/"
        [ -d "$gd/exports" ] && cp -r "$gd/exports" "$gt/"
    done
    echo "the guide: $here/dist/guide/site/index.html"
    ;;
demo-tapes)
    configure_linux
    cmake --build "$work/build/linux" --target nr_make_demo_tapes
    "$work/build/linux/bin/nr_make_demo_tapes" "$src/assets" "$here/packaging/demo-tapes"
    "$work/build/linux/bin/nr_make_demo_tapes" "$src/assets" --check "$here/packaging/demo-tapes"
    ;;
demo-tapes-show)
    configure_linux
    cmake --build "$work/build/linux" --target namireel
    dwork=$work/demo-show
    rm -rf "$dwork"
    mkdir -p "$dwork/shots" "$dwork/wavs"
    status=0
    for dt in "$src"/packaging/demo-tapes/*/; do
        dn=$(basename "$dt")
        ds=$(echo "$dn" | tr ' ' '-')
        for script in "$src"/scripts/demo/*.nrs; do
            sn=$(basename "$script" .nrs)
            echo "== $dn: $sn"
            # A data folder of its own holding only this tape, opened at start.
            ddata=$dwork/data/$ds-$sn
            mkdir -p "$ddata/tapes" "$dwork/shots/$ds"
            cp -r "$dt" "$ddata/tapes/$dn"
            LIBGL_ALWAYS_SOFTWARE=1 GALLIUM_DRIVER=llvmpipe SDL_VIDEODRIVER=x11 \
                xvfb-run -a -s "-screen 0 1280x1024x24" \
                "$work/build/linux/bin/namireel" --script "$script" --shots "$dwork/shots/$ds" \
                --wav "$dwork/shots/$ds/$sn-heard.wav" --data "$ddata" --project "$ddata/tapes/$dn"
            [ -f "$ddata/exports/$dn.wav" ] && cp "$ddata/exports/$dn.wav" "$dwork/wavs/"
            # Opening and looking round must leave the tape as it was (a focus change is allowed).
            if ! sed 's/"focusTrack": [0-9]*/"focusTrack": 0/' "$ddata/tapes/$dn/project.json" |
                cmp -s - "$dt/project.json"; then
                echo "DIFFERENT after the app saved it: $dn ($sn)"
                status=1
            fi
        done
    done
    mkdir -p "$here/dist"
    rm -rf "$here/dist/demo-tapes"
    cp -r "$dwork" "$here/dist/demo-tapes"
    rm -rf "$here/dist/demo-tapes/data"
    echo "the demo tapes' pictures and exports: $here/dist/demo-tapes"
    exit $status
    ;;
shots-check)
    configure_linux
    cmake --build "$work/build/linux" --target namireel_testcard
    run_scripts "$work/shots-a" namireel_testcard "$src/scripts/testcard"
    run_scripts "$work/shots-b" namireel_testcard "$src/scripts/testcard"
    run_scripts "$work/shots-fbo" namireel_testcard "$src/scripts/testcard" --force-fbo
    # A rerun must match byte for byte. The off-screen path may round an edge pixel the
    # other way (Mesa draws window and off-screen buffers with opposite row order), so its
    # pictures may differ by up to 2 levels out of 255 in any channel; its sound must match.
    status=0
    worst=0
    for f in "$work/shots-a"/*; do
        n=$(basename "$f")
        cmp -s "$f" "$work/shots-b/$n" || { echo "DIFFERENT on a rerun: $n"; status=1; }
        case $n in
        *.png)
            peak=$(compare -metric PAE "$f" "$work/shots-fbo/$n" null: 2>&1 | sed -n 's/.*(\(.*\)).*/\1/p' || true)
            awk -v p="$peak" 'BEGIN { exit !(p != "" && p + 0 <= 2 / 255 + 0.0001) }' ||
                { echo "DIFFERENT through the off-screen buffer: $n (peak difference ${peak:-unknown} of 1)"; status=1; }
            worst=$(awk -v p="$peak" -v w="$worst" 'BEGIN { print (p + 0 > w + 0) ? p : w }')
            ;;
        *)
            cmp -s "$f" "$work/shots-fbo/$n" || { echo "DIFFERENT with --force-fbo: $n"; status=1; }
            ;;
        esac
    done
    [ $status -eq 0 ] && echo "ok: $(ls "$work/shots-a" | wc -l) files identical on a rerun;" \
        "off-screen pictures within $(awk -v w="$worst" 'BEGIN { printf "%.0f", w * 255 }') of 255 levels"
    exit $status
    ;;
windows)
    fetch_sdl_windows
    cmake -S "$src" -B "$work/build/windows" -G Ninja -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_TOOLCHAIN_FILE="$src/cmake/mingw-w64-x86_64.cmake" \
        -DCMAKE_FIND_ROOT_PATH="/usr/x86_64-w64-mingw32;$sdl_win_root" \
        -DNR_BUILD_TESTS=OFF "-DNR_GUIDE_URL=$guide_url" ${NR_CMAKE_ARGS:-} > "$work/configure-windows.log" 2>&1 ||
        { cat "$work/configure-windows.log"; exit 1; }
    cmake --build "$work/build/windows" --target namireel

    stage=$work/stage/windows/NamiReel
    rm -rf "$stage"
    mkdir -p "$stage/licenses"
    cp "$work/build/windows/bin/namireel.exe" "$stage/"
    x86_64-w64-mingw32-strip "$stage/namireel.exe"
    cp "$sdl_win_root/bin/SDL2.dll" "$stage/"
    cp -r "$src/assets" "$stage/assets"
    cp "$src/LICENSE" "$stage/licenses/NamiReel-GPL-3.0.txt"
    cp "$deps/SDL2-$sdl_win_version/README-SDL.txt" "$stage/licenses/SDL2-README.txt"
    cp "$deps/SDL2-$sdl_win_version/LICENSE.txt" "$stage/licenses/SDL2-LICENSE.txt"
    cp "$src/third_party/nanovg/LICENSE.txt" "$stage/licenses/NanoVG-LICENSE.txt"
    cp "$src/third_party/glad/LICENSE" "$stage/licenses/glad-LICENSE.txt"
    cp "$src/third_party/stb/LICENSE" "$stage/licenses/stb-LICENSE.txt"
    cp "$src/third_party/qrcodegen/LICENSE" "$stage/licenses/qrcodegen-LICENSE.txt"
    cp "$src/third_party/README.md" "$stage/licenses/third-party.md"

    # The program must need no DLL beyond SDL2 and what Windows itself ships.
    extra=$(x86_64-w64-mingw32-objdump -p "$stage/namireel.exe" | sed -n 's/.*DLL Name: //p' |
        grep -iv -e '^SDL2\.dll$' -e '^KERNEL32\.dll$' -e '^msvcrt\.dll$' -e '^SHELL32\.dll$' \
            -e '^USER32\.dll$' -e '^api-ms-win-crt-.*\.dll$' || true)
    [ -z "$extra" ] || { echo "namireel.exe needs DLLs that are not shipped: $extra" >&2; exit 1; }

    rm -rf "$here/dist/windows/NamiReel"
    mkdir -p "$here/dist/windows"
    cp -r "$stage" "$here/dist/windows/"
    echo "wrote $here/dist/windows/NamiReel:"
    ls -l "$stage"
    ;;
device)
    # The toolchain container builds from the mirrored tree (read-only) into ~/work. Nothing
    # here talks to the handheld.
    image=ghcr.io/loveretro/tg5040-toolchain:latest
    out=$work/build/device
    mkdir -p "$out"
    rm -rf "$out/stripped"
    docker run --rm --user "$(id -u):$(id -g)" -e HOME=/tmp -e "NR_UPDATE_URL=$update_url" -e "NR_GUIDE_URL=$guide_url" \
        -v "$src:/src:ro" -v "$out:/build" "$image" sh -eu -c '
cmake -S /src -B /build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo \
    -DCMAKE_TOOLCHAIN_FILE=/src/cmake/tg5040.cmake -DNR_DEVICE=ON -DNR_BUILD_TESTS=OFF \
    "-DNR_UPDATE_URL=$NR_UPDATE_URL" "-DNR_GUIDE_URL=$NR_GUIDE_URL" \
    >/build/configure.log 2>&1 || { cat /build/configure.log; exit 1; }
cmake --build /build --target namireel_testcard
# The app needs every module; if one is mid-change it may not build yet. The test card does not.
rm -f /build/bin/namireel
if cmake --build /build --target namireel >/build/namireel-build.log 2>&1; then
    echo "namireel: built"
else
    echo "namireel: DID NOT BUILD; the errors (all of them are in build/device/namireel-build.log):"
    grep -E "error|Error" /build/namireel-build.log | head -n 40 || tail -n 40 /build/namireel-build.log
fi
mkdir -p /build/stripped
for p in namireel_testcard namireel; do
    if [ -f /build/bin/$p ]; then ${CROSS_COMPILE}strip -o /build/stripped/$p /build/bin/$p; fi
done
sh /src/packaging/check-device-binary.sh /build/stripped/*
'
    version=$(sed -n 's/^project(namireel VERSION \([0-9.]*\).*/\1/p' "$src/CMakeLists.txt")
    sh "$src/packaging/stage.sh" "$src" "$out/stripped" "$work/stage/brick" "$version" "$update_url"
    rm -rf "$here/dist/brick"
    mkdir -p "$here/dist"
    cp -r "$work/stage/brick" "$here/dist/brick"
    echo "staged in $here/dist/brick (unstripped programs with symbols stay in $out/bin):"
    ls -l "$work/stage/brick"/*
    ;;
*)
    echo "unknown command: $cmd" >&2
    sed -n '2,42p' "$0" >&2
    exit 2
    ;;
esac
