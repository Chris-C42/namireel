// SPDX-License-Identifier: GPL-3.0-or-later
// Compiles the stb_image_write implementation once. Only the callback writer is used
// (the platform layer does its own file access), so stdio is left out.
#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STBI_WRITE_NO_STDIO
#include "stb_image_write.h"
