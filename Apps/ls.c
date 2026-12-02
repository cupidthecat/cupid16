/**
 * @file ls.c
 * @brief Lists directory streams from the native filesystem.
 */

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>

/**
 * @brief Transfer a complete string to a file, terminal, or pipe.
 *
 * @param[in] fd Destination descriptor.
 * @param[in] text Null-terminated text.
 * @return One on success or zero on write failure.
 */
static int output(int fd, const char *text)
{
    const char *end = text;
    ssize_t count;

    while (*end != 0) {
        ++end;
    }
    while (text != end) {
        count = write(fd, text, end - text);
        if (count <= 0) {
            return 0;
        }
        text += count;
    }
    return 1;
}

/**
 * @brief Report an operand failure on standard error.
 *
 * @param[in] path Null-terminated operand pathname.
 * @param[in] message Diagnostic text.
 * @return One.
 */
static int report(const char *path, const char *message)
{
    output(STDERR_FILENO, "ls: ");
    output(STDERR_FILENO, path);
    output(STDERR_FILENO, ": ");
    output(STDERR_FILENO, message);
    output(STDERR_FILENO, "\n");
    return 1;
}

/**
 * @brief Check that an operand opens before printing its name.
 *
 * @param[in] path Null-terminated operand pathname.
 * @return Zero on success or one on failure.
 */
static int list_name(const char *path)
{
    int fd = open(path, O_RDONLY);

    if (fd < 0) {
        return report(path, errno == ENOENT ? "path not found" : "cannot open");
    }
    close(fd);
    return !output(STDOUT_FILENO, path) || !output(STDOUT_FILENO, "\n");
}

/**
 * @brief List directory entries in disk order, or print a regular file's
 * operand.
 *
 * @param[in] path Null-terminated operand pathname.
 * @param[in] all Nonzero to include names beginning with a dot.
 * @param[in] headings Nonzero to print the directory name first.
 * @return Zero on success or one on failure.
 */
static int list(const char *path, int all, int headings)
{
    DIR *directory = opendir(path);
    struct dirent_long record, *entry;
    int failed = 0;

    if (directory == 0) {
        return errno == ENOTDIR ? list_name(path) :
               report(path, errno == ENOENT ? "path not found" : "cannot open directory");
    }
    if (headings) {
        failed = !output(STDOUT_FILENO, path) || !output(STDOUT_FILENO, ":\n");
    }
    errno = 0;
    while (!failed && (entry = readdir_long(directory, &record)) != 0) {
        if (all || entry->d_name[0] != '.') {
            failed = !output(STDOUT_FILENO, entry->d_name) || !output(STDOUT_FILENO, "\n");
        }
    }
    if (!failed && errno != 0) {
        failed = report(path, "cannot read directory");
    }
    return closedir(directory) < 0 || failed;
}

/**
 * @brief List the requested operands, defaulting to the current directory.
 *
 * @param[in] argc Argument count including the command name.
 * @param[in] argv Options and pathname operands.
 * @return Zero on success, one on an operand failure, or two for an unknown
 *     option.
 */
int main(int argc, char **argv)
{
    unsigned index = 1;
    const char *option;
    int all = 0, directory_only = 0, failed = 0;
    int headings;

    while (index < (unsigned)argc && argv[index][0] == '-' && argv[index][1] != 0) {
        option = argv[index++] + 1;
        if (option[0] == '-' && option[1] == 0) {
            break;
        }
        for (; *option != 0; ++option) {
            if (*option == 'a') {
                all = 1;
            } else if (*option == 'd') {
                directory_only = 1;
            } else {
                output(STDERR_FILENO, "usage: ls [-ad] [path ...]\n");
                return 2;
            }
        }
    }
    if (index == (unsigned)argc) {
        return directory_only ? list_name(".") : list(".", all, 0);
    }
    headings = index + 1u < (unsigned)argc;
    for (; index < (unsigned)argc; ++index) {
        failed |= directory_only ? list_name(argv[index]) : list(argv[index], all, headings);
    }
    return failed;
}
