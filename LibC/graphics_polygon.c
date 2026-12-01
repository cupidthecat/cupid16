/**
 * @file graphics_polygon.c
 * @brief Draw closed paths and fill their visible scanlines on a native canvas.
 */
#include "graphics_internal.h"

#include <stdlib.h>
#include <string.h>

/** @brief Signed crossings at visible columns, with one bit per occupied column. */
struct polygon_row {
    int16_t *crossings;    ///< Signed totals relative to the left side of the clip.
    uint16_t occupied[40]; ///< Sixteen columns per word on a display up to 640 pixels wide.
};

/** @brief Check the palette and the complete near vertex array before drawing. */
static int valid_path(const struct graphics_canvas *canvas, const struct graphics_point *points,
                      uint16_t count, uint16_t color) {
    return canvas && color < graphics_colors(canvas->mode) &&
           count <= UINT16_MAX / sizeof *points && graphics_buffer(points, count * sizeof *points);
}

int graphics_polygon(const struct graphics_canvas *canvas, const struct graphics_point *points,
                     uint16_t count, uint16_t color) {
    if (!valid_path(canvas, points, count, color))
        return graphics_invalid();
    if (!count)
        return 0;
    if (count <= 2)
        return graphics_line(canvas, points[0], points[count - 1u], color);
    for (uint16_t i = 0, previous = count - 1u; i < count; previous = i++)
        if (graphics_line(canvas, points[previous], points[i], color) < 0)
            return -1;
    return 0;
}

/** @brief Intersect the polygon's local bounding box with the screen clip. */
static int visible_bounds(const struct graphics_canvas *canvas, const struct graphics_point *points,
                          uint16_t count, struct video_rect *visible) {
    struct graphics_point low = points[0], high = points[0];
    for (uint16_t i = 1; i < count; ++i) {
        if (points[i].x < low.x)
            low.x = points[i].x;
        if (points[i].x > high.x)
            high.x = points[i].x;
        if (points[i].y < low.y)
            low.y = points[i].y;
        if (points[i].y > high.y)
            high.y = points[i].y;
    }
    return graphics_visible(&canvas->clip, (int32_t)canvas->origin.x + low.x,
                            (int32_t)canvas->origin.y + low.y, (uint16_t)((int32_t)high.x - low.x),
                            (uint16_t)((int32_t)high.y - low.y), visible);
}

/**
 * @brief Find the first integer column on or to the right of an edge.
 * @param[in] top Endpoint with the smaller y coordinate.
 * @param[in] bottom Endpoint with the larger y coordinate.
 * @param[in] y Local row from top->y through bottom->y - 1.
 * @return Local column of the crossing.
 */
static int32_t crossing_x(const struct graphics_point *top, const struct graphics_point *bottom,
                          int32_t y) {
    int32_t dx = (int32_t)bottom->x - top->x;
    uint16_t rows = (uint16_t)(y - top->y), remainder;
    if (!rows || !dx)
        return top->x;
    uint16_t width = dx < 0 ? (uint16_t)-dx : (uint16_t)dx;
    uint16_t height = (uint16_t)((int32_t)bottom->y - top->y);
    uint16_t whole = graphics_divide_phase((uint32_t)rows * width, height, &remainder);
    if (dx < 0)
        return (int32_t)top->x - whole;
    return (int32_t)top->x + whole + (remainder != 0);
}

/** @brief Record the signed crossing and carry crossings left of the clip into column zero. */
static void record_crossing(struct polygon_row *row, int32_t x, int16_t width, int16_t direction) {
    if (x >= width)
        return;
    uint16_t column = x > 0 ? (uint16_t)x : 0;
    uint16_t *word = &row->occupied[column / 16u];
    uint16_t bit = 1u << (column % 16u);
    if (*word & bit)
        row->crossings[column] += direction;
    else {
        *word |= bit;
        row->crossings[column] = direction;
    }
}

/** @brief Emit each contiguous interior span once, skipping groups with no crossings. */
static int paint_row(const struct polygon_row *row, const struct video_rect *bounds, int16_t y,
                     enum graphics_fill_rule rule, uint16_t color) {
    int16_t winding = 0, start = 0;
    int inside = 0;
    for (int16_t group = 0; group < bounds->width; group += 16) {
        uint16_t bits = row->occupied[group / 16];
        for (int16_t x = group; bits; ++x, bits >>= 1) {
            if (!(bits & 1u))
                continue;
            winding += row->crossings[x];
            int next = rule == GRAPHICS_EVEN_ODD ? (winding & 1) : (winding != 0);
            if (!inside && next)
                start = x;
            if (inside && !next) {
                struct video_rect span = {bounds->x + start, y, x - start, 1};
                if (video_fill(&span, color) < 0)
                    return -1;
            }
            inside = next;
        }
    }
    if (inside) {
        struct video_rect span = {bounds->x + start, y, bounds->width - start, 1};
        return video_fill(&span, color);
    }
    return 0;
}

int graphics_fill_polygon(const struct graphics_canvas *canvas, const struct graphics_point *points,
                          uint16_t count, enum graphics_fill_rule rule, uint16_t color) {
    struct video_rect bounds;
    struct polygon_row row;
    int16_t small[32];
    int result = 0;
    if (!valid_path(canvas, points, count, color) ||
        (rule != GRAPHICS_EVEN_ODD && rule != GRAPHICS_NONZERO))
        return graphics_invalid();
    if (count < 3 || !visible_bounds(canvas, points, count, &bounds))
        return 0;
    if ((uint16_t)bounds.width > 16u * (sizeof row.occupied / sizeof *row.occupied))
        return graphics_invalid();
    row.crossings = bounds.width <= 32 ? small : malloc(bounds.width * sizeof *row.crossings);
    if (!row.crossings)
        return -1;
    int32_t origin = (int32_t)canvas->origin.x - bounds.x;
    for (int16_t y = bounds.y; y < bounds.y + bounds.height; ++y) {
        int32_t local = (int32_t)y - canvas->origin.y;
        memset(row.occupied, 0, ((bounds.width + 15u) / 16u) * sizeof *row.occupied);
        const struct graphics_point *a = &points[count - 1u];
        for (uint16_t i = 0; i < count; ++i) {
            const struct graphics_point *b = &points[i];
            if (a->y <= local && local < b->y)
                record_crossing(&row, origin + crossing_x(a, b, local), bounds.width, 1);
            else if (b->y <= local && local < a->y)
                record_crossing(&row, origin + crossing_x(b, a, local), bounds.width, -1);
            a = b;
        }
        result = paint_row(&row, &bounds, y, rule, color);
        if (result < 0)
            break;
    }
    if (row.crossings != small)
        free(row.crossings);
    return result;
}
