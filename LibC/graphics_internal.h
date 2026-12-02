/**
 * @file graphics_internal.h
 * @brief Shared bounds and error handling for the drawing primitives.
 */
#ifndef CUPID16_GRAPHICS_INTERNAL_H
#define CUPID16_GRAPHICS_INTERNAL_H

#include <graphics.h>

/** @brief Return the number of palette indices in a supported mode, or zero. */
uint16_t graphics_colors(uint16_t mode);
/** @brief Set EINVAL and return -1 for an invalid drawing argument. */
int graphics_invalid(void);
/** @brief Accept empty buffers or nonempty ranges within one near segment. */
int graphics_buffer(const void *bytes, uint16_t count);
/** @brief Intersect a screen rectangle with a translated drawable extent. */
int graphics_visible(const struct video_rect *clip, int32_t left, int32_t top, uint16_t width,
                     uint16_t height, struct video_rect *visible);

/**
 * @brief Divide a 32-bit phase by a nonzero 16-bit step count.
 * @param[in] phase Accumulated distance whose quotient fits in 16 bits.
 * @param[in] divisor Step count.
 * @param[out] remainder Unused fraction in units of the divisor.
 * @return Whole steps.
 */
static inline uint16_t graphics_divide_phase(uint32_t phase, uint16_t divisor,
                                             uint16_t *remainder) {
#ifdef __ia16__
    uint16_t quotient = (uint16_t)phase;
    uint16_t rest = (uint16_t)(phase >> 16);
    __asm__ volatile("divw %2" : "+a"(quotient), "+d"(rest) : "rm"(divisor) : "cc");
    *remainder = rest;
    return quotient;
#else
    *remainder = phase % divisor;
    return phase / divisor;
#endif
}

#endif
