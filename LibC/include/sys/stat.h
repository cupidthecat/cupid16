/**
 * @file stat.h
 * @brief Declares filesystem calls that use file modes.
 */

#ifndef CUPID16_SYS_STAT_H
#define CUPID16_SYS_STAT_H

#include <sys/types.h>

/**
 * @brief Creates a directory with the supplied access bits.
 * @param[in] path Absolute path or a path relative to the working directory.
 * @param[in] mode Access bits for the new directory.
 * @return Zero on success, or -1 with errno set.
 * @retval 0 The directory was created.
 * @retval -1 The path is invalid, already exists, or cannot be written.
 */
int mkdir(const char *path, mode_t mode);

#endif
