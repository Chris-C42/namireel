# Vendored libraries. Each keeps its own licence; see README.md in this folder.

add_library(nr_third_doctest INTERFACE)
target_include_directories(nr_third_doctest SYSTEM INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/doctest)

add_library(nr_third_json INTERFACE)
target_include_directories(nr_third_json SYSTEM INTERFACE ${CMAKE_CURRENT_SOURCE_DIR})

add_library(nr_third_drwav STATIC dr_libs/dr_wav_impl.c)
target_include_directories(nr_third_drwav SYSTEM PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/dr_libs)

# QR codes for the in-app help (src/ui/help/qr.h): Project Nayuki's library, as published.
add_library(nr_third_qrcodegen STATIC qrcodegen/qrcodegen.cpp)
target_include_directories(nr_third_qrcodegen SYSTEM PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/qrcodegen)
target_compile_options(nr_third_qrcodegen PRIVATE -w)

# The three below are used by the platform layer only (src/platform).

# GLES2 function loader. Fed by SDL_GL_GetProcAddress, so nothing links a GLES library.
add_library(nr_third_glad STATIC glad/src/gles2.c)
target_include_directories(nr_third_glad SYSTEM PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/glad/include)
target_compile_options(nr_third_glad PRIVATE -w)

# NanoVG core (paths, tessellation, text through fontstash and stb_truetype). Its GL backend
# is the header nanovg_gl.h, compiled inside src/platform after the loader's header.
add_library(nr_third_nanovg STATIC nanovg/nanovg.c)
target_include_directories(nr_third_nanovg SYSTEM PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/nanovg)
target_compile_options(nr_third_nanovg PRIVATE -w)
if(NOT WIN32)
    target_link_libraries(nr_third_nanovg PUBLIC m)
endif()

add_library(nr_third_stb_image_write STATIC stb/stb_image_write_impl.c)
target_include_directories(nr_third_stb_image_write SYSTEM PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/stb)
target_compile_options(nr_third_stb_image_write PRIVATE -w)
