/**
 * @file mv.c
 * @brief Move files and directories by their pathname.
 */

#include <errno.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>

#include "path_operand.h"

/** @brief Command forms accepted by mv. */
#define USAGE "usage: mv [-f] [--] source [source ...] destination"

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
 * @brief Report which pathname failed and why the move stopped.
 *
 * @param[in] source Old path, or null for a destination check.
 * @param[in] destination Requested destination.
 * @param[in] cause Saved errno.
 */
static void failure(const char *source, const char *destination, int cause) {
    const char *reason;

    switch (cause) {
        case ENOENT:
            reason = "path not found";
            break;
        case EBUSY:
            reason = "directory in use";
            break;
        case EXDEV:
            reason = "paths are on different volumes";
            break;
        case ENOTDIR:
            reason = "not a directory";
            break;
        case EISDIR:
            reason = "destination is a directory";
            break;
        case ENOTEMPTY:
            reason = "destination directory not empty";
            break;
        case EINVAL:
            reason = "invalid move";
            break;
        case EROFS:
            reason = "read-only filesystem";
            break;
        case ENOSPC:
            reason = "no space left";
            break;
        case EMLINK:
            reason = "directory link limit reached";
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
            reason = "cannot move path";
            break;
    }
    message("mv: ");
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
 * @brief Move each source to the requested path or destination directory.
 *
 * @param[in] argc Argument count including the command name.
 * @param[in] argv Startup argument vector.
 * @return Zero on success, one on a move error, or two on invalid usage.
 */
int main(int argc, char **argv) {
    char path[CUPID16_PATH_MAX + 1u];
    struct stat info;
    const char *destination;
    int first = 1, limit = argc - 1, result, directory, failed = 0;

    while (first < argc && argv[first][0] == '-' && argv[first][1] != 0) {
        const char *option = argv[first++];

        if (option[1] == '-' && option[2] == 0) {
            break;
        }
        if (option[1] != 'f' || option[2] != 0) {
            message(USAGE "\n");
            return 2;
        }
    }
    if (first >= limit) {
        message(USAGE "\n");
        return 2;
    }
    destination = argv[limit];
    result = stat(destination, &info);
    directory = result == 0 && S_ISDIR(info.st_mode);
    if (limit - first > 1 && !directory) {
        failure(0, destination, result == 0 ? ENOTDIR : errno);
        return 1;
    }
    for (; first < limit; ++first) {
        const char *name = destination;

        if (directory) {
            if (!destination_name(argv[first], destination, path)) {
                failure(argv[first], destination, ENAMETOOLONG);
                failed = 1;
                continue;
            }
            name = path;
        }
        if (rename(argv[first], name) != 0) {
            failure(argv[first], name, errno);
            failed = 1;
        }
    }
    return failed;
}
