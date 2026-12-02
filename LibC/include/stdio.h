/**
 * @file stdio.h
 * @brief Declares the native pathname rename operation.
 */

#ifndef CUPID16_STDIO_H
#define CUPID16_STDIO_H

/**
 * @brief Move a name on the mounted volume.
 *
 * An existing compatible destination is replaced. Open file descriptions
 * keep referring to their original inodes. A directory placed over another
 * directory requires an empty destination with no open or working references.
 * Paths on different volumes yield EXDEV.
 *
 * @param[in] source NUL-terminated old pathname.
 * @param[in] destination NUL-terminated new pathname.
 * @return Zero on success or -1 with errno set.
 */
int rename(const char *source, const char *destination);

/**
 * @brief Move a name on the mounted volume only if the destination is unused.
 *
 * @param[in] source NUL-terminated old pathname.
 * @param[in] destination NUL-terminated new pathname.
 * @return Zero on success or -1 with errno set. An existing destination yields EEXIST.
 */
int rename_noreplace(const char *source, const char *destination);

#endif
