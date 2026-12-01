/**
 * @file write_app.c
 * @brief Exercises writable descriptors and file updates from a guest program.
 */

#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

/**
 * @brief Byte offset of the first singly indirect block in a MINIX file.
 */
#define BOUNDARY (7L * 1024)

/**
 * @brief Scratch data for writes that cross a filesystem block boundary.
 */
static char block[740];

/**
 * @brief Exercise independent opens, duplicate offsets, and writes beyond EOF.
 *
 * @return Zero on success, or a code identifying the failed operation.
 */
int main(void)
{
    static const char path[] = "/etc/write-check";
    static const char passed[] = "Native file writes passed\n";
    char bytes[6];
    struct stat info;
    unsigned index;
    int file, reader, duplicate, appender;

    file = open(path, O_RDWR | O_CREAT | O_EXCL, 0600);
    if (file < 0) {
        return 1;
    }
    reader = open(path, O_RDONLY);
    if (reader < 0 || open(path, O_RDONLY | O_CREAT | O_EXCL, 0600) != -1 || errno != EEXIST ||
        write(reader, bytes, 0) != -1 || errno != EBADF) {
        return 2;
    }
    for (index = 0; index < sizeof block; ++index) {
        block[index] = 'a';
    }
    if (write(file, block, sizeof block) != sizeof block ||
        fstat(reader, &info) != 0 || info.st_size != sizeof block ||
        lseek(reader, 0, SEEK_END) != sizeof block ||
        lseek(file, 510, SEEK_SET) != 510 || write(file, "XYZ", 3) != 3 ||
        lseek(reader, 509, SEEK_SET) != 509 || read(reader, bytes, 5) != 5 ||
        bytes[0] != 'a' || bytes[1] != 'X' || bytes[3] != 'Z' || bytes[4] != 'a') {
        return 3;
    }
    duplicate = dup(file);
    if (duplicate < 0 || lseek(duplicate, BOUNDARY - 2, SEEK_SET) != BOUNDARY - 2 ||
        write(file, "wide", 4) != 4 || lseek(duplicate, 0, SEEK_CUR) != BOUNDARY + 2 ||
        lseek(reader, BOUNDARY - 4, SEEK_SET) != BOUNDARY - 4 || read(reader, bytes, 6) != 6 ||
        bytes[0] != 0 || bytes[1] != 0 || bytes[2] != 'w' || bytes[5] != 'e') {
        return 4;
    }
    appender = open(path, O_WRONLY | O_APPEND);
    if (appender < 0 || read(appender, bytes, 0) != -1 || errno != EBADF ||
        write(appender, "!", 1) != 1 || lseek(reader, -1, SEEK_END) != BOUNDARY + 2 ||
        read(reader, bytes, 2) != 1 || bytes[0] != '!') {
        return 5;
    }
    close(file);
    file = open(path, O_WRONLY | O_TRUNC);
    if (file < 0 || read(reader, bytes, 1) != 0 || lseek(reader, 0, SEEK_END) != 0 ||
        fstat(reader, &info) != 0 || info.st_size != 0 ||
        write(file, "final", 5) != 5 || lseek(appender, 0, SEEK_SET) != 0 ||
        write(appender, "!\n", 2) != 2) {
        return 6;
    }
    close(file);
    close(reader);
    close(duplicate);
    close(appender);
    return write(STDOUT_FILENO, passed, sizeof passed - 1u) == sizeof passed - 1u ? 0 : 7;
}
