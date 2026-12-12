# SPDX-License-Identifier: GPL-3.0-or-later
# The test card: a diagnostic program that exercises the Canvas, shows the live input, and
# plays a tone on A. It is the first thing to run on a new device, and the subject of
# `wsl-build.sh shots-check`. It needs nothing but the platform layer.
nr_platform_executable(namireel_testcard SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/testcard_app.cpp)
