/**
 * @file document.c
 * @brief Read, save and resize editable sprites.
 */
#include "editor.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

int editor_read(struct graphics_sprite *image, const char *path) {
    uint8_t data[SPRITE_FILE_BYTES + 1];
    unsigned length = 0;
    int fd = open(path, O_RDONLY | O_NONBLOCK);
    if (fd < 0)
        return -1;
    struct stat info;
    int error = 0;
    if (fstat(fd, &info) < 0)
        error = errno;
    else if (!S_ISREG(info.st_mode))
        error = EINVAL;
    while (!error && length < sizeof data) {
        int got = read(fd, data + length, sizeof data - length);
        if (got <= 0) {
            if (got < 0)
                error = errno;
            break;
        }
        length += got;
    }
    if (close(fd) < 0 && !error)
        error = errno;
    if (error) {
        errno = error;
        return -1;
    }
    return graphics_sprite_decode(image, data, length);
}

const char *editor_leaf(const char *path) {
    const char *slash;
    while ((slash = strchr(path, '/')))
        path = slash + 1;
    return path;
}

/**
 * @brief Reserve a short, unique temporary name in the destination directory.
 *
 * @param[in] path Final destination path.
 * @param[out] temporary Buffer with room for CUPID16_PATH_MAX plus the terminator.
 * @param[in] mode File mode for the temporary file.
 * @return Writable descriptor on success or -1 with errno set.
 */
static int temporary_file(const char *path, char *temporary, unsigned mode) {
    unsigned prefix = editor_leaf(path) - path;
    const char digits[] = "0123456789abcdef";
    if (prefix + sizeof ".icon-tmp00" > CUPID16_PATH_MAX + 1u) {
        errno = ENAMETOOLONG;
        return -1;
    }
    memcpy(temporary, path, prefix);
    memcpy(temporary + prefix, ".icon-tmp00", sizeof ".icon-tmp00");
    for (unsigned slot = 0; slot < 256; ++slot) {
        temporary[prefix + 9] = digits[slot >> 4];
        temporary[prefix + 10] = digits[slot & 15];
        if (!strcmp(temporary, path))
            continue;
        int fd = open(temporary, O_WRONLY | O_CREAT | O_EXCL, mode);
        if (fd >= 0 || errno != EEXIST)
            return fd;
    }
    errno = EEXIST;
    return -1;
}

int editor_write(const struct graphics_sprite *image, const char *path, int replace) {
    uint8_t data[SPRITE_FILE_BYTES];
    char temporary[CUPID16_PATH_MAX + 1];
    int length = graphics_sprite_encode(image, data, sizeof data);
    unsigned mode = 0644;
    if (length < 0)
        return -1;
    if (replace) {
        struct stat info;
        if (lstat(path, &info) == 0) {
            if (!S_ISREG(info.st_mode)) {
                errno = EINVAL;
                return -1;
            }
            mode = info.st_mode & 0777;
        } else if (errno != ENOENT)
            return -1;
        else
            replace = 0;
    }
    int fd = temporary_file(path, temporary, mode);
    if (fd < 0)
        return -1;
    int error = 0;
    for (int sent = 0; sent < length;) {
        int count = write(fd, data + sent, length - sent);
        if (count <= 0) {
            error = count < 0 ? errno : EIO;
            break;
        }
        sent += count;
    }
    if (close(fd) < 0 && !error)
        error = errno;
    if (!error && (replace ? rename(temporary, path) : rename_noreplace(temporary, path)) < 0)
        error = errno;
    if (error) {
        unlink(temporary);
        errno = error;
        return -1;
    }
    return 0;
}

void editor_resize(struct graphics_sprite *image, unsigned width, unsigned height) {
    unsigned rows = height < image->height ? height : image->height;
    unsigned columns = width < image->width ? width : image->width;
    struct graphics_sprite resized = {image->kind,  width, height, image->hot_x,
                                      image->hot_y, {0},   {0}};
    for (unsigned y = 0; y < rows; ++y) {
        memcpy(resized.colors + y * width, image->colors + y * image->width, columns);
        memcpy(resized.mask + y * width, image->mask + y * image->width, columns);
    }
    if (resized.hot_x >= width)
        resized.hot_x = width - 1;
    if (resized.hot_y >= height)
        resized.hot_y = height - 1;
    *image = resized;
}

int editor_equal(const struct graphics_sprite *a, const struct graphics_sprite *b) {
    unsigned count = (unsigned)a->width * a->height;
    return a->kind == b->kind && a->width == b->width && a->height == b->height &&
           a->hot_x == b->hot_x && a->hot_y == b->hot_y && !memcmp(a->colors, b->colors, count) &&
           !memcmp(a->mask, b->mask, count);
}
