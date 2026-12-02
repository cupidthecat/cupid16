/**
 * @file graphics.c
 * @brief Check native canvas geometry with an independent pixel renderer.
 */
#include <graphics.h>

#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>

#define WIDTH 79
#define HEIGHT 17

/** @brief Small framebuffer representing the test clip's surroundings. */
static uint8_t actual[HEIGHT][WIDTH];
/** @brief Pixels drawn by the independent line sampler. */
static uint8_t expected[HEIGHT][WIDTH];
/** @brief Number of device calls made for the current drawing. */
static unsigned fills, writes;
/** @brief Return a device error at the next fill when set. */
static int fail_fill;

int video_fill(const struct video_rect *span, uint16_t color) {
    int x, y;
    if (fail_fill) {
        errno = EIO;
        return -1;
    }
    assert(span->x >= 0 && span->y >= 0 && span->width > 0 && span->height > 0);
    assert(span->x + span->width <= WIDTH && span->y + span->height <= HEIGHT);
    for (y = span->y; y < span->y + span->height; ++y)
        for (x = span->x; x < span->x + span->width; ++x)
            actual[y][x] = color;
    ++fills;
    return 0;
}

int video_write_row(const struct video_row *row, const uint8_t *pixels) {
    assert(row->y < HEIGHT && row->x + row->count <= WIDTH && row->count);
    memcpy(actual[row->y] + row->x, pixels, row->count);
    ++writes;
    return 0;
}

int video_read_row(const struct video_row *row, uint8_t *pixels) {
    assert(row->y < HEIGHT && row->x + row->count <= WIDTH);
    memcpy(pixels, actual[row->y] + row->x, row->count);
    return 0;
}

/** @brief Record the device request to check the mapping after clipping. */
static struct video_transfer transfer;
static unsigned transfer_calls;

int video_transfer(const struct video_transfer *area, enum video_mix mix) {
    assert(mix == VIDEO_COPY);
    transfer = *area;
    ++transfer_calls;
    return 0;
}

/** @brief Leave a pixel only if it lies inside the configured screen clip. */
static void plot(const struct video_rect *clip, int32_t x, int32_t y) {
    if (x >= clip->x && x < clip->x + clip->width && y >= clip->y && y < clip->y + clip->height)
        expected[y][x] = 7;
}

/** @brief Evaluate the unclipped line with per-pixel division before clipping. */
static void sample_line(const struct graphics_canvas *canvas, struct graphics_point first,
                        struct graphics_point last) {
    int32_t x = first.x, y = first.y;
    int32_t dx = (int32_t)last.x - x, dy = (int32_t)last.y - y;
    uint32_t w = dx < 0 ? -dx : dx, h = dy < 0 ? -dy : dy;
    uint32_t i;

    if (!w && !h) {
        plot(&canvas->clip, x + canvas->origin.x, y + canvas->origin.y);
        return;
    }
    if (w >= h && dx < 0) {
        x = last.x;
        y = last.y;
        dy = -dy;
    }
    if (h > w && dy < 0) {
        x = last.x;
        y = last.y;
        dx = -dx;
    }
    x += canvas->origin.x;
    y += canvas->origin.y;
    if (w >= h) {
        for (i = 0; i <= w; ++i) {
            int32_t offset = (i * h + w / 2u) / w;
            plot(&canvas->clip, x + (int32_t)i, y + (dy < 0 ? -offset : offset));
        }
    } else {
        for (i = 0; i <= h; ++i) {
            int32_t offset = (i * w + h / 2u) / h;
            plot(&canvas->clip, x + (dx < 0 ? -offset : offset), y + (int32_t)i);
        }
    }
}

/** @brief Compare the SDK run against the sampler and against reversal. */
static void check_line(const struct graphics_canvas *canvas, struct graphics_point a,
                       struct graphics_point b) {
    memset(expected, 0, sizeof expected);
    sample_line(canvas, a, b);
    memset(actual, 0, sizeof actual);
    assert(graphics_line(canvas, a, b, 7) == 0);
    assert(memcmp(actual, expected, sizeof actual) == 0);
    memset(actual, 0, sizeof actual);
    assert(graphics_line(canvas, b, a, 7) == 0);
    assert(memcmp(actual, expected, sizeof actual) == 0);
}

