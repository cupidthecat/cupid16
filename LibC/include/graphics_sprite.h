/**
 * @file graphics_sprite.h
 * @brief Editable planar icons and pointers with independent masks.
 */
#ifndef CUPID16_GRAPHICS_SPRITE_H
#define CUPID16_GRAPHICS_SPRITE_H

#include <graphics.h>

#define SPRITE_LIMIT 32u                            ///< Maximum width or height in pixels.
#define SPRITE_PIXELS (SPRITE_LIMIT * SPRITE_LIMIT) ///< Maximum pixels in either plane.
#define SPRITE_HEADER_BYTES 12u                     ///< Byte offset of the packed color plane.
/** @brief Maximum encoded size, including the header and both planes. */
#define SPRITE_FILE_BYTES (SPRITE_HEADER_BYTES + SPRITE_PIXELS / 2u + SPRITE_PIXELS / 8u)

/** @brief Graphic types stored in a C16I file. */
enum sprite_kind {
    SPRITE_ICON = 1, ///< Position using the upper-left pixel.
    SPRITE_POINTER   ///< Position using the specified hotspot.
};

/** @brief Editable pixel and mask planes in row order. */
struct graphics_sprite {
    uint8_t kind;                  ///< A sprite_kind value.
    uint8_t width;                 ///< Width from 1 through SPRITE_LIMIT pixels.
    uint8_t height;                ///< Height from 1 through SPRITE_LIMIT pixels.
    uint8_t hot_x;                 ///< Hotspot column, or zero for an icon.
    uint8_t hot_y;                 ///< Hotspot row, or zero for an icon.
    uint8_t colors[SPRITE_PIXELS]; ///< VGA palette indices from 0 through 15.
    uint8_t mask[SPRITE_PIXELS];   ///< Zero hides the pixel and one shows it.
};

/**
 * @brief Decode one complete C16I payload.
 * @param[out] sprite Receives the decoded image on success.
 * @param[in] data Complete file or resource payload.
 * @param[in] bytes Length of data.
 * @return Zero or -1 with errno set.
 */
int graphics_sprite_decode(struct graphics_sprite *sprite, const uint8_t *data, uint16_t bytes);

/**
 * @brief Encode the image in the canonical C16I format.
 * @param[in] sprite Source image.
 * @param[out] data Receives the encoded bytes.
 * @param[in] capacity Size of the destination buffer.
 * @return Number of bytes written, or -1 with errno set.
 */
int graphics_sprite_encode(const struct graphics_sprite *sprite, uint8_t *data, uint16_t capacity);

/**
 * @brief Read an icon or pointer from a native resource bundle.
 * @param[out] sprite Receives the decoded image on success.
 * @param[in] path Bundle pathname.
 * @param[in] id Resource ID in that bundle.
 * @return Zero or -1 with errno set.
 */
int graphics_sprite_load(struct graphics_sprite *sprite, const char *path, uint16_t id);

/**
 * @brief Draw the image at its logical anchor, clipped to the canvas.
 * @param[in] canvas Initialized graphics canvas.
 * @param[in] anchor Upper-left corner for an icon or hotspot for a pointer.
 * @param[in] sprite Image to draw.
 * @return Zero or -1 with errno set.
 */
int graphics_sprite_draw(const struct graphics_canvas *canvas, struct graphics_point anchor,
                         const struct graphics_sprite *sprite);

#endif
