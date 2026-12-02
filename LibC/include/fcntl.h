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
 * @brief Return immediately when a pipe operation would wait.
 */
#define O_NONBLOCK 04000
/**
 * @brief Require the opened object to be a directory.
 */
#define O_DIRECTORY 020000

/** @brief Duplicate a descriptor into the lowest free slot at or above the argument. */
#define F_DUPFD 0
/** @brief Read the flags on this descriptor. */
#define F_GETFD 1
/** @brief Set the flags on this descriptor. */
#define F_SETFD 2
/** @brief Read a pipe end's access mode and nonblocking status. */
#define F_GETFL 3
/** @brief Set or clear O_NONBLOCK on a pipe end. */
#define F_SETFL 4
/** @brief Release the descriptor when its owner successfully replaces its image. */
#define FD_CLOEXEC 1

/**
 * @brief Duplicate a descriptor or read or set its descriptor or pipe flags.
 *
 * Fork copies the flag. A new duplicate starts with the flag clear.
 * Pipe status is shared by descriptors of the same end across dup and fork.
 *
 * @param[in] fd Open descriptor.
 * @param[in] command F_DUPFD, F_GETFD, F_SETFD, F_GETFL or F_SETFL.
 * @param[in] ... Minimum descriptor for F_DUPFD or flag word for a set command.
 * @return Descriptor number for F_DUPFD, flag word for a get command, zero
 *     for a set command, or -1 with errno set on failure.
 */
int fcntl(int fd, int command, ...);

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
