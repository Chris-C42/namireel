# SPDX-License-Identifier: GPL-3.0-or-later
# dr_wav is for the sampler, which reads WAV files outside the audio path.
nr_module(engines DEPS nr_dsp nr_third_drwav)
nr_tests(engines)

# The Brick Pro's compiler (GCC 8.3) only turns loops into NEON code when asked; the desktop's
# does it by itself. Grotto and Swell are written as short loops over a chunk for exactly
# that, and without it they take about twice as long on the device: a reverb on three tracks
# was half of a full tape's load. The flag is given to these two files only, because it can
# change which multiply and add the compiler fuses, and so the last bit of a result: for these
# two the device's output is the same bit for bit with and without it, and for some other
# files (Sluice, the generic record stage) it is not. Check any change here on the device with
# `namireel --bench hashes`, before and after: every line must stay the same.
# Wave 9's two effects are written the same way and have it from the start (they had no output
# before it to keep), and so have the two that work in grains,
# wave 11's Silt and wave 12's Eddy.
if(NR_DEVICE)
    set_source_files_properties(
        ${CMAKE_CURRENT_SOURCE_DIR}/fx/grotto.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/fx/swell.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/fx/breaker.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/fx/spindrift.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/fx/eddy.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/inst/silt.cpp
        PROPERTIES COMPILE_OPTIONS "-ftree-vectorize")
endif()
