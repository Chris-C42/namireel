# SPDX-License-Identifier: GPL-3.0-or-later
# Cross-compiles for 64-bit Windows with MinGW-w64 (Ubuntu's g++-mingw-w64-x86-64-posix).
# The posix thread model gives std::thread and std::mutex; the program links the runtime
# statically (see src/platform/CMakeLists.txt), so SDL2.dll is the only DLL beside it.
#
# wsl-build.sh passes the SDL2 development package as an extra find root:
#   -DCMAKE_FIND_ROOT_PATH="/usr/x86_64-w64-mingw32;<deps>/SDL2-<version>/x86_64-w64-mingw32"
set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR x86_64)

set(CMAKE_C_COMPILER x86_64-w64-mingw32-gcc-posix)
set(CMAKE_CXX_COMPILER x86_64-w64-mingw32-g++-posix)
set(CMAKE_RC_COMPILER x86_64-w64-mingw32-windres)

if(NOT CMAKE_FIND_ROOT_PATH)
    set(CMAKE_FIND_ROOT_PATH /usr/x86_64-w64-mingw32)
endif()
# Build tools (ccache, ninja) come from the host; headers, libraries, and packages only
# from the find roots.
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
