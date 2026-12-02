/**
 * @file graphics.c
 * @brief Canvas state and rectangular clipping shared by the native renderer.
 */
#include "graphics_internal.h"
#include <errno.h>

uint16_t graphics_colors(uint16_t mode) {
    if (mode == VIDEO_PLANAR)
        return 16;
    return mode == VIDEO_INDEXED ? 256 : 0;
}

int graphics_invalid(void) {
    errno = EINVAL;
    return -1;
}

int graphics_buffer(const void *bytes, uint16_t count) {
    return !count || (bytes && (uint32_t)count - 1u <= UINTPTR_MAX - (uintptr_t)bytes);
}

/** @brief Return the complete screen rectangle for a validated mode. */
static struct video_rect screen_bounds(uint16_t mode) {
    return mode == VIDEO_PLANAR ? (struct video_rect){0, 0, 640, 480}
                                : (struct video_rect){0, 0, 320, 200};
}

int graphics_visible(const struct video_rect *clip, int32_t left, int32_t top, uint16_t width,
                     uint16_t height, struct video_rect *visible) {
    int32_t right = left + width, bottom = top + height;
    int16_t clip_right = clip->x + clip->width, clip_bottom = clip->y + clip->height;

    if (left < clip->x)
        left = clip->x;
    if (top < clip->y)
        top = clip->y;
    if (right > clip_right)
        right = clip_right;
    if (bottom > clip_bottom)
        bottom = clip_bottom;
    if (left >= right || top >= bottom) {
        *visible = (struct video_rect){0};
        return 0;
    }
    *visible = (struct video_rect){(int16_t)left, (int16_t)top, (int16_t)(right - left),
                                   (int16_t)(bottom - top)};
    return 1;
}

int graphics_init(struct graphics_canvas *canvas, uint16_t mode) {
    if (!canvas || !graphics_colors(mode))
        return graphics_invalid();
    canvas->clip = screen_bounds(mode);
    canvas->origin = (struct graphics_point){0, 0};
    canvas->mode = mode;
    return 0;
}

void graphics_origin(struct graphics_canvas *canvas, struct graphics_point origin) {
    canvas->origin = origin;
}

int graphics_clip(struct graphics_canvas *canvas, const struct video_rect *area) {
    struct video_rect screen;
    if (!canvas || !graphics_colors(canvas->mode) ||
        (area && (area->width < 0 || area->height < 0)))
        return graphics_invalid();
    screen = screen_bounds(canvas->mode);
    if (area)
        graphics_visible(&screen, area->x, area->y, area->width, area->height, &canvas->clip);
    else
        canvas->clip = screen;
    return 0;
}

int graphics_fill(const struct graphics_canvas *canvas, const struct video_rect *area,
                  uint16_t color) {
    struct video_rect visible;
    if (!canvas || !area || color >= graphics_colors(canvas->mode) || area->width < 0 ||
        area->height < 0)
        return graphics_invalid();
    if (!graphics_visible(&canvas->clip, (int32_t)canvas->origin.x + area->x,
                          (int32_t)canvas->origin.y + area->y, area->width, area->height, &visible))
        return 0;
    return video_fill(&visible, color);
}

int graphics_transfer(const struct graphics_canvas *canvas, const struct video_rect *source,
                      struct graphics_point at, enum video_mix mix) {
    struct video_rect screen, readable, visible;
    struct video_transfer area;
    int32_t sx, sy, dx, dy;
    if (!canvas || !source || !graphics_colors(canvas->mode) || (unsigned)mix > VIDEO_XOR ||
        source->width < 0 || source->height < 0)
        return graphics_invalid();
    screen = screen_bounds(canvas->mode);
    sx = (int32_t)canvas->origin.x + source->x;
    sy = (int32_t)canvas->origin.y + source->y;
    if (!graphics_visible(&screen, sx, sy, source->width, source->height, &readable))
        return 0;
    dx = (int32_t)canvas->origin.x + at.x + (readable.x - sx);
    dy = (int32_t)canvas->origin.y + at.y + (readable.y - sy);
    if (!graphics_visible(&canvas->clip, dx, dy, readable.width, readable.height, &visible))
        return 0;
    area.source = (struct video_rect){readable.x + (visible.x - dx), readable.y + (visible.y - dy),
                                      visible.width, visible.height};
    area.x = visible.x;
    area.y = visible.y;
    return video_transfer(&area, mix);
}
