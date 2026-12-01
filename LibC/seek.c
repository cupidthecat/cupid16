#include <unistd.h>

extern int _lseek(int fd, off_t *position, int origin);

/** Convert the kernel's in/out offset into the POSIX return value. */
off_t lseek(int fd, off_t offset, int origin)
{
    return _lseek(fd, &offset, origin) < 0 ? -1 : offset;
}
