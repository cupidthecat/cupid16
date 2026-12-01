/**
 * @file video.h
 * @brief Native display modes and rectangle drawing.
 */
#ifndef CUPID16_SYS_VIDEO_H
#define CUPID16_SYS_VIDEO_H

#include <stdint.h>

/** @brief Modes available through the native display service. */
enum video_mode {
    VIDEO_RESTORE = 0, ///< Give up the display and restore the previous mode.
    VIDEO_PLANAR = 1,  ///< VGA 640 by 480 with 16 indexed colors.
    VIDEO_INDEXED = 2, ///< VGA 320 by 200 with 256 indexed colors.
};

/** @brief Signed pixel rectangle, with the right and lower edges excluded. */
struct video_rect {
    int16_t x;      ///< First column before clipping.
    int16_t y;      ///< First row before clipping.
    int16_t width;  ///< Number of columns.
    int16_t height; ///< Number of rows.
};

/**
 * @brief Acquire a VGA display, switch modes, or release it.
 *
 * Ownership stays with the process until it restores the display, exits
 * or successfully replaces its program. The console's 80×25 text page and
 * cursor are saved when it opens graphics and restored when it closes.
 * Terminal output still reaches COM1 during a graphics session.
 *
 * @param[in] mode Display mode or VIDEO_RESTORE.
 * @return Zero on success or -1 with errno set.
 */
int video_mode(uint16_t mode);

/**
 * @brief Fill the visible portion of a pixel rectangle with one palette index.
 *
 * @param[in] area Rectangle in the active mode's pixel coordinates.
 * @param[in] color Palette index in the active mode.
 * @return Zero on success or -1 with errno set.
 */
int video_fill(const struct video_rect *area, uint16_t color);

#endif
