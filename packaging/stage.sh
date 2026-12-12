#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Stages the Brick Pro app folders for the stock Apps menu (/mnt/SDCARD/Apps/<folder>/):
#
#   NamiReelTestCard/   namireel_testcard, the platform check: launch.sh (packaging/run.sh),
#                       config.json, icon.png, the program, assets/, args-example.txt,
#                       README.txt, licenses/
#   NamiReel/           namireel, the app (only if it was built), laid out for updates
#                       (packaging/launch.sh, src/update/app_folder.h):
#                         launch.sh, config.json, icon.png, README.txt, args-example.txt
#                         update/current          the version, so the launcher runs it
#                         v<version>/             namireel, run.sh, assets/, licenses/,
#                                                 cacert.pem, build.txt, MANIFEST
#
# MANIFEST lists the SHA-256 of every other file in v<version>/, as sha256sum writes them; the
# updater checks a new version against it before trusting it. build.txt says the version and
# the update address the program was built with, for tools/release.py.
#
# Usage: sh packaging/stage.sh SRC BIN OUT VERSION [UPDATE_URL]
#   SRC         the project tree
#   BIN         folder with the stripped device programs
#   OUT         folder to fill (emptied first)
#   VERSION     the project version (CMakeLists.txt)
#   UPDATE_URL  the address the program was built to look for updates at ("" none)
set -eu
src=$1
bin=$2
out=$3
version=$4
update_url=${5:-}

rm -rf "$out"
mkdir -p "$out"

# licenses DIR PROGRAM: the notices that go with a program.
licenses() {
    mkdir -p "$1"
    cp "$src/LICENSE" "$1/NamiReel-GPL-3.0.txt"
    cp "$src/third_party/nanovg/LICENSE.txt" "$1/NanoVG-LICENSE.txt"
    cp "$src/third_party/glad/LICENSE" "$1/glad-LICENSE.txt"
    cp "$src/third_party/stb/LICENSE" "$1/stb-LICENSE.txt"
    cp "$src/third_party/README.md" "$1/third-party.md"
    if [ "$2" = namireel ]; then
        cp "$src/third_party/nlohmann/LICENSE.MIT" "$1/nlohmann-json-LICENSE.txt"
        cp "$src/third_party/dr_libs/LICENSE" "$1/dr_libs-LICENSE.txt"
        cp "$src/third_party/qrcodegen/LICENSE" "$1/qrcodegen-LICENSE.txt"
        cp "$src/third_party/cacert/README.txt" "$1/cacert-README.txt"
    fi
}

# config DIR LABEL DESCRIPTION
config() {
    cat >"$1/config.json" <<EOF
{
    "label": "$2",
    "icon": "icon.png",
    "launch": "launch.sh",
    "description": "$3"
}
EOF
}

# readme DIR LABEL DESCRIPTION PROGRAM LOGS
readme() {
    cat >"$1/README.txt" <<EOF
$2 $version for the TrimUI Brick Pro, stock firmware

$3.

Start it from the Apps menu. Hold Select + Start for a second to leave.
The launcher keeps the device awake while it runs and never changes the CPU
governor, Wi-Fi, or display settings. Logs are in /mnt/SDCARD/NamiReel/logs/
($4.log, with the three runs before it as .log.1 to .log.3$5).

Options: copy args-example.txt to args.txt in this folder and uncomment lines.

Remove: delete this folder (and /mnt/SDCARD/NamiReel/ for the data and logs).

License: GPL-3.0-or-later (licenses/NamiReel-GPL-3.0.txt). The Barlow fonts are
under the SIL Open Font License (assets/fonts/OFL.txt); the other third-party
notices are in licenses/. SDL2 and alsa-lib are the device's own.
EOF
}

modes() {
    find "$1" -type d -exec chmod 755 {} +
    find "$1" -type f -exec chmod 644 {} +
}

[ -f "$bin/namireel_testcard" ] || { echo "stage.sh: $bin/namireel_testcard is missing" >&2; exit 1; }

# ---- the test card: one folder, as before ----
d=$out/NamiReelTestCard
mkdir -p "$d"
cp "$bin/namireel_testcard" "$d/namireel_testcard"
sed "s/@PROG@/namireel_testcard/g" "$src/packaging/run.sh" >"$d/launch.sh"
config "$d" "NamiReel Test Card" "NamiReel platform check: drawing, every control, and a tone on A ($version)"
sh "$src/packaging/make-icon.sh" testcard "$d/icon.png"
cp -r "$src/assets" "$d/assets"
cp "$src/packaging/args-example.txt" "$d/args-example.txt"
licenses "$d/licenses" namireel_testcard
readme "$d" "NamiReel Test Card" "NamiReel platform check: drawing, every control, and a tone on A" namireel_testcard ""
modes "$d"
chmod 755 "$d/launch.sh" "$d/namireel_testcard"
echo "staged NamiReelTestCard"

if [ ! -f "$bin/namireel" ]; then
    echo "stage.sh: no namireel program; NamiReel/ is not staged"
    exit 0
fi

# ---- the app: the launcher, and one version in its own folder ----
d=$out/NamiReel
s=$d/v$version
mkdir -p "$s" "$d/update"
cp "$src/packaging/launch.sh" "$d/launch.sh"
# The description has no version: config.json is not replaced by updates.
config "$d" "NamiReel" "A tape-first music workstation"
sh "$src/packaging/make-icon.sh" app "$d/icon.png"
cp "$src/packaging/args-example.txt" "$d/args-example.txt"
readme "$d" "NamiReel" "A tape-first music workstation" namireel "; the launcher's own lines in launcher.log"
cat >>"$d/README.txt" <<EOF

Updates: when a newer version is out (Wi-Fi on), NamiReel offers it at start.
Each version lives in its own folder here (v$version/); update/current says
which one runs, and the one before is kept to go back to (the updates row in
the system sheet). A file lane.txt here holding the word "test" puts this
Brick on the test lane. Nothing about you or the Brick is sent: only the
lane file and the download are fetched, with "NamiReel/<version>" as the
user agent.
EOF
printf '%s\n' "$version" >"$d/update/current"

cp "$bin/namireel" "$s/namireel"
sed "s/@PROG@/namireel/g" "$src/packaging/run.sh" >"$s/run.sh"
cp -r "$src/assets" "$s/assets"
cp "$src/third_party/cacert/cacert.pem" "$s/cacert.pem"
licenses "$s/licenses" namireel
printf 'version=%s\nupdate_url=%s\n' "$version" "$update_url" >"$s/build.txt"
modes "$d"
chmod 755 "$d/launch.sh" "$s/run.sh" "$s/namireel"
# Last: the MANIFEST of everything else in the version's folder.
(
    cd "$s"
    find . -type f ! -name MANIFEST | sed 's|^\./||' | LC_ALL=C sort | while IFS= read -r f; do
        sha256sum "$f"
    done >MANIFEST
)
chmod 644 "$s/MANIFEST"
echo "staged NamiReel (v$version: $(wc -l <"$s/MANIFEST") files in its MANIFEST)"
