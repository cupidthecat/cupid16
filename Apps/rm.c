/**
 * @file rm.c
 * @brief Remove non-directory entries from a mounted filesystem.
 */

#include <errno.h>
#include <unistd.h>

/**
 * @brief Write a diagnostic and retry partial transfers.
 *
 * @param[in] text NUL-terminated text to write to standard error.
 */
static void message(const char *text) {
    const char *end = text;
    ssize_t written;

    while (*end != 0) {
        ++end;
    }
    while (text != end) {
        written = write(STDERR_FILENO, text, end - text);
        if (written <= 0) {
            return;
        }
        text += written;
    }
}

/**
 * @brief Report a failed removal with the operand and errno description.
 *
 * @param[in] path NUL-terminated operand that failed.
 * @param[in] cause Saved errno from unlink.
 */
static void report_error(const char *path, int cause) {
    const char *reason;

    switch (cause) {
        case ENOENT:
            reason = "path not found";
            break;
        case EISDIR:
            reason = "is a directory";
            break;
        case ENOTDIR:
            reason = "not a directory";
            break;
        case EROFS:
            reason = "read-only filesystem";
            break;
        case ENAMETOOLONG:
            reason = "name too long";
            break;
        case EIO:
            reason = "disk I/O error";
            break;
        default:
            reason = "cannot remove file";
            break;
    }
    message("rm: ");
    message(path);
    message(": ");
    message(reason);
    message("\n");
}

/**
 * @brief Remove each operand, continuing after individual failures.
 *
 * @param[in] argc Number of arguments, including the command name.
 * @param[in] argv Startup argument vector.
 * @return Zero on success, one if any removal failed, or two for invalid usage.
 */
int main(int argc, char **argv) {
    int force = 0;
    int failed = 0;
    int index = 1;

    while (index < argc && argv[index][0] == '-' && argv[index][1] != 0) {
        const char *option = argv[index++];

        if (option[1] == '-' && option[2] == 0) {
            break;
        }
        if (option[1] != 'f' || option[2] != 0) {
            message("usage: rm [-f] [--] file ...\n");
            return 2;
        }
        force = 1;
    }
    if (index == argc && !force) {
        message("usage: rm [-f] [--] file ...\n");
        return 2;
    }
    for (; index < argc; ++index) {
        if (unlink(argv[index]) < 0 && (!force || errno != ENOENT)) {
            report_error(argv[index], errno);
            failed = 1;
        }
    }
    return failed;
}
