/**
 * @file graphics_sprite.c
 * @brief Validate, pack and draw C16I icon and pointer payloads.
 */
#include <errno.h>
#include <graphics_sprite.h>
#include <string.h>
#include <sys/resource.h>

/**
 * @brief Check the dimensions, graphic kind and logical anchor.
 *
 * @param[in] kind Sprite type from the image header.
 * @param[in] width Width in pixels.
 * @param[in] height Height in pixels.
 * @param[in] x Hotspot column.
 * @param[in] y Hotspot row.
 * @return Nonzero if the header geometry is valid.
 */
static int valid(unsigned kind, unsigned width, unsigned height, unsigned x, unsigned y) {
    return width && width <= SPRITE_LIMIT && height && height <= SPRITE_LIMIT &&
           ((kind == SPRITE_ICON && !x && !y) ||
            (kind == SPRITE_POINTER && x < width && y < height));
}

/**
 * @brief Report a malformed image.
 *
 * @return -1 with errno set to EINVAL.
 */
static int invalid(void) {
    errno = EINVAL;
    return -1;
}

int graphics_sprite_decode(struct graphics_sprite *sprite, const uint8_t *data, uint16_t bytes) {
    if (!sprite || !data || bytes < SPRITE_HEADER_BYTES || memcmp(data, "C16I", 4) ||
        data[4] != 1 || data[10] || data[11] || !valid(data[5], data[6], data[7], data[8], data[9]))
        return invalid();

    unsigned count = (unsigned)data[6] * data[7];
    unsigned color_bytes = (count + 1u) / 2u;
    unsigned mask_bytes = (count + 7u) / 8u;
    if (bytes != SPRITE_HEADER_BYTES + color_bytes + mask_bytes)
        return invalid();
    const uint8_t *colors = data + SPRITE_HEADER_BYTES;
    const uint8_t *mask = colors + color_bytes;
    unsigned tail = count % 8u;
    if (((count & 1u) && (colors[color_bytes - 1u] & 15u)) ||
        (tail && (mask[mask_bytes - 1u] & (255u >> tail))))
        return invalid();

    sprite->kind = data[5];
    sprite->width = data[6];
    sprite->height = data[7];
    sprite->hot_x = data[8];
    sprite->hot_y = data[9];
    for (unsigned i = 0; i < count; ++i) {
        sprite->colors[i] = (colors[i / 2u] >> ((i & 1u) ? 0 : 4)) & 15u;
        sprite->mask[i] = (mask[i / 8u] >> (7u - i % 8u)) & 1u;
    }
    return 0;
}

int graphics_sprite_encode(const struct graphics_sprite *sprite, uint8_t *data, uint16_t capacity) {
    if (!sprite || !data ||
        !valid(sprite->kind, sprite->width, sprite->height, sprite->hot_x, sprite->hot_y))
        return invalid();
    unsigned count = (unsigned)sprite->width * sprite->height;
    unsigned color_bytes = (count + 1u) / 2u;
    unsigned bytes = SPRITE_HEADER_BYTES + color_bytes + (count + 7u) / 8u;
    if (capacity < bytes) {
        errno = ERANGE;
        return -1;
    }
    for (unsigned i = 0; i < count; ++i)
        if (sprite->colors[i] > 15 || sprite->mask[i] > 1)
            return invalid();

    memset(data, 0, bytes);
    memcpy(data, "C16I", 4);
    data[4] = 1;
    data[5] = sprite->kind;
    data[6] = sprite->width;
    data[7] = sprite->height;
    data[8] = sprite->hot_x;
    data[9] = sprite->hot_y;
    uint8_t *colors = data + SPRITE_HEADER_BYTES;
    uint8_t *mask = colors + color_bytes;
    for (unsigned i = 0; i < count; ++i) {
        colors[i / 2u] |= sprite->colors[i] << ((i & 1u) ? 0 : 4);
        mask[i / 8u] |= sprite->mask[i] << (7u - i % 8u);
    }
    return bytes;
}

int graphics_sprite_load(struct graphics_sprite *sprite, const char *path, uint16_t id) {
    if (!sprite)
        return invalid();
    struct resource_info info;
    int handle = resource_open(path, id, &info);
    if (handle < 0)
        return -1;
    uint8_t expected = info.kind == RESOURCE_POINTER ? SPRITE_POINTER : SPRITE_ICON;
    struct resource_view view;
    uint8_t data[SPRITE_FILE_BYTES];
    int result = -1;
    if ((info.kind != RESOURCE_ICON && info.kind != RESOURCE_POINTER) ||
        info.bytes < SPRITE_HEADER_BYTES || info.bytes > sizeof data) {
        errno = EINVAL;
    } else if (resource_lock(handle, &view) == 0) {
        if (view.bytes == info.bytes)
            result = resource_copy(&view, 0, data, view.bytes);
        else
            errno = EINVAL;
        int error = errno;
        if (resource_unlock(handle) < 0)
            result = -1;
        else if (result < 0)
            errno = error;
    }
    int error = errno;
    if (resource_close(handle) < 0)
        return -1;
    if (result < 0) {
        errno = error;
        return -1;
    }
    return data[5] == expected ? graphics_sprite_decode(sprite, data, info.bytes) : invalid();
}

int graphics_sprite_draw(const struct graphics_canvas *canvas, struct graphics_point anchor,
                         const struct graphics_sprite *sprite) {
    if (!canvas || !sprite ||
        !valid(sprite->kind, sprite->width, sprite->height, sprite->hot_x, sprite->hot_y))
        return invalid();
    int32_t x = (int32_t)canvas->origin.x + anchor.x - sprite->hot_x;
    int32_t y = (int32_t)canvas->origin.y + anchor.y - sprite->hot_y;
    if (x < INT16_MIN || x > INT16_MAX || y < INT16_MIN || y > INT16_MAX)
        return 0;
    uint8_t pixels[SPRITE_PIXELS];
    unsigned count = (unsigned)sprite->width * sprite->height;
    for (unsigned i = 0; i < count; ++i) {
        if (sprite->colors[i] > 15 || sprite->mask[i] > 1)
            return invalid();
        pixels[i] = sprite->mask[i] ? sprite->colors[i] : 255u;
    }
    struct graphics_canvas screen = *canvas;
    graphics_origin(&screen, (struct graphics_point){0, 0});
    const struct graphics_image image = {pixels,         count,         sprite->width,
                                         sprite->height, sprite->width, 255};
    return graphics_blit(&screen, (struct graphics_point){x, y}, &image);
}
