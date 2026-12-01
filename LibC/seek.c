/**
 * @file seek.c
 * @brief Converts the seek syscall's in/out offset into a libc return value.
 */

#include <unistd.h>

/**
 * @brief Change the shared file position through the native seek syscall.
 *
 * @param[in] fd Open descriptor.
 * @param[in,out] position Signed byte offset on entry and new position on
 *     success.
 * @param[in] origin Reference point for the displacement.
 * @return Zero on success or -1 with errno set.
 */
extern int _lseek(int fd, off_t *position, int origin);

off_t lseek(int fd, off_t offset, int origin)
{
    return _lseek(fd, &offset, origin) < 0 ? -1 : offset;
}
