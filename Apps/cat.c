/**
 * @file cat.c
 * @brief Copies files or standard input to standard output through native
 * descriptors.
 */

#include <fcntl.h>
#include <stdlib.h>
#include <unistd.h>

/**
 * @brief Transfer buffer reused for each input operand.
 */
static unsigned char buffer[512];

/**
 * @brief Write the entire buffer, retrying any partial writes.
 *
 * @param[in] fd Destination descriptor.
 * @param[in] data First byte to copy.
 * @param[in] count Length of data in bytes.
 * @return Zero on success or -1 on a failed write.
 */
static int write_all(int fd, const void *data, size_t count)
{
    const unsigned char *bytes = data;
    ssize_t written;

    while (count != 0) {
        written = write(fd, bytes, count);
        if (written <= 0) {
            return -1;
        }
        bytes += written;
        count -= (size_t)written;
    }
    return 0;
}

/**
 * @brief Send a null-terminated diagnostic to standard error.
 *
 * @param[in] message Null-terminated diagnostic.
 */
static void error_text(const char *message)
{
    const char *end = message;

    while (*end != '\0') {
        ++end;
    }
    write_all(STDERR_FILENO, message, (size_t)(end - message));
}

/**
 * @brief Copy an open input descriptor to standard output.
 *
 * @param[in] fd Open input descriptor.
 * @return Null on success, or a static diagnostic string.
 */
static const char *copy_input(int fd)
{
    ssize_t count;

    while ((count = read(fd, buffer, sizeof buffer)) > 0) {
        if (write_all(STDOUT_FILENO, buffer, (size_t)count) < 0) {
            return "write failed\n";
        }
    }
    return count < 0 ? "read failed\n" : 0;
}

/**
 * @brief Open and copy an operand, reusing standard input for a dash.
 *
 * @param[in] path Operand pathname, or a dash for standard input.
 * @return Null on success, or a static diagnostic string.
 */
static const char *copy_operand(const char *path)
{
    const char *error;
    int fd;

    if (path[0] == '-' && path[1] == '\0') {
        return copy_input(STDIN_FILENO);
    }
    fd = open(path, O_RDONLY);
    if (fd < 0) {
        return "cannot open\n";
    }
    error = copy_input(fd);
    if (close(fd) < 0 && error == 0) {
        error = "close failed\n";
    }
    return error;
}

/**
 * @brief Copy an operand and report any error with its name.
 *
 * @param[in] path Operand pathname, or a dash for standard input.
 * @return EXIT_SUCCESS or EXIT_FAILURE.
 */
static int show_operand(const char *path)
{
    const char *error = copy_operand(path);

    if (error == 0) {
        return EXIT_SUCCESS;
    }
    error_text("cat: ");
    error_text(path);
    error_text(": ");
    error_text(error);
    return EXIT_FAILURE;
}

/**
 * @brief Copy inputs in argument order, defaulting to standard input.
 *
 * @param[in] argc Argument count including the program name.
 * @param[in] argv Null-terminated argument vector.
 * @return EXIT_FAILURE if any operand failed, otherwise EXIT_SUCCESS.
 */
int main(int argc, char **argv)
{
    int result = EXIT_SUCCESS;
    int index;

    if (argc < 2) {
        return show_operand("-");
    }
    for (index = 1; index < argc; ++index) {
        if (show_operand(argv[index]) != EXIT_SUCCESS) {
            result = EXIT_FAILURE;
        }
    }
    return result;
}
