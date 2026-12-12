# SPDX-License-Identifier: GPL-3.0-or-later
nr_module(audio DEPS nr_engines nr_model)
# The extra render threads (render_pool.cpp) need -pthread on the device's glibc 2.28 toolchain.
find_package(Threads REQUIRED)
target_link_libraries(nr_audio PUBLIC Threads::Threads)
nr_tests(audio)
