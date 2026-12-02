/**
 * @file string.h
 * @brief Declares near-string and memory operations.
 */

#ifndef CUPID16_STRING_H
#define CUPID16_STRING_H

#include <stddef.h>

/**
 * @brief Count bytes before the terminating zero.
 * @param[in] text NUL-terminated string.
 * @return Length excluding the terminator.
 */
size_t strlen(const char *text);

/**
 * @brief Compare two terminated strings as unsigned bytes.
 * @param[in] left First string.
 * @param[in] right Second string.
 * @return Negative, zero or positive according to their order.
 */
int strcmp(const char *left, const char *right);

/**
 * @brief Find the first occurrence of a character, including the terminator.
 * @param[in] text NUL-terminated string.
 * @param[in] character Byte to find as a char.
 * @return Pointer to the matching byte, or null if absent.
 */
char *strchr(const char *text, int character);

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
 * @brief Compare two near-memory ranges as unsigned bytes.
 * @param[in] left First readable range.
 * @param[in] right Second readable range.
 * @param[in] count Number of bytes to compare in each range.
 * @return Negative, zero or positive according to the first difference.
 */
int memcmp(const void *left, const void *right, size_t count);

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
