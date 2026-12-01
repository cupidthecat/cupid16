/**
 * @file dial.c
 * @brief Rasterize the clock face and hands using integer coordinates.
 */
#include "dial.h"

/** @brief Sine of the first quarter-turn at six-degree steps, scaled by 256. */
static const int16_t quarter[] = {0,   27,  53,  79,  104, 128, 150, 171,
                                  190, 207, 222, 234, 243, 250, 255, 256};

/** @brief Reflect a sixtieth of a turn into the first quadrant. */
static int16_t sine(uint16_t step) {
    step %= 60;
    if (step <= 15)
        return quarter[step];
    if (step <= 30)
        return quarter[30 - step];
    if (step <= 45)
        return -quarter[step - 30];
    return -quarter[60 - step];
}

/** @brief Locate a hand tip clockwise from twelve o'clock. */
static struct graphics_point tip(struct graphics_point center, int16_t length, uint16_t step) {
    center.x += length * sine(step) / 256;
    center.y -= length * sine(step + 15) / 256;
    return center;
}

int clock_draw_dial(const struct graphics_canvas *canvas, struct graphics_point center,
                    int16_t radius, const struct tm *parts) {
    int16_t x = radius;
    for (int16_t y = 0; y <= radius; ++y) {
        while (x * x + y * y > radius * radius)
            --x;
        struct video_rect span = {center.x - x, center.y - y, x * 2 + 1, 1};
        if (graphics_fill(canvas, &span, 15) < 0)
            return -1;
        span.y = center.y + y;
        if (y && graphics_fill(canvas, &span, 15) < 0)
            return -1;
    }
    for (uint16_t step = 0; step < 60; step += 5) {
        int16_t length = step % 15 ? 2 : 4;
        if (graphics_line(canvas, tip(center, radius - length, step), tip(center, radius, step),
                          0) < 0)
            return -1;
    }
    uint16_t hour = (parts->tm_hour % 12) * 5 + parts->tm_min / 12;
    int16_t fraction = parts->tm_min % 12;
    struct graphics_point hand = tip(center, radius / 2, hour);
    struct graphics_point next = tip(center, radius / 2, hour + 1);
    hand.x += (next.x - hand.x) * fraction / 12;
    hand.y += (next.y - hand.y) * fraction / 12;
    if (graphics_line(canvas, center, tip(center, radius - 6, parts->tm_min), 0) < 0 ||
        graphics_line(canvas, center, hand, 1) < 0)
        return -1;
    return graphics_line(canvas, center, tip(center, radius - 4, parts->tm_sec), 4);
}
