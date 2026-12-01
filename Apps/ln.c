/**
 * @file ln.c
 * @brief Create hard links or store symbolic link targets.
 */

#include <errno.h>
#include <sys/stat.h>
#include <unistd.h>

/** @brief Command forms accepted by ln. */
#define USAGE "usage: ln [-s] [--] source [source ...] [destination]"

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
 * @brief Report a failed link or destination lookup.
 *
 * @param[in] source Existing path, or null for a destination-only error.
 * @param[in] destination Where the new name would be created.
 * @param[in] cause Saved errno.
 */
static void report_error(const char *source, const char *destination, int cause) {
    const char *reason;

    switch (cause) {
        case ENOENT:
            reason = "path not found";
            break;
        case EEXIST:
            reason = "destination already exists";
            break;
        case ENOTDIR:
            reason = "not a directory";
            break;
        case EPERM:
            reason = "cannot link a directory";
            break;
        case EROFS:
            reason = "read-only filesystem";
            break;
        case ENOSPC:
            reason = "no space left";
            break;
        case EMLINK:
            reason = "too many hard links";
            break;
        case ELOOP:
            reason = "too many symbolic links";
            break;
        case ENAMETOOLONG:
            reason = "name too long";
            break;
        case EIO:
            reason = "disk I/O error";
            break;
        default:
            reason = "cannot create link";
            break;
    }
    message("ln: ");
    if (source != 0) {
        message(source);
        message(" -> ");
    }
    message(destination);
    message(": ");
    message(reason);
    message("\n");
}

/**
 * @brief Append the last component of a source name to a destination directory.
 *
 * @param[in] source NUL-terminated path whose last component supplies the name.
 * @param[in] directory NUL-terminated directory pathname.
 * @param[out] path Storage for CUPID16_PATH_MAX plus one byte.
 * @return Nonzero when the combined path fits.
 */
static int destination_name(const char *source, const char *directory, char *path) {
    const char *end = source;
    const char *base;
    unsigned size = 0;

    while (*end != 0) {
        ++end;
    }
    while (end > source && end[-1] == '/') {
        --end;
    }
    for (base = end; base > source && base[-1] != '/'; --base) {
    }
    while (*directory != 0 && size < CUPID16_PATH_MAX) {
        path[size++] = *directory++;
    }
    if (*directory != 0 || size == CUPID16_PATH_MAX) {
        return 0;
    }
    if (size != 0 && path[size - 1u] != '/') {
        path[size++] = '/';
    }
    while (base != end && size < CUPID16_PATH_MAX) {
        path[size++] = *base++;
    }
    path[size] = 0;
    return base == end;
}

/**
 * @brief Link one or more sources and report the result of each request.
 *
 * @param[in] argc Number of arguments, including the command name.
 * @param[in] argv Startup argument vector.
 * @return Zero on success, one if a link failed, or two for invalid usage.
 */
int main(int argc, char **argv) {
    char path[CUPID16_PATH_MAX + 1u];
    struct stat info;
    const char *destination;
    int first = 1, limit, directory, failed = 0;
    int (*create)(const char *, const char *) = link;

    while (first < argc && argv[first][0] == '-' && argv[first][1] != 0) {
        const char *option = argv[first++];

        if (option[1] == '-' && option[2] == 0) {
            break;
        }
        if (option[1] != 's' || option[2] != 0) {
            message(USAGE "\n");
            return 2;
        }
        create = symlink;
    }
    if (first == argc) {
        message(USAGE "\n");
        return 2;
    }
    limit = argc - 1;
    if (first == limit) {
        destination = ".";
        directory = 1;
        ++limit;
    } else {
        int result;
        destination = argv[limit];
        result = stat(destination, &info);
        directory = result == 0 && S_ISDIR(info.st_mode);
        if (limit - first > 1 && !directory) {
            report_error(0, destination, result == 0 ? ENOTDIR : errno);
            return 1;
        }
    }
    for (; first < limit; ++first) {
        const char *name = destination;

        if (directory) {
            if (!destination_name(argv[first], destination, path)) {
                report_error(argv[first], destination, ENAMETOOLONG);
                failed = 1;
                continue;
            }
            name = path;
        }
        if (create(argv[first], name) != 0) {
            report_error(argv[first], name, errno);
            failed = 1;
        }
    }
    return failed;
}
