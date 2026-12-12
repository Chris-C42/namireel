# SPDX-License-Identifier: GPL-3.0-or-later
# The SDL platform layer as a library, and the namireel program built on it.
#
# nr_platform holds everything except the definition of nr::App: the window and GL context,
# the NanoVG Canvas, input, the audio device, the scripted headless runner, the command line,
# and nr::platformMain(). It sees only the declaration in src/app/app.h and never links nr_app,
# so a program can pair it with any App (see nr_platform_executable in the top CMakeLists.txt).

# SDL2: the package's CMake config where there is one (Ubuntu, the MinGW development package),
# pkg-config otherwise (cross toolchains with only sdl2.pc).
#
# The MinGW package would add -mwindows, which makes a program with no console: a shell does
# not wait for it or show its output, and scripted runs need both. So the programs are
# console programs, and platformMain lets go of a console it was given by Explorer.
set(SDL2_NO_MWINDOWS ON)
find_package(SDL2 CONFIG QUIET)
if(TARGET SDL2::SDL2)
    set(NR_SDL2_TARGET SDL2::SDL2)
else()
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(NR_SDL2 REQUIRED IMPORTED_TARGET sdl2)
    set(NR_SDL2_TARGET PkgConfig::NR_SDL2)
    if(NR_DEVICE)
        # The toolchain's sdl2.pc adds an rpath to /usr/lib. The device's SDL2 is in
        # /usr/trimui/lib and comes through LD_LIBRARY_PATH (the launcher sets it), so drop it.
        set_property(TARGET PkgConfig::NR_SDL2 PROPERTY INTERFACE_LINK_OPTIONS "")
    endif()
endif()

# std::thread (the ALSA backend) needs -pthread on the device's glibc 2.28 toolchain.
find_package(Threads REQUIRED)

file(GLOB nr_platform_srcs CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/*.cpp)
list(REMOVE_ITEM nr_platform_srcs
    ${CMAKE_CURRENT_SOURCE_DIR}/main.cpp ${CMAKE_CURRENT_SOURCE_DIR}/selftest_main.cpp)

# The evdev input and the ALSA output exist on Linux only (both are built on the desktop too,
# so they compile and can be tried there; SDL stays the desktop default). ALSA is required on
# the device and optional elsewhere.
set(nr_have_evdev 0)
set(nr_have_alsa 0)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set(nr_have_evdev 1)
    if(NR_DEVICE)
        find_package(ALSA REQUIRED)
    else()
        find_package(ALSA QUIET)
    endif()
    if(ALSA_FOUND)
        set(nr_have_alsa 1)
    endif()
endif()
if(NOT nr_have_evdev)
    list(REMOVE_ITEM nr_platform_srcs ${CMAKE_CURRENT_SOURCE_DIR}/evdev_input.cpp)
endif()
if(NOT nr_have_alsa)
    list(REMOVE_ITEM nr_platform_srcs ${CMAKE_CURRENT_SOURCE_DIR}/alsa_audio.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/capture_alsa.cpp)
endif()

add_library(nr_platform STATIC ${nr_platform_srcs})
target_include_directories(nr_platform PUBLIC ${PROJECT_SOURCE_DIR}/src)
# SDL, GL, and NanoVG stay private: only this folder may include their headers.
target_link_libraries(nr_platform
    PUBLIC nr_gfx nr_core
    PRIVATE nr_third_nanovg nr_third_glad nr_third_stb_image_write ${NR_SDL2_TARGET} Threads::Threads)
if(nr_have_alsa)
    target_link_libraries(nr_platform PRIVATE ALSA::ALSA)
endif()
target_compile_options(nr_platform PRIVATE ${NR_WARNINGS} ${NR_FLOAT_FLAGS})
# Programs keep a plain main() (src/platform/main.cpp); SDL's main wrapper is not used.
target_compile_definitions(nr_platform PRIVATE SDL_MAIN_HANDLED
    NR_HAVE_EVDEV=${nr_have_evdev} NR_HAVE_ALSA=${nr_have_alsa})
if(NR_DEVICE)
    # The Brick Pro build: ALSA and evdev by default, data on the SD card.
    target_compile_definitions(nr_platform PRIVATE NR_DEVICE_BUILD=1)
endif()

if(WIN32)
    # shell32 for the wide command line. -static pulls libstdc++, libgcc, and winpthread into
    # the program so SDL2.dll is the only DLL to ship; SDL2 itself stays a DLL because its
    # target names the import library directly.
    target_link_libraries(nr_platform PRIVATE shell32)
    target_link_options(nr_platform INTERFACE -static)
endif()

# The default --assets folder is "assets" beside the executable, so keep a copy there.
add_custom_target(nr_assets ALL
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        ${PROJECT_SOURCE_DIR}/assets ${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/assets
    COMMENT "Copying assets beside the programs")
add_dependencies(nr_platform nr_assets)

nr_platform_executable(namireel DEPS nr_app)

# The platform's own checks (the evdev parser, the sample conversion), in the test suite. The
# same checks run in any program with --self-test-input / --self-test-audio, on the device too.
if(NR_BUILD_TESTS)
    add_executable(nr_platform_selftest ${CMAKE_CURRENT_SOURCE_DIR}/selftest_main.cpp)
    target_link_libraries(nr_platform_selftest PRIVATE nr_platform)
    target_compile_options(nr_platform_selftest PRIVATE ${NR_WARNINGS} ${NR_FLOAT_FLAGS})
    add_test(NAME platform COMMAND nr_platform_selftest)
endif()
