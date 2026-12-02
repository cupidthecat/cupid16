/**
 * @file file_io.c
 * @brief Share file transfer and temporary name handling between document services.
 */
#include "file_io.h"

#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <unistd.h>

/** @brief Serial for temporary names created by this process. */
static uint16_t temporary_serial;

unsigned document_leaf_offset(const char *path) {
    const char *leaf = path, *slash;
    while ((slash = strchr(leaf, '/')))
        leaf = slash + 1;
    return leaf - path;
}

int document_absolute_path(const char *path, char *result) {
    if (!path || !*path) {
        errno = EINVAL;
        return -1;
    }
    size_t length = strlen(path), start = 0;
    if (path[length - 1] == '/') {
        errno = EINVAL;
        return -1;
    }
    if (*path != '/') {
        if (!getcwd(result, CUPID16_PATH_MAX + 1u))
            return -1;
        start = strlen(result);
        if (result[start - 1] != '/') {
            if (start == CUPID16_PATH_MAX) {
                errno = ENAMETOOLONG;
                return -1;
            }
            result[start++] = '/';
        }
    }
    if (length > CUPID16_PATH_MAX - start) {
        errno = ENAMETOOLONG;
        return -1;
    }
    memcpy(result + start, path, length + 1);
    return 0;
}

/**
 * @brief Write four hexadecimal digits into a short filename.
 * @param[out] name Four writable character positions.
 * @param[in] value Word to encode.
 */
static void hexword(char *name, uint16_t value) {
    static const char digits[] = "0123456789abcdef";
    for (unsigned i = 4; i; --i) {
        name[i - 1u] = digits[value & 15u];
        value >>= 4;
    }
}

int document_temporary(const char *destination, char kind, mode_t mode, char *path) {
    unsigned prefix = document_leaf_offset(destination);
    if (prefix + DOCUMENT_TEMP_BYTES > CUPID16_PATH_MAX + 1u) {
        errno = ENAMETOOLONG;
        return -1;
    }
    memcpy(path, destination, prefix);
    char *leaf = path + prefix;
    memcpy(leaf, ".ds00000000", DOCUMENT_TEMP_BYTES);
    leaf[2] = kind;
    hexword(leaf + 3, (uint16_t)getpid());
    for (unsigned slot = 0; slot < 256; ++slot) {
        hexword(leaf + 7, ++temporary_serial);
        if (!strcmp(path, destination))
            continue;
        int fd = open(path, O_RDWR | O_CREAT | O_EXCL, mode);
        if (fd >= 0) {
            if (fcntl(fd, F_SETFD, FD_CLOEXEC) == 0)
                return fd;
            int error = errno;
            close(fd);
            unlink(path);
            errno = error;
            return -1;
        }
        if (errno != EEXIST)
            return -1;
    }
    errno = EEXIST;
    return -1;
}

int document_read_exact(int fd, void *data, uint16_t bytes) {
    uint8_t *next = data;
    while (bytes) {
        ssize_t got = read(fd, next, bytes);
        if (got <= 0) {
            if (!got)
                errno = EINVAL;
            return -1;
        }
        next += got;
        bytes -= got;
    }
    return 0;
}

int document_write_all(int fd, const void *data, uint16_t bytes) {
    const uint8_t *next = data;
    while (bytes) {
        ssize_t sent = write(fd, next, bytes);
        if (sent <= 0) {
            if (!sent)
                errno = EIO;
            return -1;
        }
        next += sent;
        bytes -= sent;
    }
    return 0;
}
