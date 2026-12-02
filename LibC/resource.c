/**
 * @file resource.c
 * @brief Read bundle directories and expose validated resource operations.
 */
#include "../Include/resource_wire.h"

#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>

/** @brief Retain a file range in the kernel cache. */
extern int __resource_bind(int descriptor, const struct resource_range *range);
/** @brief Submit a handle operation and optionally receive a borrowed span. */
extern int __resource_control(uint16_t handle, uint16_t command, struct resource_view *view);
/** @brief Copy a bounded offset in a borrowed segment into the caller's data segment. */
extern void __resource_copy(uint16_t segment, uint16_t offset, void *output, uint16_t bytes);

/** @brief Decode a little-endian word without assuming alignment. */
static uint16_t word(const uint8_t *bytes) {
    return bytes[0] | ((uint16_t)bytes[1] << 8);
}

/** @brief Decode a little-endian double word without assuming alignment. */
static uint32_t longword(const uint8_t *bytes) {
    return word(bytes) | ((uint32_t)word(bytes + 2) << 16);
}

/** @brief Read a complete header or directory record into a near buffer. */
static int read_record(int fd, uint8_t *data, uint16_t bytes) {
    while (bytes) {
        ssize_t got = read(fd, data, bytes);
        if (got <= 0) {
            if (!got)
                errno = EINVAL;
            return -1;
        }
        data += got;
        bytes -= (uint16_t)got;
    }
    return 0;
}

/**
 * @brief Validate a bundle and retain the requested payload.
 * @param[in] fd Open, seekable bundle at the beginning of its file.
 * @param[in] id Nonzero resource ID.
 * @param[out] info Kind and length on success.
 * @return Positive handle or -1 with errno set.
 */
static int find_resource(int fd, uint16_t id, struct resource_info *info) {
    struct stat file;
    uint8_t record[16];
    if (fstat(fd, &file) < 0)
        return -1;
    if (!S_ISREG(file.st_mode) || file.st_size < 8) {
        errno = EINVAL;
        return -1;
    }
    if (read_record(fd, record, 8) < 0)
        return -1;
    uint16_t count = word(record + 6);
    uint32_t end = 8u + 16u * count;
    struct resource_range found = {0};
    uint16_t previous = 0;
    if (memcmp(record, "C16R", 4) || word(record + 4) != 1 || !count || count > 255 ||
        end > (uint32_t)file.st_size) {
        errno = EINVAL;
        return -1;
    }
    for (unsigned i = 0; i < count; ++i) {
        if (read_record(fd, record, sizeof record) < 0)
            return -1;
        uint16_t key = word(record), kind = word(record + 2);
        uint32_t start = longword(record + 4), length = longword(record + 8);
        if (key <= previous || kind < RESOURCE_FONT || kind > RESOURCE_LAYOUT || !length ||
            length > UINT16_MAX || start != end || (uint32_t)file.st_size - end < length) {
            errno = EINVAL;
            return -1;
        }
        end += length;
        previous = key;
        if (key == id) {
            found = (struct resource_range){start, longword(record + 12), (uint16_t)length};
            *info = (struct resource_info){kind, (uint16_t)length};
        }
    }
    if (end != (uint32_t)file.st_size) {
        errno = EINVAL;
        return -1;
    }
    if (!found.bytes) {
        errno = ENOENT;
        return -1;
    }
    return __resource_bind(fd, &found);
}

int resource_open(const char *path, uint16_t id, struct resource_info *info) {
    if (!id || !path) {
        errno = EINVAL;
        return -1;
    }
    int fd = open(path, O_RDONLY);
    if (fd < 0)
        return -1;
    struct resource_info found;
    int handle = find_resource(fd, id, &found);
    int error = errno;
    if (close(fd) < 0 && handle > 0) {
        error = errno;
        resource_close(handle);
        handle = -1;
    }
    if (handle > 0 && info)
        *info = found;
    if (handle < 0)
        errno = error;
    return handle;
}

int resource_lock(uint16_t handle, struct resource_view *view) {
    return __resource_control(handle, RESOURCE_LOCK, view);
}

int resource_copy(const struct resource_view *view, uint16_t offset, void *output, uint16_t bytes) {
    if (!view || !view->segment || offset > view->bytes || view->bytes - offset < bytes) {
        errno = EINVAL;
        return -1;
    }
    if (bytes) {
        if (!output || (uint32_t)(uintptr_t)output + bytes > UINT32_C(65536)) {
            errno = EFAULT;
            return -1;
        }
        __resource_copy(view->segment, offset, output, bytes);
    }
    return 0;
}

int resource_unlock(uint16_t handle) {
    return __resource_control(handle, RESOURCE_UNLOCK, 0);
}

int resource_discard(uint16_t handle) {
    return __resource_control(handle, RESOURCE_DISCARD, 0);
}

int resource_close(uint16_t handle) {
    return __resource_control(handle, RESOURCE_CLOSE, 0);
}

int resource_compact(void) {
    return __resource_control(0, RESOURCE_COMPACT, 0);
}
