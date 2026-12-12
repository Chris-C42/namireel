# SPDX-License-Identifier: GPL-3.0-or-later
# Updates over Wi-Fi (update/updater.h): the lane file, the checks, and the work behind the
# updates card. No SDL and no drawing; the app (src/app) puts it on the screen.
nr_module(update DEPS nr_model nr_third_json)
find_package(Threads REQUIRED)
target_link_libraries(nr_update PUBLIC Threads::Threads)
nr_tests(update)

# From end to end: the real launcher and run.sh under BusyBox ash (or dash), the real updater
# (namireel --update-tool) with curl and tar, and tools/release.py, against a folder standing in
# for the SD card (tests/update/e2e.sh). Linux only; it needs python3 and curl.
if(NR_BUILD_TESTS AND NR_BUILD_APP AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
    find_program(NR_PYTHON3 python3)
    find_program(NR_CURL curl)
    if(NR_PYTHON3 AND NR_CURL)
        add_test(NAME update_e2e COMMAND sh ${PROJECT_SOURCE_DIR}/tests/update/e2e.sh $<TARGET_FILE:namireel>
                 ${PROJECT_SOURCE_DIR})
    endif()
endif()