/** @brief Check all slopes in a grid plus full signed-coordinate extremes. */
static void check_lines(void) {
    struct graphics_canvas canvas;
    const struct video_rect clip = {3, 2, 13, 9};
    int x, y, tx, ty;
    assert(graphics_init(&canvas, VIDEO_PLANAR) == 0);
    graphics_origin(&canvas, (struct graphics_point){4, 5});
    assert(graphics_clip(&canvas, &clip) == 0);
    for (x = -9; x <= 9; x += 3)
        for (y = -9; y <= 9; y += 3)
            for (tx = -9; tx <= 9; tx += 3)
                for (ty = -9; ty <= 9; ty += 3)
                    check_line(&canvas, (struct graphics_point){x, y},
                               (struct graphics_point){tx, ty});
    check_line(&canvas, (struct graphics_point){INT16_MIN, INT16_MIN},
               (struct graphics_point){INT16_MAX, INT16_MAX});
    check_line(&canvas, (struct graphics_point){INT16_MIN, INT16_MAX},
               (struct graphics_point){INT16_MAX, INT16_MIN});
    check_line(&canvas, (struct graphics_point){0, INT16_MIN},
               (struct graphics_point){1, INT16_MAX});
    fills = 0;
    assert(graphics_line(&canvas, (struct graphics_point){INT16_MIN, 0},
                         (struct graphics_point){INT16_MAX, 0}, 7) == 0);
    assert(fills == 1);
}

/** @brief Check translated clips, out-of-range colors and strided row transfers. */
static void check_bitmaps(void) {
    const uint8_t pixels[] = {201, 201, 201, 201, 9, 8, 8, 199, 9, 0xff, 10};
    const struct video_rect bounds = {1, 2, 7, 4};
    const struct video_rect area = {-10, -10, 14, 14};
    const struct graphics_point at = {-2, -1};
    struct graphics_canvas canvas;
    struct graphics_image image = {pixels, sizeof pixels, 3, 3, 4, 0xff};

    assert(graphics_init(&canvas, VIDEO_PLANAR) == 0);
    graphics_origin(&canvas, (struct graphics_point){2, 2});
    assert(graphics_clip(&canvas, &bounds) == 0);
    memset(actual, 0, sizeof actual);
    assert(graphics_fill(&canvas, &area, 4) == 0);
    assert(actual[1][1] == 0 && actual[2][0] == 0 && actual[2][1] == 4 && actual[5][5] == 4);
    assert(graphics_blit(&canvas, at, &image) == 0);
    assert(actual[2][0] == 0 && actual[2][1] == 8 && actual[2][2] == 8);
    assert(actual[3][0] == 0 && actual[3][1] == 4 && actual[3][2] == 10);
    image.transparent = -1;
    fills = 0;
    assert(graphics_blit(&canvas, at, &image) == -1 && errno == EINVAL && !fills);
    --image.bytes;
    assert(graphics_blit(&canvas, at, &image) == -1 && errno == EINVAL);

    assert(graphics_init(&canvas, VIDEO_INDEXED) == 0);
    assert(graphics_clip(&canvas, &bounds) == 0);
    ++image.bytes;
    writes = 0;
    assert(graphics_blit(&canvas, (struct graphics_point){1, 2}, &image) == 0);
    assert(writes == 3 && actual[2][1] == 201 && actual[4][2] == 0xff);
    image.transparent = 0xff;
    writes = 0;
    assert(graphics_blit(&canvas, (struct graphics_point){1, 2}, &image) == 0);
    assert(writes == 4);
}

/** @brief Check metrics, visible glyph rows, fallback and short buffers. */
static void check_text(void) {
    const uint8_t rows[] = {0x40, 0xe0, 0xa0, 0x80, 0x40, 0x20};
    struct graphics_font font = {rows, sizeof rows, 3, 3, 4, 5, 'A', 'B', 'A'};
    const struct video_rect clip = {5, 2, 9, 11};
    const struct graphics_point at = {4, 2};
    const char text[] = {'A', 'B', '\n', (char)0xff};
    struct graphics_canvas canvas;
    struct graphics_extent size;

    assert(graphics_init(&canvas, VIDEO_PLANAR) == 0);
    assert(graphics_clip(&canvas, &clip) == 0);
    assert(graphics_measure_text(&font, text, sizeof text, &size) == 0);
    assert(size.width == 8 && size.height == 10);
    assert(graphics_measure_text(&font, 0, 0, &size) == 0 && !size.width && !size.height);
    memset(actual, 0, sizeof actual);
    assert(graphics_text(&canvas, &font, at, text, sizeof text, 12) == 0);
    assert(actual[2][5] == 12 && actual[2][8] == 12 && actual[3][4] == 0);
    assert(actual[3][6] == 12 && actual[3][9] == 12 && actual[4][10] == 12);
    assert(actual[7][5] == 12 && actual[7][6] == 0 && actual[8][6] == 12);
    assert(actual[6][5] == 0 && actual[5][5] == 0 && actual[9][4] == 0);
    --font.bytes;
    assert(graphics_text(&canvas, &font, at, text, sizeof text, 12) == -1 && errno == EINVAL);
    assert(graphics_measure_text(&font, text, sizeof text, &size) == -1 && errno == EINVAL);
}

