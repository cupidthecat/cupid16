/**
 * @file bounds.h
 * @brief Calculate screen bounds for drawing, moving and sizing windows.
 */
#ifndef CUPID16_DESKTOP_WINDOW_BOUNDS_H
#define CUPID16_DESKTOP_WINDOW_BOUNDS_H

#include <sys/video.h>

/** @brief Edges of the work area with exclusive right and bottom coordinates. */
enum window_limits {
    WINDOW_LEFT = 4,
    WINDOW_TOP = 32,
    WINDOW_RIGHT = 636,
    WINDOW_BOTTOM = 472,
};

/** @brief Edges held during a resize. Zero moves the entire window. */
enum resize_edge { EDGE_LEFT = 1, EDGE_RIGHT = 2, EDGE_TOP = 4, EDGE_BOTTOM = 8 };

/**
 * @brief Keep a coordinate within its inclusive limits.
 * @param[in] value Proposed coordinate or extent.
 * @param[in] low Smallest allowed value.
 * @param[in] high Largest allowed value, at least low.
 * @return Nearest allowed value.
 */
int16_t clamp(int16_t value, int16_t low, int16_t high);

/**
 * @brief Find the smallest rectangle containing two screen areas.
 * @param[in] a First area.
 * @param[in] b Second area.
 * @return Combined bounds.
 */
struct video_rect enclosing(struct video_rect a, struct video_rect b);

/**
 * @brief Find the visible overlap of two rectangles.
 * @param[in] a First area.
 * @param[in] b Second area.
 * @param[out] result Receives the overlap when the areas intersect.
 * @return One for a nonempty intersection or zero otherwise.
 */
int intersect(struct video_rect a, struct video_rect b, struct video_rect *result);

/**
 * @brief Compare the position and size of two rectangles.
 * @param[in] a First rectangle.
 * @param[in] b Second rectangle.
 * @return Nonzero when all four coordinates match.
 */
int same_bounds(struct video_rect a, struct video_rect b);

/**
 * @brief Split the area outside an already clipped rectangle into disjoint strips.
 * @param[in] outer Rectangle to cover.
 * @param[in] inner Rectangle contained in outer.
 * @param[out] strips Top, bottom, left and right strips. Empty strips have a zero extent.
 */
void outside_bounds(struct video_rect outer, struct video_rect inner, struct video_rect strips[4]);

/**
 * @brief Return the damage strips used by a one-pixel window outline.
 * @param[in] area Proposed bounds of a captured window, at least three pixels on each side.
 * @param[out] strips The four edges in screen coordinates.
 */
void outline_strips(struct video_rect area, struct video_rect strips[4]);

/**
 * @brief Fit a window within the desktop work area.
 * @param[in] next Requested screen bounds.
 * @param[in] minimum Smallest usable window width and height.
 * @return Window bounds after constraining size and position.
 */
struct video_rect bound_window(struct video_rect next, struct video_rect minimum);

/**
 * @brief Move a window or size it while keeping the opposite edges fixed.
 * @param[in] next Starting bounds within the work area.
 * @param[in] minimum Smallest usable window width and height.
 * @param[in] edges Edges to resize, or zero to move the window.
 * @param[in] dx Horizontal displacement in screen pixels.
 * @param[in] dy Vertical displacement in screen pixels.
 * @return Proposed bounds within the work area.
 */
struct video_rect window_offset(struct video_rect next, struct video_rect minimum, uint8_t edges,
                                int16_t dx, int16_t dy);

/**
 * @brief Apply one arrow keystroke to a pending move or resize.
 * @param[in] area Current preview bounds.
 * @param[in] minimum Smallest usable window width and height.
 * @param[in,out] edges Edges selected so far, initially zero.
 * @param[in] sizing Nonzero to select and adjust edges.
 * @param[in] step Ordinary arrow displacement in pixels, either one or ten.
 * @param[in] scan BIOS navigation scan code. Ctrl+arrow always moves one pixel.
 * @return Adjusted bounds, or the same area for an unrecognized key.
 */
struct video_rect window_key_step(struct video_rect area, struct video_rect minimum, uint8_t *edges,
                                  int sizing, int16_t step, uint8_t scan);
#endif
