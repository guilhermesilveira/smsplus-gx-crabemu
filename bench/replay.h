/* SPDX-License-Identifier: GPL-2.0-only */
#pragma once
#include <libretro.h>

/* One 3,117-frame, single-player sequence. No patches or memory writes. */
#define PAD(n) (1u << RETRO_DEVICE_ID_JOYPAD_##n)
enum { INTRO, TOWN, MOVE, REST, BATTLE, COUNT };
enum { ROUTE_FRAMES = 3117, WARMUP = 180 };

static inline unsigned section_at(unsigned frame, uint16_t *buttons)
{
    *buttons = 0;
    if (frame < 1259) {
        if (frame >= 180 && frame < 184) *buttons = PAD(A);
        if (frame >= 219 && (frame - 219) % 16 < 4) *buttons = PAD(B);
        return INTRO;
    }
    if (frame < 1379) return TOWN;
    frame -= 1379;
    static const unsigned steps[][3] = {
        {56, PAD(LEFT), 24}, {70, PAD(DOWN), 24}, {175, PAD(RIGHT), 125},
        {123, PAD(DOWN), 20}, {75, PAD(RIGHT), 20}, {26, PAD(DOWN), 0}
    };
    for (unsigned i = 0; i < sizeof(steps) / sizeof(*steps); ++i) {
        if (frame < steps[i][0]) {
            *buttons = steps[i][1];
            return MOVE;
        }
        frame -= steps[i][0];
        if (frame < steps[i][2]) return REST;
        frame -= steps[i][2];
    }
    if (frame >= 420 && frame < 900 && (frame - 420) % 20 < 4) *buttons = PAD(A);
    return BATTLE;
}
