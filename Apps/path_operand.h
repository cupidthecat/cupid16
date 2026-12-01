/**
 * @file path_operand.h
 * @brief Build destination paths for commands that accept directory operands.
 */

#ifndef CUPID16_PATH_OPERAND_H
#define CUPID16_PATH_OPERAND_H

#include <unistd.h>

/**
 * @brief Append the last component of a source name to a destination directory.
 *
 * @param[in] source NUL-terminated path whose last component supplies the name.
 * @param[in] directory NUL-terminated directory pathname.
 * @param[out] path Storage for CUPID16_PATH_MAX plus one byte.
 * @return Nonzero when the combined path fits.
 */
static inline int destination_name(const char *source, const char *directory, char *path) {
    const char *end = source;
    const char *base;
    unsigned size = 0;

    while (*end != 0) {
        ++end;
    }
    while (end > source && end[-1] == '/') {
        --end;
    }
    for (base = end; base > source && base[-1] != '/'; --base) {
    }
    while (*directory != 0 && size < CUPID16_PATH_MAX) {
        path[size++] = *directory++;
    }
    if (*directory != 0 || size == CUPID16_PATH_MAX) {
        return 0;
    }
    if (size != 0 && path[size - 1u] != '/') {
        path[size++] = '/';
    }
    while (base != end && size < CUPID16_PATH_MAX) {
        path[size++] = *base++;
    }
    path[size] = 0;
    return base == end;
}

#endif
