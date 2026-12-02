/**
 * @file graphics.h
 * @brief Clipped drawing in a window or the entire native display.
 */
#ifndef CUPID16_GRAPHICS_H
#define CUPID16_GRAPHICS_H

#include <sys/video.h>

/** @brief A point in coordinates relative to a drawing context's origin. */
struct graphics_point {
    int16_t x; ///< Column.
    int16_t y; ///< Row.
};

/** @brief State for drawing to a screen area. Initialize it before use. */
struct graphics_canvas {
    struct video_rect clip;       ///< Visible area in screen coordinates.
    struct graphics_point origin; ///< Screen location of the local coordinate (0, 0).
    uint16_t mode;                ///< Display mode used for this canvas.
};

/** @brief Byte-indexed bitmap with an optional transparent palette index. */
struct graphics_image {
    const uint8_t *pixels; ///< First pixel in the top row.
    uint16_t bytes;        ///< Number of bytes available at pixels.
    uint16_t width;        ///< Pixels in a row.
    uint16_t height;       ///< Number of rows.
    uint16_t stride;       ///< Byte distance from one row to the next.
    int16_t transparent;   ///< Palette index to skip, or -1 for opaque drawing.
};

/** @brief Fixed-cell bitmap font with one byte for each scanline of a glyph. */
struct graphics_font {
    const uint8_t *rows;  ///< Glyph rows in codepoint order, most significant bit at the left.
    uint16_t bytes;       ///< Number of bytes available at rows.
    uint8_t width;        ///< Ink width from one to eight pixels.
    uint8_t height;       ///< Ink height from one to 32 pixels.
    uint8_t advance;      ///< Distance between characters, at least width.
    uint8_t line_advance; ///< Distance between lines, at least height.
    uint8_t first;        ///< First supported byte.
    uint8_t last;         ///< Last supported byte.
    uint8_t replacement;  ///< Glyph for an unsupported byte.
};

/** @brief Dimensions of a measured sequence of text cells. */
struct graphics_extent {
    uint32_t width;  ///< Advance of the widest line in pixels.
    uint32_t height; ///< Number of lines times the line advance, in pixels.
};

/** @brief Cupid16's five-by-seven font for the printable ASCII range. */
extern const struct graphics_font graphics_default_font;

/**
 * @brief Initialize a canvas covering an entire display mode.
 *
 * Acquire the corresponding mode with video_mode before drawing. Canvases
 * may be copied by value to draw with different origins or clipping.
 *
 * @param[out] canvas Object to initialize.
 * @param[in] mode VIDEO_PLANAR or VIDEO_INDEXED.
 * @return Zero on success or -1 with errno set.
 */
int graphics_init(struct graphics_canvas *canvas, uint16_t mode);

/**
 * @brief Set the screen location of the drawing origin.
 *
 * @param[in,out] canvas Initialized drawing context.
 * @param[in] origin Screen location of local coordinate (0, 0).
 */
void graphics_origin(struct graphics_canvas *canvas, struct graphics_point origin);

/**
 * @brief Restrict an initialized canvas to a screen rectangle.
 *
 * The rectangle is intersected with the display. A null rectangle resets
 * the clip to the full display. Clipping does not change the origin.
 *
 * @param[in,out] canvas Initialized drawing context.
 * @param[in] area Screen rectangle or null.
 * @return Zero on success or -1 with errno set.
 */
int graphics_clip(struct graphics_canvas *canvas, const struct video_rect *area);

/**
 * @brief Fill the visible part of a local rectangle with one palette index.
 *
 * @param[in] canvas Initialized drawing context for the active display.
 * @param[in] area Rectangle in local coordinates.
 * @param[in] color Palette index in the active mode.
 * @return Zero on success or -1 with errno set.
 */
int graphics_fill(const struct graphics_canvas *canvas, const struct video_rect *area,
                  uint16_t color);

/**
 * @brief Rasterize a clipped line, including each visible endpoint.
 *
 * Swapping the endpoints produces the same pixels.
 *
 * @param[in] canvas Initialized drawing context for the active display.
 * @param[in] first First point in local coordinates.
 * @param[in] last Last point in local coordinates.
 * @param[in] color Palette index in the active mode.
 * @return Zero on success or -1 with errno set.
 */
int graphics_line(const struct graphics_canvas *canvas, struct graphics_point first,
                  struct graphics_point last, uint16_t color);

/**
 * @brief Copy or combine screen pixels between two local rectangles.
 *
 * Clip the source to the screen and the destination to the canvas. Clipping
 * preserves the displacement between matching pixels. Overlap is allowed.
 *
 * @param[in] canvas Initialized canvas for the active display.
 * @param[in] source Source rectangle in local coordinates.
 * @param[in] at Local position of the destination's upper-left corner.
 * @param[in] mix Bitwise operation on palette indices.
 * @return Zero on success or -1 with errno set.
 */
