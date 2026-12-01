/**
 * @file Apps/directory.c
 * @brief Implements the native mkdir and rmdir commands.
 *
 * Both commands share argument parsing and write errors to standard error.
 * REMOVE_DIRECTORY selects rmdir and its parent removal behavior.
 */

#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#ifdef REMOVE_DIRECTORY
/**
 * @brief Program name used to prefix diagnostics for this build.
 */
#define COMMAND "rmdir"
/**
 * @brief Command syntax for the selected directory operation.
 */
#define USAGE "usage: rmdir [-p] directory ...\n"
#else
/**
 * @brief Program name used to prefix diagnostics for this build.
 */
#define COMMAND "mkdir"
/**
 * @brief Command syntax for the selected directory operation.
 */
#define USAGE "usage: mkdir [-p] [-m octal-mode] directory ...\n"
#endif

/**
 * @brief Writes a diagnostic, retrying partial writes.
 *
 * @param[in] text Null-terminated message to write to standard error.
 */
static void message(const char *text)
{
    const char *end = text;
    ssize_t count;

    while (*end != 0) {
        ++end;
    }
    while (text != end) {
        count = write(STDERR_FILENO, text, end - text);
        if (count <= 0) {
            return;
        }
        text += count;
    }
}

/**
 * @brief Print the directory name and the reason its operation failed.
 *
 * @param[in] path Directory that caused the error.
 * @param[in] cause Saved errno from the failed operation.
 * @return One.
 */
static int failure(const char *path, int cause)
{
    const char *reason;

    switch (cause) {
    case ENOENT: reason = "path not found"; break;
    case EBUSY: reason = "directory in use"; break;
    case EEXIST: reason = "path already exists"; break;
    case ENOTDIR: reason = "not a directory"; break;
    case EINVAL: reason = "invalid directory name"; break;
    case ENOSPC: reason = "no space left"; break;
    case EROFS: reason = "read-only filesystem"; break;
    case EMLINK: reason = "parent directory has too many links"; break;
    case ENAMETOOLONG: reason = "name too long"; break;
    case ENOTEMPTY: reason = "directory not empty"; break;
    default: reason = "cannot change directory entries"; break;
    }
    message(COMMAND ": ");
    message(path);
    message(": ");
    message(reason);
    message("\n");
    return 1;
}

/**
 * @brief Copies a path for prefix edits and trims its trailing slashes.
 *
 * @param[out] copy Storage for CUPID16_PATH_MAX plus one byte.
 * @param[in] path Null-terminated path to copy.
 * @return Pointer to the copied terminator, or null if the path is too long.
 */
static char *copy_path(char *copy, const char *path)
{
    unsigned length = 0;

    while (*path != 0) {
        if (length == CUPID16_PATH_MAX) {
            errno = ENAMETOOLONG;
            return 0;
        }
        copy[length++] = *path++;
    }
    while (length > 1 && copy[length - 1u] == '/') {
        --length;
    }
    copy[length] = 0;
    return copy + length;
}

#ifdef REMOVE_DIRECTORY
/**
 * @brief Removes the directory and, when requested, then removes its empty
 * parents.
 *
 * @param[in] path Directory to remove.
 * @param[in] parents Nonzero to remove the named ancestors in order.
 * @param[in] mode Shared command argument, ignored by rmdir.
 * @return Zero on success, or one after printing a diagnostic.
 */
static int change(const char *path, int parents, mode_t mode)
{
    char copy[CUPID16_PATH_MAX + 1u];
    char *end;

    (void)mode;
    if (!parents) {
        return rmdir(path) == 0 ? 0 : failure(path, errno);
    }
    end = copy_path(copy, path);
    if (end == 0) {
        return failure(path, errno);
    }
    do {
        if (rmdir(copy) < 0) {
            return failure(copy, errno);
        }
        while (end > copy && end[-1] != '/') {
            --end;
        }
        while (end > copy && end[-1] == '/') {
            --end;
        }
        *end = 0;
    } while (end != copy);
    return 0;
}
#else
/**
 * @brief Parse octal access bits in the range 0000 through 0777.
 *
 * @param[in] text Null-terminated octal digits.
 * @param[out] mode Access bits on success.
 * @return One for a valid mode, zero otherwise.
 */
static int parse_mode(const char *text, mode_t *mode)
{
    unsigned value = 0;

    if (*text == 0) {
        return 0;
    }
    do {
        if (*text < '0' || *text > '7' || (value = value * 8u + (*text - '0')) > 0777u) {
            return 0;
        }
    } while (*++text != 0);
    *mode = value;
    return 1;
}

/**
 * @brief Create one directory component, accepting an existing directory under
 * -p.
 *
 * @param[in] path Directory operand.
 * @param[in] mode Access bits for creation.
 * @param[in] parents Nonzero for the -p policy.
 * @return Zero on success or one after reporting the failure.
 */
static int make_one(const char *path, mode_t mode, int parents)
{
    int fd, cause;

    if (mkdir(path, mode) == 0) {
        return 0;
    }
    cause = errno;
    if (parents && (cause == EEXIST || cause == EROFS)) {
        fd = open(path, O_RDONLY | O_DIRECTORY);
        if (fd >= 0) {
            return close(fd) == 0 ? 0 : failure(path, errno);
        }
        if (cause == EEXIST) {
            cause = errno;
        }
    }
    return failure(path, cause);
}

/**
 * @brief Creates a directory, optionally creating missing parents first.
 *
 * @param[in] path Directory to create.
 * @param[in] parents Nonzero to create missing parents.
 * @param[in] mode Access bits for the final directory.
 * @return Zero on success, or one after printing a diagnostic.
 */
static int change(const char *path, int parents, mode_t mode)
{
    char copy[CUPID16_PATH_MAX + 1u];
    char *next = copy;

    if (!parents) {
        return make_one(path, mode, 0);
    }
    if (copy_path(copy, path) == 0) {
        return failure(path, errno);
    }
    while (*next == '/') {
        ++next;
    }
    for (; *next != 0; ++next) {
        if (*next == '/') {
            *next = 0;
            if (make_one(copy, 0777u, 1) != 0) {
                return 1;
            }
            *next = '/';
            while (next[1] == '/') {
                ++next;
            }
        }
    }
    return make_one(copy, mode, 1);
}
#endif

/**
 * @brief Apply the selected directory operation to each operand.
 *
 * @param[in] argc Argument count including the command name.
 * @param[in] argv Options and directory operands.
 * @return Zero on success, one for an operand failure, or two for invalid
 *     usage.
 */
int main(int argc, char **argv)
{
    int index = 1, parents = 0, failed = 0;
    mode_t mode = 0777u;
    const char *option;

    while (index < argc && argv[index][0] == '-' && argv[index][1] != 0) {
        option = argv[index++] + 1;
        if (option[0] == '-' && option[1] == 0) {
            break;
        }
        if (option[0] == 'p' && option[1] == 0) {
            parents = 1;
            continue;
        }
#ifndef REMOVE_DIRECTORY
        if (option[0] == 'm') {
            if (option[1] != 0 && parse_mode(option + 1, &mode)) {
                continue;
            }
            if (option[1] == 0 && index < argc && parse_mode(argv[index++], &mode)) {
                continue;
            }
        }
#endif
        message(USAGE);
        return 2;
    }
    if (index == argc) {
        message(USAGE);
        return 2;
    }
    for (; index < argc; ++index) {
        failed |= change(argv[index], parents, mode);
    }
    return failed;
}
