// SPDX-License-Identifier: GPL-3.0-or-later
// The whole program: hand over to the platform layer. Shared by every executable made with
// nr_platform_executable(); which nr::App runs is decided by what the executable links.
#include "platform/platform_main.h"

int main(int argc, char** argv) {
    return nr::platformMain(argc, argv);
}
