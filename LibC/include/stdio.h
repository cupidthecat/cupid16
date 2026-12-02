/**
 * @file stdio.h
 * @brief Declares native pathname rename operations.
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

/**
 * @brief Replace a name only while it still refers to an expected regular file.
 *
 * The kernel checks the destination and performs the rename in one syscall.
 *
 * @param[in] source NUL-terminated pathname of the replacement file.
 * @param[in] destination NUL-terminated pathname of the file to replace.
 * @param[in] current Open descriptor for the expected destination inode.
 * @return Zero on success or -1 with errno set. A missing or replaced
 *     destination yields EAGAIN.
 */
int rename_if_current(const char *source, const char *destination, int current);

#endif
