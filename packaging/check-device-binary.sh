#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Checks a Brick Pro program without running it: what it is (file), which shared libraries it
# needs, its rpath, and the newest glibc symbol version it asks for. Fails if it needs anything
# the stock firmware 1.1.2 does not provide (glibc 2.33, SDL2 in /usr/trimui/lib, alsa-lib),
# links libstdc++ or libgcc dynamically, or links a GLES/EGL library (SDL loads those).
#
# Runs inside the tg5040 toolchain container: sh check-device-binary.sh PROGRAM...
set -eu
cross=${CROSS_COMPILE:-aarch64-nextui-linux-gnu-}
max_glibc=2.33
status=0

for prog in "$@"; do
    echo "== $(basename "$prog")"
    file -b "$prog" | sed 's/^/   /'
    needed=$("${cross}readelf" -d "$prog" | sed -n 's/.*(NEEDED).*\[\(.*\)\]/\1/p')
    echo "   needs: $(echo $needed)"
    for lib in $needed; do
        case $lib in
        libSDL2-2.0.so.0|libasound.so.2|libc.so.6|libm.so.6|libpthread.so.0|libdl.so.2|librt.so.1|\
        ld-linux-aarch64.so.1) ;;
        *) echo "   UNEXPECTED dependency: $lib"; status=1 ;;
        esac
    done
    rpath=$("${cross}readelf" -d "$prog" | sed -n 's/.*(\(RPATH\|RUNPATH\)).*\[\(.*\)\]/\1 \2/p')
    echo "   rpath: ${rpath:-none}"

    versions=$("${cross}objdump" -T "$prog" | grep -o 'GLIBC_[0-9][0-9.]*' | sed 's/GLIBC_//' | sort -u -V)
    newest=$(echo "$versions" | tail -n 1)
    echo "   newest glibc symbol version: GLIBC_$newest (the device has $max_glibc)"
    if [ "$(printf '%s\n%s\n' "$newest" "$max_glibc" | sort -V | tail -n 1)" != "$max_glibc" ]; then
        echo "   TOO NEW for the device: GLIBC_$newest"
        status=1
    fi
    if "${cross}objdump" -T "$prog" | grep -q -e 'GLIBCXX_' -e 'CXXABI_'; then
        echo "   UNEXPECTED: libstdc++ symbols are imported (it should be linked statically)"
        status=1
    fi
    # 2.17 is the first glibc for AArch64, so only a newer version names anything worth knowing.
    if [ "$newest" != 2.17 ]; then
        echo "   symbols at GLIBC_$newest: $("${cross}objdump" -T "$prog" | grep "GLIBC_$newest " |
            awk '{ print $NF }' | tr '\n' ' ')"
    fi
done
exit $status
