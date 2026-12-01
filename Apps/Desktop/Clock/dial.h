/**
 * @file dial.h
 * @brief Analog dial for the desktop UTC clock.
 */
#ifndef CUPID16_DESKTOP_DIAL_H
#define CUPID16_DESKTOP_DIAL_H

#include <graphics.h>
#include <time.h>

/**
 * @brief Draw a twelve-hour dial with hands for a UTC reading.
 *
 * @param[in] canvas Window canvas with the current damage clip.
 * @param[in] center Center of the dial in window coordinates.
 * @param[in] radius Face radius in pixels, from 1 to 64.
 * @param[in] parts Broken-down time to display.
 * @return Zero on success or -1 on a drawing error.
 */
int clock_draw_dial(const struct graphics_canvas *canvas, struct graphics_point center,
                    int16_t radius, const struct tm *parts);

#endif
