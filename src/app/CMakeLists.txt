# SPDX-License-Identifier: GPL-3.0-or-later
nr_module(app DEPS nr_ui nr_update)
# The worker thread that prints and saves (app/jobs.h) needs -pthread on the device's glibc
# 2.28 toolchain.
find_package(Threads REQUIRED)
target_link_libraries(nr_app PUBLIC Threads::Threads)
nr_tests(app)

# The SOUND room's lists, browsers, and patches have their own test program, so that work on
# them and work on the rest of the app can go on side by side. It drives the real app through
# the same harness as the app tests.
if(NR_BUILD_TESTS)
    file(GLOB_RECURSE nr_sound_test_srcs CONFIGURE_DEPENDS ${PROJECT_SOURCE_DIR}/tests/sound/*.cpp)
    if(nr_sound_test_srcs)
        add_executable(nr_sound_tests ${nr_sound_test_srcs}
            ${PROJECT_SOURCE_DIR}/tests/app/harness.cpp
            ${PROJECT_SOURCE_DIR}/tests/app/fake_drum.cpp
            ${PROJECT_SOURCE_DIR}/tests/app/alloc_count.cpp
            ${PROJECT_SOURCE_DIR}/tests/test_main.cpp)
        target_include_directories(nr_sound_tests PRIVATE ${PROJECT_SOURCE_DIR}/tests ${PROJECT_SOURCE_DIR}/tests/app)
        target_link_libraries(nr_sound_tests PRIVATE nr_app nr_third_doctest)
        target_compile_options(nr_sound_tests PRIVATE ${NR_WARNINGS})
        target_compile_definitions(nr_sound_tests PRIVATE
            NR_TEST_DATA_DIR="${PROJECT_SOURCE_DIR}/tests/data"
            NR_ASSET_DIR="${PROJECT_SOURCE_DIR}/assets")
        add_test(NAME sound COMMAND nr_sound_tests)
    endif()
endif()
