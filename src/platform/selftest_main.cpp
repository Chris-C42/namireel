// SPDX-License-Identifier: GPL-3.0-or-later
// nr_platform_selftest: the platform layer's device-free checks, for ctest.
#include "platform/selftest.h"

int main() {
    const int input = nr::plat::runInputSelfTest();
    const int audio = nr::plat::runAudioSelfTest();
    return input != 0 || audio != 0 ? 1 : 0;
}
