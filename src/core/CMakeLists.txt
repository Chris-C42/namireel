# SPDX-License-Identifier: GPL-3.0-or-later
nr_module(core)
# The version, the update address, and the guide's address (core/version.h) reach this one file
# only, so changing any of them rebuilds it alone.
set_source_files_properties(${CMAKE_CURRENT_SOURCE_DIR}/version.cpp PROPERTIES
    COMPILE_DEFINITIONS "NR_VERSION=\"${PROJECT_VERSION}\";NR_UPDATE_URL=\"${NR_UPDATE_URL}\";NR_GUIDE_URL=\"${NR_GUIDE_URL}\"")
