/**
 * @file date.c
 * @brief Print the hardware clock as a UTC calendar date.
 */
#include <time.h>
#include <unistd.h>

/**
 * @brief Fill a fixed-width decimal field with leading zeroes.
 *
 * @param[out] end One byte past the field.
 * @param[in] value Nonnegative number to format.
 * @param[in] width Number of digits.
 */
static void digits(char *end, unsigned value, unsigned width) {
    while (width--) {
        *--end = '0' + value % 10;
        value /= 10;
    }
}

/**
 * @brief Write the current date and time to standard output.
 *
 * @param[in] argc Argument count, including the command name.
 * @param[in] argv Command arguments.
 * @return Zero on success, one on I/O failure or two for bad arguments.
 */
int main(int argc, char **argv) {
    char line[] = "0000-00-00 00:00:00 UTC\n";
    time_t now;
    struct tm *date;
    unsigned sent = 0;
    (void)argv;
    if (argc != 1) {
        write(STDERR_FILENO, "usage: date\n", 12);
        return 2;
    }
    if (time(&now) == (time_t)-1) {
        static const char error[] = "date: cannot read the clock\n";
        write(STDERR_FILENO, error, sizeof error - 1);
        return 1;
    }
    date = gmtime(&now);
    digits(line + 4, date->tm_year + 1900, 4);
    digits(line + 7, date->tm_mon + 1, 2);
    digits(line + 10, date->tm_mday, 2);
    digits(line + 13, date->tm_hour, 2);
    digits(line + 16, date->tm_min, 2);
    digits(line + 19, date->tm_sec, 2);
    while (sent < sizeof line - 1) {
        ssize_t count = write(STDOUT_FILENO, line + sent, sizeof line - 1 - sent);
        if (count <= 0)
            return 1;
        sent += count;
    }
    return 0;
}
