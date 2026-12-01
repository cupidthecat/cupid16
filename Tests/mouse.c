/**
 * @file mouse.c
 * @brief Check serial framing and PS/2 motion and button reports.
 */
#include "Input/Mouse/mouse_packet.h"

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

/** @brief Check PS/2 sign bits, screen coordinates and overflow handling. */
static void check_ps2(void) {
    struct video_pointer result;
    const uint8_t positive[] = {0x08, 255, 200};
    const uint8_t negative[] = {0x3f, 0, 255};
    const uint8_t overflow[] = {0xc9, 255, 36};

    mouse_decode_ps2(positive, &result);
    assert(result.dx == 255 && result.dy == -200 && !result.buttons);
    mouse_decode_ps2(negative, &result);
    assert(result.dx == -256 && result.dy == 1);
    assert(result.buttons == (VIDEO_BUTTON_LEFT | VIDEO_BUTTON_RIGHT | VIDEO_BUTTON_MIDDLE));
    mouse_decode_ps2(overflow, &result);
    assert(!result.dx && !result.dy && result.buttons == VIDEO_BUTTON_LEFT);
}

/** @brief Exercise both mouse report formats. */
int main(void) {
    int x, y;
    unsigned buttons;
    for (buttons = 0; buttons < 4; ++buttons)
        for (y = -128; y <= 127; ++y)
            for (x = -128; x <= 127; ++x)
                check_report(x, y, buttons);
    check_loss();
    check_ps2();
    puts("Serial and PS/2 mouse motion, button levels and packet recovery passed.");
    return 0;
}
