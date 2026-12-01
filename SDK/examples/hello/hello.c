/**
 * @file hello.c
 * @brief Write a greeting through the native console or a redirected descriptor.
 */
#include <unistd.h>

/**
 * @brief Print the greeting on standard output.
 *
 * @return Zero after the whole line is written, or one on a write failure.
 */
int main(void) {
    static const char greeting[] = "Hello from Cupid16.\n";
    size_t sent = 0;
    while (sent < sizeof greeting - 1) {
        ssize_t count = write(STDOUT_FILENO, greeting + sent, sizeof greeting - 1 - sent);
        if (count <= 0)
            return 1;
        sent += (size_t)count;
    }
    return 0;
}
