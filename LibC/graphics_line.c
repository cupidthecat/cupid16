/**
 * @file graphics_line.c
 * @brief Phase-preserving line clipping and Bresenham span generation.
 */
#include "graphics_internal.h"

/** @brief One line represented along the axis with the greater pixel distance. */
struct line_axis {
    int32_t major;   ///< First coordinate on the increasing axis.
    int32_t minor;   ///< Other coordinate at the first endpoint.
    uint16_t length; ///< Number of steps along the increasing axis.
    uint16_t rise;   ///< Magnitude of change on the other axis.
    int16_t step;    ///< Direction of the minor coordinate.
    int16_t first;   ///< First permitted major coordinate.
    int16_t last;    ///< Exclusive permitted major coordinate.
    int16_t low;     ///< First permitted minor coordinate.
    int16_t high;    ///< Exclusive permitted minor coordinate.
    uint16_t swap;   ///< Nonzero when the vertical axis is the major axis.
};

/** @brief Divide a double-word phase by its nonzero step count. */
static uint16_t divide_phase(uint32_t phase, uint16_t divisor, uint16_t *remainder) {
#ifdef __ia16__
    uint16_t quotient = (uint16_t)phase;
    uint16_t rest = (uint16_t)(phase >> 16);
    __asm__ volatile("divw %2" : "+a"(quotient), "+d"(rest) : "rm"(divisor) : "cc");
    *remainder = rest;
    return quotient;
#else
    *remainder = phase % divisor;
    return phase / divisor;
#endif
}

/** @brief Emit one horizontal or vertical run in physical screen coordinates. */
static int draw_run(const struct line_axis *axis, int16_t start, int16_t end, int16_t minor,
                    uint16_t color) {
    struct video_rect span;
    if (axis->swap)
        span = (struct video_rect){minor, start, 1, end - start};
    else
        span = (struct video_rect){start, minor, end - start, 1};
    return video_fill(&span, color);
}

/** @brief Skip invisible steps, then group adjacent visible pixels into runs. */
static int raster_line(const struct line_axis *axis, uint16_t color) {
    int32_t last = axis->major + axis->length;
    int32_t minor = axis->minor;
    uint16_t error = axis->length / 2u;
    int16_t start, end, major, run;

    if (last < axis->first || axis->major >= axis->last || axis->low >= axis->high ||
        axis->first >= axis->last)
        return 0;
    start = axis->major < axis->first ? axis->first : (int16_t)axis->major;
    end = last >= axis->last ? axis->last : (int16_t)(last + 1);
    if (start != axis->major) {
        uint16_t skipped = (uint16_t)(start - axis->major);
        uint32_t phase = (uint32_t)skipped * axis->rise + error;
        uint16_t advance = divide_phase(phase, axis->length, &error);
        minor += axis->step > 0 ? (int32_t)advance : -(int32_t)advance;
    }

    run = start;
    for (major = start; major < end; ++major) {
        uint32_t next = (uint32_t)error + axis->rise;
        if (major + 1 == end || (axis->length && next >= axis->length)) {
            if (minor >= axis->low && minor < axis->high &&
                draw_run(axis, run, major + 1, (int16_t)minor, color) < 0)
                return -1;
            if (major + 1 == end)
                break;
            run = major + 1;
            minor += axis->step;
            next -= axis->length;
        }
        error = (uint16_t)next;
    }
    return 0;
}

/** @brief Order endpoints consistently and choose the axis to rasterize. */
static struct line_axis make_axis(const struct graphics_canvas *canvas, struct graphics_point a,
                                  struct graphics_point b) {
    int32_t dx = (int32_t)b.x - a.x, dy = (int32_t)b.y - a.y;
    uint16_t horizontal = dx < 0 ? (uint16_t)-dx : (uint16_t)dx;
    uint16_t vertical = dy < 0 ? (uint16_t)-dy : (uint16_t)dy;
    const struct video_rect *clip = &canvas->clip;
    struct line_axis axis;

    if (horizontal >= vertical) {
        axis = (struct line_axis){(int32_t)canvas->origin.x + (dx < 0 ? b.x : a.x),
                                  (int32_t)canvas->origin.y + (dx < 0 ? b.y : a.y),
                                  horizontal,
                                  vertical,
                                  (dx < 0 ? -dy : dy) < 0 ? -1 : 1,
                                  clip->x,
                                  clip->x + clip->width,
                                  clip->y,
                                  clip->y + clip->height,
                                  0};
    } else {
        axis = (struct line_axis){(int32_t)canvas->origin.y + (dy < 0 ? b.y : a.y),
                                  (int32_t)canvas->origin.x + (dy < 0 ? b.x : a.x),
                                  vertical,
                                  horizontal,
                                  (dy < 0 ? -dx : dx) < 0 ? -1 : 1,
                                  clip->y,
                                  clip->y + clip->height,
                                  clip->x,
                                  clip->x + clip->width,
                                  1};
    }
    return axis;
}

int graphics_line(const struct graphics_canvas *canvas, struct graphics_point first,
                  struct graphics_point last, uint16_t color) {
    struct line_axis axis;
    if (!canvas || color >= graphics_colors(canvas->mode))
        return graphics_invalid();
    axis = make_axis(canvas, first, last);
    return raster_line(&axis, color);
}
