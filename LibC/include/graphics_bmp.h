/**
 * @file graphics_bmp.h
 * @brief Convert BMP images to and from editable planar sprites.
 */
#ifndef CUPID16_GRAPHICS_BMP_H
#define CUPID16_GRAPHICS_BMP_H

#include <document_filter.h>
#include <graphics_sprite.h>

/**
 * @brief Read and write a graphics_sprite through the document filter API.
 *
 * Imports uncompressed Windows BMPs as opaque icons using the nearest VGA
 * palette entries. Exports a 24-bit BMP with hidden pixels set to white.
 * Save the C16I source to retain its editable mask and pointer hotspot.
 */
extern const struct document_filter graphics_bmp_filter;

#endif
