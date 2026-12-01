/**
 * @file fcntl.h
 * @brief Defines native file open flags and the open interface.
 */

#ifndef CUPID16_FCNTL_H
#define CUPID16_FCNTL_H

/**
 * @brief Request read-only access.
 */
#define O_RDONLY 0000
/**
 * @brief Request write-only access.
 */
#define O_WRONLY 0001
/**
 * @brief Request both read and write access.
 */
#define O_RDWR 0002
/**
 * @brief Create a missing regular file using the supplied mode.
 */
#define O_CREAT 0100
/**
 * @brief With O_CREAT, require that the name be new.
 */
#define O_EXCL 0200
/**
 * @brief Accepted open flag for suppressing controlling-terminal acquisition.
 */
#define O_NOCTTY 0400
/**
 * @brief Request a zero-length regular file on open.
 */
#define O_TRUNC 01000
/**
 * @brief Position each write at the current end of the file.
 */
#define O_APPEND 02000
/**
 * @brief ABI flag for nonblocking access, accepted by the open handler.
 */
#define O_NONBLOCK 04000
/**
 * @brief Require the opened object to be a directory.
 */
#define O_DIRECTORY 020000

/**
 * @brief Open a file or directory in the current process.
 *
 * @param[in] path NUL-terminated absolute or working-directory-relative path.
 * @param[in] flags Access mode and open flags. Supply a third argument
 *     containing the creation mode with O_CREAT.
 * @return Descriptor on success or -1 with errno set.
 */
int open(const char *path, int flags, ...);

#endif
