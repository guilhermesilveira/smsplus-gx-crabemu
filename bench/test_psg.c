/* SPDX-License-Identifier: GPL-2.0-only
 * Exercise the private helpers directly, without the frontend or a game. */
#include <stdint.h>
#include <stdio.h>
#include "sn76489.c"

int main(void)
{
    sn76489_t chip = {0};
    if (sn76489_init(&chip, 3579545, 44100, 16, 9) != 0) return 1;
    if (volume_values[3] != 760 || volume_values[15] != 0) return 2;
    for (unsigned i = 0; i < 15; ++i) {
        /* Derive the expected value independently by stepping the amplitude. */
        double expected = 760.0;
        for (unsigned j = 3; j < i; ++j) expected /= 1.2589254117941673;
        for (unsigned j = i; j < 3; ++j) expected *= 1.2589254117941673;
        if (fabs(volume_values[i] - expected) > 0.5) return 3;
    }
    for (unsigned i = 0; i < 65536; ++i) {
        unsigned expected = 0;
        for (unsigned j = 0; j < 16; ++j) expected += (i >> j) & 1u;
        if (feedback_bit(i) != expected % 2) return 4;
    }
    puts("{\"levels\":16,\"feedback_cases\":65536}");
    return 0;
}