int graphics_transfer(const struct graphics_canvas *canvas, const struct video_rect *source,
                      struct graphics_point at, enum video_mix mix);

/**
 * @brief Draw a cubic Bezier curve clipped to the canvas.
 * @param[in] canvas Initialized canvas for the active display.
 * @param[in] points Start, two control points and end in local coordinates.
 * @param[in] color Palette index in the active mode.
 * @return Zero on success or -1 with errno set.
 */
int graphics_curve(const struct graphics_canvas *canvas, const struct graphics_point points[4],
                   uint16_t color);

/**
 * @brief Save visible pixels into a caller-owned, byte-indexed bitmap.
 *
 * Each destination row starts at the specified stride. Clipped pixels and
 * padding retain their previous values. The saved bitmap can be drawn with
 * graphics_blit() after the window contents change.
 *
 * @param[in] canvas Initialized canvas for the active display.
 * @param[in] area Local rectangle to capture.
 * @param[out] pixels Near buffer for the unclipped rectangle.
 * @param[in] stride Byte distance between consecutive rows.
 * @param[in] bytes Available buffer size.
 * @return Zero on success or -1 with errno set.
 */
int graphics_capture(const struct graphics_canvas *canvas, const struct video_rect *area,
                     uint8_t *pixels, uint16_t stride, uint16_t bytes);

/** @brief Rules for deciding which parts of a closed path to fill. */
enum graphics_fill_rule {
    GRAPHICS_EVEN_ODD, ///< Fill where a ray crosses an odd number of edges.
    GRAPHICS_NONZERO   ///< Fill where the signed crossing count is nonzero.
};

/**
 * @brief Draw the edges of a closed polygon, including the last edge back to the first point.
 *
 * One vertex draws a pixel and two draw a line. An empty path draws nothing.
 *
 * @param[in] canvas Initialized canvas for the active display.
 * @param[in] points Vertices in local coordinates, stored in one near buffer.
 * @param[in] count Number of vertices. The first vertex need not be repeated.
 * @param[in] color Palette index in the active mode.
 * @return Zero on success or -1 with errno set.
 */
int graphics_polygon(const struct graphics_canvas *canvas, const struct graphics_point *points,
                     uint16_t count, uint16_t color);

/**
 * @brief Fill a closed polygon, including concave and self-intersecting paths.
 *
 * Each integer row includes its left boundary and excludes its right boundary.
 * Edges contribute from their upper endpoint up to, but excluding, their lower
 * endpoint. Fewer than three vertices draw nothing.
 *
 * @param[in] canvas Initialized canvas for the active display.
 * @param[in] points Vertices in local coordinates, stored in one near buffer.
 * @param[in] count Number of vertices. The last vertex connects to the first.
 * @param[in] rule Rule for counting edge crossings.
 * @param[in] color Palette index in the active mode.
 * @return Zero on success or -1 with errno set. Scratch allocation can fail
 *     with ENOMEM before any drawing takes place.
 */
int graphics_fill_polygon(const struct graphics_canvas *canvas, const struct graphics_point *points,
                          uint16_t count, enum graphics_fill_rule rule, uint16_t color);

/**
 * @brief Copy visible bitmap pixels and leave transparent pixels untouched.
 *
 * A planar image may use indices 0 through 15 and its transparent index.
 * The bitmap and its row padding must fit in a single near buffer.
 *
 * @param[in] canvas Initialized drawing context for the active display.
 * @param[in] at Local position of the image's upper-left corner.
 * @param[in] image Source bitmap and storage bounds.
 * @return Zero on success or -1 with errno set.
 */
int graphics_blit(const struct graphics_canvas *canvas, struct graphics_point at,
                  const struct graphics_image *image);

/**
 * @brief Measure the cells in a byte string, with LF starting a new line.
 *
 * @param[in] font Fixed-cell font and its glyph bounds.
 * @param[in] text Source bytes, which need no trailing NUL.
 * @param[in] length Number of bytes to measure.
 * @param[out] size Width and height on success, both zero for empty text.
 * @return Zero on success or -1 with errno set.
 */
int graphics_measure_text(const struct graphics_font *font, const char *text, uint16_t length,
                          struct graphics_extent *size);

/**
 * @brief Draw clipped glyphs without changing the background pixels.
 *
 * LF returns to the starting column on the next line. Unsupported bytes use
 * the font's replacement glyph.
 *
 * @param[in] canvas Initialized drawing context for the active display.
 * @param[in] font Fixed-cell font.
 * @param[in] at Local position of the first text cell.
 * @param[in] text Source bytes, which need no trailing NUL.
 * @param[in] length Number of bytes to draw.
 * @param[in] color Palette index used for the glyphs.
 * @return Zero on success or -1 with errno set.
 */
int graphics_text(const struct graphics_canvas *canvas, const struct graphics_font *font,
                  struct graphics_point at, const char *text, uint16_t length, uint16_t color);

#endif
