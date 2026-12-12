# SPDX-License-Identifier: GPL-3.0-or-later
nr_module(ui DEPS nr_gfx nr_model nr_audio nr_update nr_third_qrcodegen)
nr_tests(ui)
# The help cards' tests read the guide's own files (tests/ui/test_guide_data.cpp).
if(TARGET nr_ui_tests)
    target_compile_definitions(nr_ui_tests PRIVATE NR_GUIDE_DIR="${PROJECT_SOURCE_DIR}/guide")
    target_link_libraries(nr_ui_tests PRIVATE nr_third_json)
endif()
# The app's copy of the guide's data (ui/help/guide_data.cpp) must be what guide/ holds now.
if(NR_BUILD_TESTS)
    find_program(NR_GUIDE_PYTHON3 python3)
    if(NR_GUIDE_PYTHON3)
        add_test(NAME guide_export COMMAND ${NR_GUIDE_PYTHON3} ${PROJECT_SOURCE_DIR}/guide/app_export.py --check)
    endif()
endif()
