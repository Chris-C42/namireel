# SPDX-License-Identifier: GPL-3.0-or-later
# The scene gallery: shows each built-in scene and tape machine on its own, with the sticks
# moving its parameters and a fake live signal, so the drawings can be judged and
# screenshotted without the rest of the app. Scripts live in scripts/gallery/.
nr_platform_executable(nr_gallery SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/gallery_app.cpp DEPS nr_ui)
