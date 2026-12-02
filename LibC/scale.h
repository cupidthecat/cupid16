/**
 * @file scale.h
 * @brief Divide a wide product without a compiler runtime on the 286 target.
 */
#ifndef CUPID16_SCALE_H
#define CUPID16_SCALE_H

#include <stdint.h>

/**
 * @brief Divide a 32-bit numerator by a nonzero 16-bit divisor.
 * @param[in] numerator Value whose quotient fits in 16 bits.
 * @param[in] divisor Nonzero denominator.
 * @param[out] remainder Optional remainder.
 * @return The whole quotient.
 */
static inline uint16_t divide_u32_u16(uint32_t numerator, uint16_t divisor, uint16_t *remainder) {
#ifdef __ia16__
    uint16_t quotient = (uint16_t)numerator;
    uint16_t rest = (uint16_t)(numerator >> 16);
    __asm__ volatile("divw %2" : "+a"(quotient), "+d"(rest) : "rm"(divisor) : "cc");
    if (remainder)
        *remainder = rest;
    return quotient;
#else
    if (remainder)
        *remainder = numerator % divisor;
    return numerator / divisor;
#endif
}

#endif
