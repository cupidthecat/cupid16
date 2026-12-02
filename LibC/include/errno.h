/**
 * @file errno.h
 * @brief Defines error numbers reported by native libc calls.
 */

#ifndef CUPID16_ERRNO_H
#define CUPID16_ERRNO_H

/**
 * @brief Error from the last failed system call in this process.
 */
extern int errno;

/**
 * @brief The caller lacks permission for the operation.
 */
#define EPERM 1
/**
 * @brief No entry matches the pathname.
 */
#define ENOENT 2
/** @brief An operation was interrupted. */
#define EINTR 4
/**
 * @brief A device transfer failed.
 */
#define EIO 5
/**
 * @brief The argument and environment block exceeds the available space.
 */
#define E2BIG 7
/**
 * @brief The executable format or layout is invalid.
 */
#define ENOEXEC 8
/**
 * @brief The descriptor is closed or lacks the required access.
 */
#define EBADF 9
/**
 * @brief No child matches the wait request.
 */
#define ECHILD 10
/**
 * @brief No process slot is available for a new child.
 */
#define EAGAIN 11
/**
 * @brief The requested memory cannot be allocated.
 */
#define ENOMEM 12
/**
 * @brief A user address lies outside the accessible data segment.
 */
#define EFAULT 14
/**
 * @brief A live reference prevents the operation.
 */
#define EBUSY 16
/**
 * @brief The requested new name already exists.
 */
#define EEXIST 17
/** @brief A rename or hard link would cross filesystem volumes. */
#define EXDEV 18
/**
 * @brief A pathname component or descriptor must name a directory.
 */
#define ENOTDIR 20
/**
 * @brief A regular-file operation encountered a directory.
 */
#define EISDIR 21
/**
 * @brief An argument is invalid for this operation.
 */
#define EINVAL 22
/**
 * @brief The system has no free open-file or pipe slots.
 */
#define ENFILE 23
/**
 * @brief The process has no free descriptor slots.
 */
#define EMFILE 24
/**
 * @brief The operation exceeds the file size limit.
 */
#define EFBIG 27
/**
 * @brief The volume has no space for the allocation.
 */
#define ENOSPC 28
/**
 * @brief The descriptor does not support seeking.
 */
#define ESPIPE 29
/**
 * @brief The mounted volume cannot be modified.
 */
#define EROFS 30
/**
 * @brief Adding another link would exceed the inode's limit.
 */
#define EMLINK 31
/**
 * @brief All read endpoints of the pipe have closed.
 */
#define EPIPE 32
/**
 * @brief The result does not fit in the supplied buffer.
 */
#define ERANGE 34
/**
 * @brief A path or component exceeds its byte limit.
 */
#define ENAMETOOLONG 36
/**
 * @brief The requested operation is unimplemented.
 */
#define ENOSYS 38
/**
 * @brief A directory proposed for removal still contains children.
 */
#define ENOTEMPTY 39
/** @brief The pathname traversed too many symbolic links. */
#define ELOOP 40

#endif
