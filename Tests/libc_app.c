#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <unistd.h>

static char bss[6];
static volatile char startup_bss;
static volatile char startup_data = 'i';

/** Exercise startup, errno, and file calls from compiler-generated code. */
int main(int argc, char **argv, char **envp)
{
    static const char success[] = "Native C runtime passed\n";
    int fd;

    if (argc != 2 || argv[0][0] != '/' || argv[2] != 0 || envp != &argv[3] ||
        environ != envp || environ[0] != 0 || startup_data != 'i' || startup_bss != 0 || errno != 0) {
        return 90;
    }
    if (open("/missing", O_RDONLY) != -1 || errno != ENOENT ||
        open(argv[1], O_CREAT | O_WRONLY, 0600) != -1 || errno != EROFS) {
        return 91;
    }
    fd = open(argv[1], O_RDONLY);
    if (fd != 3 || lseek(fd, 0, SEEK_END) != 531462L || lseek(fd, -6, SEEK_CUR) != 531456L ||
        read(fd, bss, sizeof bss) != sizeof bss || bss[0] != 'd' || bss[5] != 'e') {
        return 92;
    }
    if (read(fd, bss, sizeof bss) != 0 || close(fd) != 0 || close(fd) != -1 || errno != EBADF) {
        return 93;
    }
    if (write(STDOUT_FILENO, success, sizeof success - 1) != sizeof success - 1) {
        return 94;
    }
    sync();
    return 23;
}
