#include <fcntl.h>
#include <stdlib.h>
#include <unistd.h>

static unsigned char buffer[512];

/** Write the entire buffer, retrying any partial writes. */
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

/** Send a null-terminated diagnostic to standard error. */
static void error_text(const char *message)
{
    const char *end = message;

    while (*end != '\0') {
        ++end;
    }
    write_all(STDERR_FILENO, message, (size_t)(end - message));
}

/** Copy a regular file to standard output. Return a diagnostic on failure. */
static const char *copy_file(const char *path)
{
    int fd = open(path, O_RDONLY);
    ssize_t count;
    const char *error = 0;

    if (fd < 0) {
        return "cannot open\n";
    }
    while ((count = read(fd, buffer, sizeof buffer)) > 0) {
        if (write_all(STDOUT_FILENO, buffer, (size_t)count) < 0) {
            error = "write failed\n";
            break;
        }
    }
    if (count < 0) {
        error = "read failed\n";
    }
    if (close(fd) < 0 && error == 0) {
        error = "close failed\n";
    }
    return error;
}

/** Print each named file in argument order. */
int main(int argc, char **argv)
{
    const char *error;
    int result = EXIT_SUCCESS;
    int index;

    if (argc < 2) {
        error_text("usage: cat FILE...\n");
        return EXIT_FAILURE;
    }
    for (index = 1; index < argc; ++index) {
        error = copy_file(argv[index]);
        if (error != 0) {
            error_text("cat: ");
            error_text(argv[index]);
            error_text(": ");
            error_text(error);
            result = EXIT_FAILURE;
        }
    }
    return result;
}
