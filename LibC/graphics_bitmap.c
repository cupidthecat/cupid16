/**
 * @file graphics_bitmap.c
 * @brief Clipped byte-indexed bitmap transfers with optional transparency.
 */
#include "graphics_internal.h"

/** @brief Draw a row with one VGA transfer per opaque span. */
static int indexed_row(struct video_row row, const uint8_t *pixels, int16_t transparent) {
    uint16_t i = 0;
    if (transparent < 0)
        return video_write_row(&row, pixels);

    while (i < row.count) {
        uint16_t first;
        struct video_row span;

        while (i < row.count && pixels[i] == transparent)
            ++i;
        first = i;
        while (i < row.count && pixels[i] != transparent)
            ++i;
        if (first == i)
            break;
        span = (struct video_row){row.x + first, row.y, i - first};
        if (video_write_row(&span, pixels + first) < 0)
            return -1;
    }
    return 0;
}

int graphics_capture(const struct graphics_canvas *canvas, const struct video_rect *area,
                     uint8_t *pixels, uint16_t stride, uint16_t bytes) {
    struct video_rect visible;
    if (!canvas || !graphics_colors(canvas->mode) || !area || area->width < 0 || area->height < 0 ||
        (uint16_t)area->width > stride)
        return graphics_invalid();
    if (!area->width || !area->height)
        return 0;
    uint32_t length = (uint32_t)(area->height - 1u) * stride + area->width;
    if (length > bytes || !graphics_buffer(pixels, (uint16_t)length))
        return graphics_invalid();

    int32_t left = (int32_t)canvas->origin.x + area->x, top = (int32_t)canvas->origin.y + area->y;
    if (!graphics_visible(&canvas->clip, left, top, area->width, area->height, &visible))
        return 0;
    for (int16_t i = 0; i < visible.height; ++i) {
        struct video_row row = {visible.x, visible.y + i, visible.width};
        uint16_t offset = (uint16_t)(row.y - top) * stride + (uint16_t)(row.x - left);
        if (video_read_row(&row, pixels + offset) < 0)
            return -1;
    }
    return 0;
}

/** @brief Render same-color runs through the planar mask path. */
static int planar_row(struct video_row row, const uint8_t *pixels, int16_t transparent) {
    uint16_t first = 0;
    while (first < row.count) {
        uint8_t color = pixels[first];
        uint16_t end = first + 1u;
        struct video_rect span;
        while (end < row.count && pixels[end] == color)
            ++end;
        span = (struct video_rect){row.x + first, row.y, end - first, 1};
        if (color != transparent && video_fill(&span, color) < 0)
            return -1;
        first = end;
    }
    return 0;
}

/** @brief Reject a visible out-of-range index before drawing any planar rows. */
static int valid_planar(const uint8_t *row, uint16_t stride, const struct video_rect *visible,
                        int16_t transparent) {
    uint16_t y, x;
    for (y = 0; y < (uint16_t)visible->height; ++y) {
        for (x = 0; x < (uint16_t)visible->width; ++x) {
            if (row[x] >= 16u && row[x] != transparent)
                return 0;
        }
        if (y + 1u < (uint16_t)visible->height)
            row += stride;
    }
    return 1;
}

int graphics_blit(const struct graphics_canvas *canvas, struct graphics_point at,
                  const struct graphics_image *image) {
    struct video_rect visible;
    int32_t left, top;
    uint32_t length;
    uint16_t y;
    const uint8_t *pixels;
    int (*draw)(struct video_row, const uint8_t *, int16_t);

    if (!canvas || !image || !graphics_colors(canvas->mode) || image->stride < image->width ||
        image->transparent < -1 || image->transparent > 255)
        return graphics_invalid();
    if (!image->width || !image->height)
        return 0;
    length = (uint32_t)(image->height - 1u) * image->stride + image->width;
    if (length > image->bytes || !graphics_buffer(image->pixels, (uint16_t)length))
        return graphics_invalid();

    left = (int32_t)canvas->origin.x + at.x;
    top = (int32_t)canvas->origin.y + at.y;
    if (!graphics_visible(&canvas->clip, left, top, image->width, image->height, &visible))
        return 0;

    // The validated near buffer is large enough for every source offset.
    pixels =
        image->pixels + (uint16_t)(visible.y - top) * image->stride + (uint16_t)(visible.x - left);
    if (canvas->mode == VIDEO_PLANAR &&
        !valid_planar(pixels, image->stride, &visible, image->transparent))
        return graphics_invalid();
    draw = canvas->mode == VIDEO_PLANAR ? planar_row : indexed_row;
    for (y = 0; y < (uint16_t)visible.height; ++y) {
        struct video_row row = {visible.x, visible.y + y, visible.width};
        if (draw(row, pixels, image->transparent) < 0)
            return -1;
        if (y + 1u < (uint16_t)visible.height)
            pixels += image->stride;
    }
    return 0;
}
