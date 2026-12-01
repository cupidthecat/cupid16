/**
 * @file utime.h
 * @brief Set file timestamps by pathname.
 */
#ifndef CUPID16_UTIME_H
#define CUPID16_UTIME_H

#include <sys/types.h>

/** @brief Timestamp pair supplied to utime. */
struct utimbuf {
    time_t actime;  ///< Requested access time in UTC seconds since 1970.
    time_t modtime; ///< Requested modification time in UTC seconds since 1970.
};

/**
 * @brief Set file times, following the final symbolic link.
 *
 * @param[in] path NUL-terminated pathname.
 * @param[in] times Timestamps to set, or null for the current time.
 * The MINIX V1 driver stores modtime in its single timestamp field.
 * @return Zero on success, or -1 with errno set.
 */
int utime(const char *path, const struct utimbuf *times);
#endif