/** @brief Count crossings of a ray from one test pixel using exact signed products. */
static int pixel_winding(const struct graphics_point *points, uint16_t count, int32_t x,
                         int32_t y) {
    int winding = 0;
    for (uint16_t i = 0, j = count - 1u; i < count; j = i++) {
        struct graphics_point a = points[j], b = points[i];
        int64_t side = ((int64_t)b.x - a.x) * (y - a.y) - ((int64_t)b.y - a.y) * (x - a.x);
        if (a.y <= y && y < b.y && side > 0)
            ++winding;
        if (b.y <= y && y < a.y && side < 0)
            --winding;
    }
    return winding;
}

/** @brief Compare both fill rules and the closed outline with independent pixel samplers. */
static void check_path(const struct graphics_canvas *canvas, const struct graphics_point *points,
                       uint16_t count) {
    struct video_rect clip = canvas->clip;
    for (int rule = GRAPHICS_EVEN_ODD; rule <= GRAPHICS_NONZERO; ++rule) {
        memset(expected, 0, sizeof expected);
        for (int y = clip.y; y < clip.y + clip.height; ++y)
            for (int x = clip.x; x < clip.x + clip.width; ++x) {
                int winding =
                    pixel_winding(points, count, x - canvas->origin.x, y - canvas->origin.y);
                if (rule == GRAPHICS_EVEN_ODD ? winding % 2 != 0 : winding != 0)
                    expected[y][x] = 7;
            }
        memset(actual, 0, sizeof actual);
        assert(graphics_fill_polygon(canvas, points, count, rule, 7) == 0);
        assert(!memcmp(expected, actual, sizeof actual));
    }
    memset(actual, 0, sizeof actual);
    memset(expected, 0, sizeof expected);
    for (uint16_t i = 0, j = count - 1u; i < count; j = i++)
        sample_line(canvas, points[j], points[i]);
    assert(graphics_polygon(canvas, points, count, 7) == 0);
    assert(!memcmp(expected, actual, sizeof actual));
}

/** @brief Exercise clipping, shared edges, winding multiplicity and the limits of a near path. */
static void check_polygons(void) {
    const struct video_rect clip = {3, 1, WIDTH - 5, HEIGHT - 3};
    const struct graphics_point twice[] = {{-5, -3}, {67, -3}, {67, 14}, {-5, 14},
                                           {-5, -3}, {67, -3}, {67, 14}, {-5, 14}};
    const struct graphics_point limits[] = {{INT16_MIN, INT16_MIN},
                                            {INT16_MAX, INT16_MAX},
                                            {INT16_MAX, INT16_MIN},
                                            {INT16_MIN, INT16_MAX}};
    struct graphics_point points[17];
    struct graphics_canvas canvas;
    uint32_t seed = 1234;
    assert(!graphics_init(&canvas, VIDEO_INDEXED));
    assert(!graphics_clip(&canvas, &clip));
    graphics_origin(&canvas, (struct graphics_point){6, 2});
    check_path(&canvas, NULL, 0);
    for (uint16_t n = 1; n <= 8; ++n)
        check_path(&canvas, twice, n);
    check_path(&canvas, limits, 4);
    for (unsigned trial = 0; trial < 100; ++trial) {
        for (unsigned i = 0; i < 17; ++i) {
            seed = seed * 1664525u + 1013904223u;
            points[i] = (struct graphics_point){(int)((seed >> 24) % 110) - 18,
                                                (int)((seed >> 16) % 40) - 12};
        }
        check_path(&canvas, points, 17);
    }
    graphics_origin(&canvas, (struct graphics_point){INT16_MAX, INT16_MAX});
    check_path(&canvas, limits, 4);
    graphics_origin(&canvas, (struct graphics_point){INT16_MIN, INT16_MIN});
    check_path(&canvas, limits, 4);
    graphics_origin(&canvas, (struct graphics_point){0, 0});
    fills = 0;
    assert(graphics_fill_polygon(&canvas, twice, 8, GRAPHICS_EVEN_ODD, 7) == 0 && !fills);
    assert(graphics_fill_polygon(&canvas, twice, 8, GRAPHICS_NONZERO, 7) == 0 && fills == 13);
    fail_fill = 1;
    assert(graphics_fill_polygon(&canvas, twice, 8, GRAPHICS_NONZERO, 7) == -1 && errno == EIO);
    assert(graphics_polygon(&canvas, twice, 8, 7) == -1 && errno == EIO);
    fail_fill = 0;
    fills = 0;
    assert(graphics_fill_polygon(&canvas, NULL, 3, GRAPHICS_NONZERO, 7) == -1 && errno == EINVAL);
    assert(graphics_fill_polygon(&canvas, twice, 8, 99, 7) == -1 && errno == EINVAL);
    assert(graphics_fill_polygon(&canvas, twice, 16384, GRAPHICS_NONZERO, 7) == -1 &&
           errno == EINVAL);
    assert(graphics_polygon(&canvas, twice, 8, 256) == -1 && errno == EINVAL && !fills);
    canvas.clip = (struct video_rect){0, 0, 641, HEIGHT};
    assert(graphics_fill_polygon(&canvas, limits, 4, GRAPHICS_NONZERO, 7) == -1 && errno == EINVAL);
}

