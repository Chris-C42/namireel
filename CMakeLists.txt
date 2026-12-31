# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.16)
# The app's version: this line is the one place it is set. The program reports it (--version, the
# log, the updates card), the package and the release tool read it from here, and an update is
# offered only to a lower one. Raise it for every build that goes out, test builds included.
project(namireel VERSION 0.10.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_C_STANDARD 99)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

option(NR_BUILD_APP "Build the SDL application (needs SDL2)" ON)
option(NR_BUILD_TESTS "Build the unit tests" ON)
option(NR_DEVICE "Build for the TrimUI Brick Pro (wsl-build.sh device; cmake/tg5040.cmake)" OFF)
# Where the Brick Pro looks for updates: the folder that holds the lane files (stable.json,
# test.json), an https:// address. Empty: the build never looks, and nothing about updates
# shows. "namireel --update-url URL" overrides it at run time (docs/releasing.md).
set(NR_UPDATE_URL "https://chris-c42.github.io/namireel/update" CACHE STRING "The address of the update lane files (https://...), or empty for none")
# Where the players' guide is (guide/README.md): the address the help cards' QR codes and words
# point at (src/ui/help/links.h), ending in a slash. Its pages are named by guide/build.py.
set(NR_GUIDE_URL "https://chris-c42.github.io/namireel/" CACHE STRING "The address of the players' guide (https://.../), for the help cards")

find_program(NR_CCACHE ccache)
if(NR_CCACHE)
    set(CMAKE_C_COMPILER_LAUNCHER ${NR_CCACHE})
    set(CMAKE_CXX_COMPILER_LAUNCHER ${NR_CCACHE})
endif()

# Warnings for our own code only (third_party sets its own flags).
set(NR_WARNINGS -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers)
# Keep float maths predictable but skip errno bookkeeping.
set(NR_FLOAT_FLAGS -fno-math-errno)

# nr_module(<name> [DEPS <targets>...])
# Builds every .cpp/.c under the calling directory into the static library nr_<name>.
# Adding a file needs no CMake edit. A directory with no sources yet becomes a
# header-only (INTERFACE) target, so empty modules still configure.
function(nr_module name)
    cmake_parse_arguments(ARG "" "" "DEPS" ${ARGN})
    file(GLOB_RECURSE srcs CONFIGURE_DEPENDS
        ${CMAKE_CURRENT_SOURCE_DIR}/*.cpp ${CMAKE_CURRENT_SOURCE_DIR}/*.c)
    if(srcs)
        add_library(nr_${name} STATIC ${srcs})
        target_include_directories(nr_${name} PUBLIC ${PROJECT_SOURCE_DIR}/src)
        target_link_libraries(nr_${name} PUBLIC ${ARG_DEPS})
        target_compile_options(nr_${name} PRIVATE ${NR_WARNINGS} ${NR_FLOAT_FLAGS})
    else()
        add_library(nr_${name} INTERFACE)
        target_include_directories(nr_${name} INTERFACE ${PROJECT_SOURCE_DIR}/src)
        target_link_libraries(nr_${name} INTERFACE ${ARG_DEPS})
    endif()
endfunction()

# nr_tests(<name> [extra link targets...])
# Builds tests/<name>/*.cpp into nr_<name>_tests, linked against nr_<name>.
function(nr_tests name)
    if(NOT NR_BUILD_TESTS)
        return()
    endif()
    file(GLOB_RECURSE srcs CONFIGURE_DEPENDS ${PROJECT_SOURCE_DIR}/tests/${name}/*.cpp)
    if(srcs)
        add_executable(nr_${name}_tests ${srcs} ${PROJECT_SOURCE_DIR}/tests/test_main.cpp)
        target_include_directories(nr_${name}_tests PRIVATE ${PROJECT_SOURCE_DIR}/tests)
        target_link_libraries(nr_${name}_tests PRIVATE nr_${name} nr_third_doctest ${ARGN})
        target_compile_options(nr_${name}_tests PRIVATE ${NR_WARNINGS})
        target_compile_definitions(nr_${name}_tests PRIVATE
            NR_TEST_DATA_DIR="${PROJECT_SOURCE_DIR}/tests/data")
        add_test(NAME ${name} COMMAND nr_${name}_tests)
    endif()
endfunction()

# nr_platform_executable(<name> [SOURCES <files>...] [DEPS <targets>...])
# A program that runs an nr::App in the SDL platform layer (window, sound, input, and the
# scripted headless mode with its command line). It is src/platform/main.cpp plus SOURCES,
# linked against nr_platform and DEPS. nr_platform declares nr::App (src/app/app.h) but does
# not define it: SOURCES or DEPS must. nr_app defines the real one.
# Callable from any directory, before or after src/platform. Does nothing without NR_BUILD_APP.
function(nr_platform_executable name)
    if(NOT NR_BUILD_APP)
        return()
    endif()
    cmake_parse_arguments(ARG "" "" "SOURCES;DEPS" ${ARGN})
    add_executable(${name} ${PROJECT_SOURCE_DIR}/src/platform/main.cpp ${ARG_SOURCES})
    target_link_libraries(${name} PRIVATE nr_platform ${ARG_DEPS})
    target_compile_options(${name} PRIVATE ${NR_WARNINGS} ${NR_FLOAT_FLAGS})
endfunction()

enable_testing()

add_subdirectory(third_party)
add_subdirectory(src/core)
add_subdirectory(src/dsp)
add_subdirectory(src/engines)
add_subdirectory(src/model)
add_subdirectory(src/update)
add_subdirectory(src/audio)
add_subdirectory(src/gfx)
add_subdirectory(src/ui)
add_subdirectory(src/app)
# The tool that makes the shipped sample kits (tools/make_kits.cpp); built with the tests.
if(NR_BUILD_TESTS)
    add_executable(nr_make_kits ${PROJECT_SOURCE_DIR}/tools/make_kits.cpp)
    target_link_libraries(nr_make_kits PRIVATE nr_audio)
    target_compile_options(nr_make_kits PRIVATE ${NR_WARNINGS} ${NR_FLOAT_FLAGS})
endif()
if(NR_BUILD_APP)
    add_subdirectory(src/platform)
    add_subdirectory(src/testcard)
    if(EXISTS ${PROJECT_SOURCE_DIR}/src/gallery/CMakeLists.txt)
        add_subdirectory(src/gallery)
    endif()
endif()
