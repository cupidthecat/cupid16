/**
 * @file types.h
 * @brief Defines the fixed-width integer types used in the native application ABI.
 */

#ifndef CUPID16_SYS_TYPES_H
#define CUPID16_SYS_TYPES_H

#include <stddef.h>
#include <stdint.h>

/**
 * @brief Signed byte count or error result from a transfer.
 */
typedef int16_t ssize_t;
/**
 * @brief Signed byte displacement or file position.
 */
typedef int32_t off_t;
/**
 * @brief Signed process identifier or wait selector.
 */
typedef int16_t pid_t;
/**
 * @brief File type and permission bits.
 */
typedef uint16_t mode_t;
/**
 * @brief Encoded device identifier.
 */
typedef uint16_t dev_t;
/**
 * @brief Inode number in the native directory and metadata ABI.
 */
typedef uint32_t ino_t;
/**
 * @brief Number of directory links to an inode.
 */
typedef uint16_t nlink_t;
/**
 * @brief Numeric owner identifier.
 */
typedef uint16_t uid_t;
/**
 * @brief Numeric group identifier.
 */
typedef uint16_t gid_t;
/**
 * @brief Seconds since the Unix epoch in a native timestamp.
 */
typedef uint32_t time_t;

#endif
