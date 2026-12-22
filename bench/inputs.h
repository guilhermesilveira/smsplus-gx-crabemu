/* SPDX-License-Identifier: GPL-2.0-only */
#pragma once
#include "replay.h"

/* All inputs prepared before timing. Continue past the reference route
 * without loading a snapshot, disconnecting the sound chip or skipping frames. */
enum { EXTRA = 18000, TOTAL = ROUTE_FRAMES + EXTRA };
static inline uint16_t controle(unsigned f, int balloon)
{
    if (balloon) {
        if (f < 300) return 0;
        unsigned t = f - 300;
        return ((t % 52 < 23) ? PAD(B) : 0) | ((t / 52 % 5 == 3) ? PAD(A) : 0);
    }
    if (f < ROUTE_FRAMES) {
        uint16_t keys;
        section_at(f, &keys);
        return keys;
    }
    /* A fixed pattern exercises the battle menu and walks after battles.
     * No START button (pause). Not a route through the entire campaign. */
    unsigned t = f - ROUTE_FRAMES;
    static const uint16_t dirs[] = {PAD(RIGHT), PAD(UP), PAD(LEFT), PAD(DOWN)};
    if (t % 240 < 128) return t % 20 < 4 ? PAD(A) : 0;
    if (t % 240 < 218) return dirs[t / 240 % 4];
    return t % 240 < 222 ? PAD(B) : 0;
}