/** @brief Check degenerate curves, reversed control points and errors from the line renderer. */
static void check_curves(void) {
    struct graphics_canvas canvas;
    const struct graphics_point arch[] = {{0, 0}, {20, 16}, {40, 16}, {60, 0}};
    const struct graphics_point reverse[] = {arch[3], arch[2], arch[1], arch[0]};
    const struct graphics_point dot[4] = {{4, 3}, {4, 3}, {4, 3}, {4, 3}};
    assert(!graphics_init(&canvas, VIDEO_PLANAR));
    memset(actual, 0, sizeof actual);
    assert(!graphics_curve(&canvas, arch, 7));
    assert(actual[0][0] && actual[12][30] && actual[0][60]);
    memcpy(expected, actual, sizeof expected);
    memset(actual, 0, sizeof actual);
    assert(!graphics_curve(&canvas, reverse, 7));
    assert(!memcmp(actual, expected, sizeof actual));
    assert(!graphics_curve(&canvas, dot, 7) && actual[3][4] == 7);
    fail_fill = 1;
    assert(graphics_curve(&canvas, arch, 7) < 0 && errno == EIO);
    graphics_origin(&canvas, (struct graphics_point){INT16_MIN, INT16_MAX});
    assert(!graphics_curve(&canvas, arch, 7));
    fail_fill = 0;
    assert(graphics_curve(&canvas, NULL, 7) < 0 && errno == EINVAL);
    assert(graphics_curve(&canvas, arch, 16) < 0 && errno == EINVAL);
}

/** @brief Check coupled source and destination clipping after translation. */
static void check_transfer(void) {
    struct graphics_canvas canvas;
    const struct video_rect clip = {7, 5, 12, 8};
    struct video_rect source = {-6, -2, 25, 16};
    struct graphics_point at = {2, 3};
    assert(!graphics_init(&canvas, VIDEO_INDEXED));
    assert(!graphics_clip(&canvas, &clip));
    graphics_origin(&canvas, (struct graphics_point){2, 1});
    assert(!graphics_transfer(&canvas, &source, at, VIDEO_COPY));
    uint8_t saved[16];
    struct video_rect part = {4, 3, 3, 3};
    memset(actual, 7, sizeof actual);
    memset(saved, 99, sizeof saved);
    assert(!graphics_capture(&canvas, &part, saved, 5, sizeof saved));
    for (unsigned i = 0; i < sizeof saved; ++i)
        assert(saved[i] == (i == 6 || i == 7 || i == 11 || i == 12 ? 7 : 99));
    assert(graphics_capture(&canvas, &part, saved, 5, 12) < 0 && errno == EINVAL);
    assert(transfer_calls == 1 && transfer.x == 8 && transfer.y == 5);
    assert(transfer.source.x == 0 && transfer.source.y == 0);
    assert(transfer.source.width == 11 && transfer.source.height == 8);
    source.x = 312;
    source.y = 196;
    assert(!graphics_transfer(&canvas, &source, at, VIDEO_COPY));
    assert(transfer_calls == 2 && transfer.x == 7 && transfer.y == 5);
    assert(transfer.source.x == 317 && transfer.source.y == 198);
    assert(transfer.source.width == 3 && transfer.source.height == 2);
    graphics_origin(&canvas, (struct graphics_point){INT16_MIN, INT16_MAX});
    source.x = INT16_MIN;
    source.y = INT16_MAX;
    assert(!graphics_transfer(&canvas, &source, at, VIDEO_COPY) && transfer_calls == 2);
    assert(graphics_transfer(&canvas, &source, at, (enum video_mix) - 1) < 0 && errno == EINVAL);
}

/** @brief Run host checks without a VGA device. */
int main(void) {
    check_lines();
    check_bitmaps();
    check_text();
    check_polygons();
    check_transfer();
    check_curves();
    puts("Clipped lines and curves, polygons, bitmaps, screen transfers and text passed.");
    return 0;
}
