/**
 * @file graphics_internal.h
 * @brief Shared bounds and error handling for the drawing primitives.
 */
#ifndef CUPID16_GRAPHICS_INTERNAL_H
#define CUPID16_GRAPHICS_INTERNAL_H

#include <graphics.h>
#include "scale.h"

/** @brief Return the number of palette indices in a supported mode, or zero. */
uint16_t graphics_colors(uint16_t mode);
/** @brief Set EINVAL and return -1 for an invalid drawing argument. */
int graphics_invalid(void);
/** @brief Accept empty buffers or nonempty ranges within one near segment. */
int graphics_buffer(const void *bytes, uint16_t count);
/** @brief Intersect a screen rectangle with a translated drawable extent. */
int graphics_visible(const struct video_rect *clip, int32_t left, int32_t top, uint16_t width,
                     uint16_t height, struct video_rect *visible);

#endif
