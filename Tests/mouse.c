/**
 * @file mouse.c
 * @brief Check serial mouse framing, signed axes and all button combinations.
 */
#include "mouse_packet.h"

#include <assert.h>
#include <stdio.h>

/** @brief Send an arbitrary report, then check its exact signed output. */
static void check_report(int dx, int dy, unsigned buttons) {
    struct mouse_packet stream = {0};
    struct video_pointer result;
    unsigned x = (uint8_t)dx, y = (uint8_t)dy;
    unsigned header = 0x40 | (x >> 6) | ((y >> 4) & 12);
    if (buttons & VIDEO_BUTTON_LEFT)
        header |= 0x20;
    if (buttons & VIDEO_BUTTON_RIGHT)
        header |= 0x10;
    assert(mouse_decode(&stream, header, &result) == 0);
    assert(mouse_decode(&stream, x & 63, &result) == 0);
    assert(mouse_decode(&stream, y & 63, &result) == 1);
    assert(result.dx == dx && result.dy == dy && result.buttons == buttons);
}

/** @brief Lose bytes midway through a report and resume on the next header. */
static void check_loss(void) {
    struct mouse_packet stream = {0};
    struct video_pointer result;
    assert(!mouse_decode(&stream, 0x7f, &result));
    assert(!mouse_decode(&stream, 0x20, &result));
    assert(!mouse_decode(&stream, -2, &result));
    assert(!mouse_decode(&stream, 0x15, &result));
    assert(!mouse_decode(&stream, 0x70, &result));
    assert(!mouse_decode(&stream, 0x04, &result));
    assert(!mouse_decode(&stream, 0x40, &result));
    assert(!mouse_decode(&stream, 0x01, &result));
    assert(mouse_decode(&stream, 0x02, &result));
    assert(result.dx == 1 && result.dy == 2 && !result.buttons);
}

/** @brief Exercise every pair of signed motion bytes and button levels. */
int main(void) {
    int x, y;
    unsigned buttons;
    for (buttons = 0; buttons < 4; ++buttons)
        for (y = -128; y <= 127; ++y)
            for (x = -128; x <= 127; ++x)
                check_report(x, y, buttons);
    check_loss();
    puts("Serial mouse signed motion, button levels and packet recovery passed.");
    return 0;
}
