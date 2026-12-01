#ifndef CUPID16_STRING_H
#define CUPID16_STRING_H

#include <stddef.h>

/** Copy count bytes between disjoint memory regions and return destination. */
void *memcpy(void *restrict destination, const void *restrict source, size_t count);

/** Fill count bytes with the low byte of value and return destination. */
void *memset(void *destination, int value, size_t count);

#endif
