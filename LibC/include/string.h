/**
 * @file string.h
 * @brief Declares near-memory copy and fill operations.
 */

#ifndef CUPID16_STRING_H
#define CUPID16_STRING_H

#include <stddef.h>

/**
 * @brief Copy between disjoint near-memory ranges.
 *
 * @param[out] destination Writable range of at least count bytes.
 * @param[in] source Readable range of at least count bytes in the same data
 *     segment.
 * @param[in] count Byte count.
 * @return Original destination pointer.
 */
void *memcpy(void *restrict destination, const void *restrict source, size_t count);

/**
 * @brief Fill a near-memory range with a repeated byte.
 *
 * @param[out] destination Writable range of at least count bytes.
 * @param[in] value Value whose low byte is stored.
 * @param[in] count Byte count.
 * @return Original destination pointer.
 */
void *memset(void *destination, int value, size_t count);

#endif
