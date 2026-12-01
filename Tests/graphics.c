/**
 * @file graphics.c
 * @brief Check native canvas geometry with an independent pixel renderer.
 */
#include <graphics.h>

#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>

#define WIDTH 23
#define HEIGHT 17

/** @brief Small framebuffer representing the test clip's surroundings. */
static uint8_t actual[HEIGHT][WIDTH];
/** @brief Pixels drawn by the independent line sampler. */
static uint8_t expected[HEIGHT][WIDTH];
/** @brief Number of device calls made for the current drawing. */
static unsigned fills, writes;

int video_fill(const struct video_rect *span, uint16_t color) {
    int x, y;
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

/** @brief Run host checks without a VGA device. */
int main(void) {
    check_lines();
    check_bitmaps();
    check_text();
    puts("Canvas line phase, clip translations and bitmap spans passed.");
    return 0;
}
