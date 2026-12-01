/**
 * @file touch.c
 * @brief Update file timestamps and create missing files.
 */
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <utime.h>

/**
 * @brief Write a diagnostic fragment to standard error.
 *
 * @param[in] text NUL-terminated message.
 */
static void message(const char *text) {
    const char *end = text;
    while (*end)
        ++end;
    while (text != end) {
        ssize_t n = write(STDERR_FILENO, text, end - text);
        if (n <= 0)
            return;
        text += n;
    }
}

/**
 * @brief Update one pathname, optionally creating an empty file.
 *
 * @param[in] path Name to update.
 * @param[in] times Explicit timestamp pair or null for the current time.
 * @param[in] create Nonzero to create a missing file.
 * @return Zero on success or -1 with errno set.
 */
static int touch(const char *path, const struct utimbuf *times, int create) {
    if (utime(path, times) == 0)
        return 0;
    if (errno != ENOENT)
        return -1;
    if (!create)
        return 0;
    int fd = open(path, O_WRONLY | O_CREAT, 0666);
    if (fd < 0 || close(fd) < 0)
        return -1;
    return utime(path, times);
}

/**
 * @brief Update each operand, retaining a failure status across operands.
 *
 * @param[in] argc Argument count including the command name.
 * @param[in] argv Command arguments.
 * @return Zero on success, one on a file error, or two for invalid usage.
 */
int main(int argc, char **argv) {
    struct utimbuf times;
    const struct utimbuf *requested = 0;
    int first = 1, create = 1, failed = 0;
    while (first < argc && argv[first][0] == '-' && argv[first][1]) {
        const char *option = argv[first++] + 1;
        if (*option == '-' && !option[1])
            break;
        if (*option == 'c' && !option[1])
            create = 0;
        else if (*option == 'r' && !option[1] && first < argc) {
            struct stat info;
            if (stat(argv[first], &info) < 0) {
                message("touch: cannot read timestamps for ");
                message(argv[first]);
                message("\n");
                return 1;
            }
            ++first;
            times.actime = info.st_atime;
            times.modtime = info.st_mtime;
            requested = &times;
        } else {
            first = argc;
            break;
        }
    }
    if (first == argc) {
        message("usage: touch [-c] [-r reference] [--] file ...\n");
        return 2;
    }
    for (; first < argc; ++first) {
        if (touch(argv[first], requested, create) != 0) {
            message("touch: cannot update ");
            message(argv[first]);
            message("\n");
            failed = 1;
        }
    }
    return failed;
}
