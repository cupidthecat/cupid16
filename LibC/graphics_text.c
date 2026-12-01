/**
 * @file graphics_text.c
 * @brief Measure fixed-width text and draw clipped rows from a glyph resource.
 */
#include "graphics_internal.h"

/** @brief Check the glyph range, its storage and the font's cell metrics. */
static int valid_font(const struct graphics_font *font) {
    uint16_t needed;
    if (!font || !font->width || font->width > 8 || !font->height || font->height > 32 ||
        font->width > font->advance || font->height > font->line_advance ||
        font->first > font->replacement || font->replacement > font->last)
        return 0;
    needed = (font->last - font->first + 1u) * font->height;
    return needed <= font->bytes && graphics_buffer(font->rows, needed);
}

int graphics_measure_text(const struct graphics_font *font, const char *text, uint16_t length,
                          struct graphics_extent *size) {
    uint32_t width = 0;
    uint16_t i;
    if (!size || !valid_font(font) || !graphics_buffer(text, length))
        return graphics_invalid();
    *size = (struct graphics_extent){0, length ? font->line_advance : 0};
    for (i = 0; i < length; ++i) {
        if (text[i] == '\n') {
            if (width > size->width)
                size->width = width;
            size->height += font->line_advance;
            width = 0;
        } else {
            width += font->advance;
        }
    }
    if (width > size->width)
        size->width = width;
    return 0;
}

/** @brief Draw the visible ink ranges of one glyph scanline. */
static int glyph_row(int16_t x, int16_t y, int16_t width, uint8_t bits, uint8_t mask,
                     uint16_t color) {
    int16_t column = 0;
    while (column < width) {
        int16_t first;
        while (column < width && !(bits & mask)) {
            mask >>= 1;
            ++column;
        }
        first = column;
        while (column < width && (bits & mask)) {
            mask >>= 1;
            ++column;
        }
        if (first != column) {
            struct video_rect run = {x + first, y, column - first, 1};
            if (video_fill(&run, color) < 0)
                return -1;
        }
    }
    return 0;
}

/** @brief Clip one glyph and translate the visible rectangle into its row table. */
static int draw_glyph(const struct graphics_canvas *canvas, const struct graphics_font *font,
                      int32_t x, int32_t y, uint8_t byte, uint16_t color) {
    struct video_rect visible;
    const uint8_t *row;
    uint8_t mask;
    int16_t i;
    if (!graphics_visible(&canvas->clip, x, y, font->width, font->height, &visible))
        return 0;
    if (byte < font->first || byte > font->last)
        byte = font->replacement;
    row = font->rows + (uint16_t)(byte - font->first) * font->height + (uint16_t)(visible.y - y);
    mask = 0x80u >> (uint16_t)(visible.x - x);
    for (i = 0; i < visible.height; ++i)
        if (glyph_row(visible.x, visible.y + i, visible.width, row[i], mask, color) < 0)
            return -1;
    return 0;
}

int graphics_text(const struct graphics_canvas *canvas, const struct graphics_font *font,
                  struct graphics_point at, const char *text, uint16_t length, uint16_t color) {
    int32_t line_start, x, y;
    int16_t bottom;
    uint16_t i;
    if (!canvas || color >= graphics_colors(canvas->mode) || !valid_font(font) ||
        !graphics_buffer(text, length))
        return graphics_invalid();
    line_start = (int32_t)canvas->origin.x + at.x;
    x = line_start;
    y = (int32_t)canvas->origin.y + at.y;
    bottom = canvas->clip.y + canvas->clip.height;
    for (i = 0; i < length && y < bottom; ++i) {
        if (text[i] == '\n') {
            y += font->line_advance;
            x = line_start;
        } else {
            if (draw_glyph(canvas, font, x, y, (uint8_t)text[i], color) < 0)
                return -1;
            x += font->advance;
        }
    }
    return 0;
}
