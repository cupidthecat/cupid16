#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <unistd.h>

#define PRINT_MARKER(text) write(STDOUT_FILENO, text, sizeof(text) - 1u)

static char bss[6];
static volatile char startup_bss;
static volatile char startup_data = 'i';

/** Check terminal read boundaries and report progress before blocking again. */
static int check_terminal(void)
{
    char line[128];

    if (read(STDIN_FILENO, 0, 0) != 0 ||
        read(STDIN_FILENO, (void *)(uintptr_t)0xffffu, 1) != -1 || errno != EFAULT ||
        lseek(STDIN_FILENO, 0, SEEK_SET) != -1 || errno != ESPIPE) {
        return 80;
    }
    PRINT_MARKER("TTY ready\n");
    if (read(STDIN_FILENO, line, 2) != 2 || line[0] != 'a' || line[1] != 'b') {
        return 81;
    }
    PRINT_MARKER("TTY short read\n");
    if (read(STDIN_FILENO, line, sizeof line) != 2 || line[0] != 'd' || line[1] != '\n') {
        return 82;
    }
    PRINT_MARKER("TTY line read\n");
    if (read(STDIN_FILENO, line, sizeof line) != 4 ||
        line[0] != 't' || line[1] != 'a' || line[2] != 'i' || line[3] != 'l') {
        return 83;
    }
    PRINT_MARKER("TTY tail\n");
    if (read(STDIN_FILENO, line, sizeof line) != 0) {
        return 84;
    }
    PRINT_MARKER("TTY EOF\n");
    if (read(STDIN_FILENO, line, sizeof line) != sizeof line ||
        line[0] != 'x' || line[126] != 'x' || line[127] != '\n') {
        return 85;
    }
    if (close(STDIN_FILENO) != 0 || read(STDIN_FILENO, line, 1) != -1 || errno != EBADF) {
        return 86;
    }
    return 0;
}

/** Exercise startup, errno, and file calls from compiler-generated code. */
int main(int argc, char **argv, char **envp)
{
    static const char success[] = "Native C runtime passed\n";
    int fd;

    if (argc != 2 || argv[0][0] != '/' || argv[2] != 0 || envp != &argv[3] ||
        environ != envp || environ[0] != 0 || startup_data != 'i' || startup_bss != 0 || errno != 0) {
        return 90;
    }
    if (argv[1][0] == 't' && argv[1][1] == 't' && argv[1][2] == 'y' && argv[1][3] == 0) {
        return check_terminal();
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
