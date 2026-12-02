/**
 * @file graphics_curve.c
 * @brief Subdivide cubic Bezier curves into clipped line segments.
 */
#include "graphics_internal.h"

/** @brief Local coordinates in units of 1/256 pixel. */
struct subpixel {
    int32_t x;
    int32_t y;
};

/** @brief Endpoints and control points of one cubic segment. */
struct cubic {
    struct subpixel p[4];
};

/** @brief Bisect one control polygon without discarding the fractional pixel. */
static struct subpixel midpoint(struct subpixel a, struct subpixel b) {
    return (struct subpixel){(a.x + b.x) >> 1, (a.y + b.y) >> 1};
}

/** @brief Replace a cubic with its left half and save the right half. */
static void split(struct cubic *left, struct cubic *right) {
    struct subpixel a = midpoint(left->p[0], left->p[1]);
    struct subpixel b = midpoint(left->p[1], left->p[2]);
    struct subpixel c = midpoint(left->p[2], left->p[3]);
    struct subpixel d = midpoint(a, b), e = midpoint(b, c);
    struct subpixel center = midpoint(d, e);
    *right = (struct cubic){{center, e, c, left->p[3]}};
    *left = (struct cubic){{left->p[0], a, d, center}};
}

/** @brief Round a local position for the line rasterizer. */
static struct graphics_point pixel(struct subpixel p) {
    return (struct graphics_point){(p.x + 128) >> 8, (p.y + 128) >> 8};
}

/** @brief Test the two second differences on each axis against half a pixel. */
static int flat(const struct cubic *curve) {
    for (int i = 0; i < 2; ++i) {
        const struct subpixel *p = curve->p + i;
        int32_t dx = p[0].x - 2 * p[1].x + p[2].x;
        int32_t dy = p[0].y - 2 * p[1].y + p[2].y;
        if (dx < -128 || dx > 128 || dy < -128 || dy > 128)
            return 0;
    }
    return 1;
}

/** @brief Reject a control hull entirely beyond one of the four clip edges. */
static int outside(const struct graphics_canvas *canvas, const struct cubic *curve) {
    const struct video_rect *clip = &canvas->clip;
    unsigned common = 15;
    for (int i = 0; i < 4 && common; ++i) {
        struct graphics_point p = pixel(curve->p[i]);
        int32_t x = (int32_t)p.x + canvas->origin.x;
        int32_t y = (int32_t)p.y + canvas->origin.y;
        unsigned edges = (x < clip->x) | ((x >= clip->x + clip->width) << 1) |
                         ((y < clip->y) << 2) | ((y >= clip->y + clip->height) << 3);
        common &= edges;
    }
    return common != 0;
}

int graphics_curve(const struct graphics_canvas *canvas, const struct graphics_point points[4],
                   uint16_t color) {
    struct cubic curve, pending[10];
    unsigned count = 0;
    if (!canvas || color >= graphics_colors(canvas->mode) ||
        !graphics_buffer(points, 4u * sizeof *points))
        return graphics_invalid();
    if (!canvas->clip.width || !canvas->clip.height)
        return 0;
    for (int i = 0; i < 4; ++i)
        curve.p[i] = (struct subpixel){(int32_t)points[i].x * 256, (int32_t)points[i].y * 256};
    for (;;) {
        if (!outside(canvas, &curve)) {
            // Each split quarters the second-difference bound. Ten pending
            // halves cover even opposite ends of the signed coordinate range.
            if (count < sizeof pending / sizeof *pending && !flat(&curve)) {
                split(&curve, &pending[count++]);
                continue;
            }
            if (graphics_line(canvas, pixel(curve.p[0]), pixel(curve.p[3]), color) < 0)
                return -1;
        }
        if (!count)
            return 0;
        curve = pending[--count];
    }
}
