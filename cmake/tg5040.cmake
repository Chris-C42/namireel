# SPDX-License-Identifier: GPL-3.0-or-later
# Cross-compiles for the TrimUI Brick Pro (tg5040 platform: Allwinner A133P, Cortex-A53) inside
# the LoveRetro toolchain image ghcr.io/loveretro/tg5040-toolchain, which sets CROSS_ROOT,
# CROSS_TRIPLE, and SYSROOT (GCC 8.3, glibc 2.28 sysroot with SDL2 2.26 headers and ALSA).
# wsl-build.sh device runs it with -DNR_DEVICE=ON -DNR_BUILD_TESTS=OFF.
#
# The programs link libstdc++ and libgcc statically; SDL2 and libasound stay dynamic (the device
# has SDL2 2.30.8 in /usr/trimui/lib and alsa-lib 1.1.4.1), and nothing links a GLES library:
# the GL functions are loaded through SDL at run time.
set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR aarch64)

if(DEFINED ENV{CROSS_ROOT})
    set(NR_TG5040_ROOT $ENV{CROSS_ROOT})
else()
    set(NR_TG5040_ROOT /opt/aarch64-nextui-linux-gnu)
endif()
if(DEFINED ENV{CROSS_TRIPLE})
    set(NR_TG5040_TRIPLE $ENV{CROSS_TRIPLE})
else()
    set(NR_TG5040_TRIPLE aarch64-nextui-linux-gnu)
endif()
if(DEFINED ENV{SYSROOT})
    set(CMAKE_SYSROOT $ENV{SYSROOT})
else()
    set(CMAKE_SYSROOT ${NR_TG5040_ROOT}/${NR_TG5040_TRIPLE}/libc)
endif()

set(CMAKE_C_COMPILER ${NR_TG5040_ROOT}/bin/${NR_TG5040_TRIPLE}-gcc)
set(CMAKE_CXX_COMPILER ${NR_TG5040_ROOT}/bin/${NR_TG5040_TRIPLE}-g++)

# Four Cortex-A53 cores with NEON, CRC, and AES; never -march=native.
set(CMAKE_C_FLAGS_INIT "-mcpu=cortex-a53")
set(CMAKE_CXX_FLAGS_INIT "-mcpu=cortex-a53")
set(CMAKE_EXE_LINKER_FLAGS_INIT "-static-libstdc++ -static-libgcc -Wl,--as-needed")

set(CMAKE_FIND_ROOT_PATH ${CMAKE_SYSROOT})
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)

# pkg-config (SDL2) must only see the sysroot's .pc files, with their paths under the sysroot.
set(ENV{PKG_CONFIG_SYSROOT_DIR} ${CMAKE_SYSROOT})
set(ENV{PKG_CONFIG_LIBDIR} "${CMAKE_SYSROOT}/usr/lib/pkgconfig:${CMAKE_SYSROOT}/usr/share/pkgconfig")
set(ENV{PKG_CONFIG_PATH} "")
