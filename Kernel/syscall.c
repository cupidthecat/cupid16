#include "syscall.h"

#define SCRATCH_BYTES 512u
#define PATH_BYTES 128u
#define APP_FD_COUNT (VFS_DESCRIPTOR_COUNT + 3u)

#define ENOENT 2
#define EIO 5
#define EBADF 9
#define EFAULT 14
#define ENOTDIR 20
#define EISDIR 21
#define EINVAL 22
#define EMFILE 24
#define ESPIPE 29
#define EROFS 30
#define ENAMETOOLONG 36
#define ENOSYS 38

#define OPEN_ACCESS 0003u
#define OPEN_CREATE 0100u
#define OPEN_NOCTTY 0400u
#define OPEN_TRUNCATE 01000u
#define OPEN_NONBLOCK 04000u

enum descriptor_kind {
    FD_FREE,
    FD_INPUT,
    FD_OUTPUT,
    FD_FILE,
};

struct app_descriptor {
    uint16_t kind;
    uint16_t slot;
};

extern void exec_copy_to(uint16_t segment, uint16_t offset, const void *data, uint16_t count);
extern void exec_copy_from(void *data, uint16_t segment, uint16_t offset, uint16_t count);
extern void console_file_byte(uint16_t byte);

static struct vfs_table files;
static struct app_descriptor descriptors[APP_FD_COUNT];
static uint16_t data_segment;
static uint16_t data_extent;
static uint8_t *transfer;
static uint8_t previous_output;

void syscall_begin(const struct vfs_table *mount, uint16_t segment, uint16_t extent,
                   uint8_t *scratch)
{
    vfs_mount(&files, mount->driver, mount->volume);
    descriptors[0].kind = FD_INPUT;
    descriptors[1].kind = FD_OUTPUT;
    descriptors[2].kind = FD_OUTPUT;
    data_segment = segment;
    data_extent = extent;
    transfer = scratch;
    previous_output = 0;
}

static void close_file(struct app_descriptor *file)
{
    if (file->kind == FD_FILE) {
        vfs_close(&files, file->slot);
    }
    file->kind = FD_FREE;
}

void syscall_end(void)
{
    uint16_t index;

    for (index = 0; index < APP_FD_COUNT; ++index) {
        close_file(&descriptors[index]);
    }
    vfs_unmount(&files);
    data_segment = 0;
    transfer = 0;
}

static struct app_descriptor *find_file(uint16_t descriptor)
{
    if (descriptor >= APP_FD_COUNT || descriptors[descriptor].kind == FD_FREE) {
        return 0;
    }
    return &descriptors[descriptor];
}

static uint16_t user_range(uint16_t segment, uint16_t offset, uint16_t count)
{
    return segment == data_segment && offset < data_extent && count <= data_extent - offset;
}

static int16_t vfs_error(enum vfs_status status)
{
    switch (status) {
    case VFS_NOT_FOUND:
        return -ENOENT;
    case VFS_NOT_DIRECTORY:
        return -ENOTDIR;
    case VFS_NOT_FILE:
        return -EISDIR;
    case VFS_BAD_PATH:
        return -ENAMETOOLONG;
    case VFS_BAD_DESCRIPTOR:
        return -EBADF;
    case VFS_TABLE_FULL:
        return -EMFILE;
    case VFS_BAD_SEEK:
        return -EINVAL;
    default:
        return -EIO;
    }
}

/** Open a pathname from the application segment, relative to the volume root. */
static int16_t open_file(uint16_t offset, uint16_t flags, uint16_t segment)
{
    uint16_t limit;
    uint16_t length;
    uint16_t descriptor;
    uint16_t slot;
    char *path = (char *)transfer + 1;
    enum vfs_status status;

    if ((flags & OPEN_ACCESS) == OPEN_ACCESS) {
        return -EINVAL;
    }
    if (flags & (OPEN_ACCESS | OPEN_CREATE | OPEN_TRUNCATE)) {
        return -EROFS;
    }
    if (flags & ~(OPEN_NOCTTY | OPEN_NONBLOCK)) {
        return -EINVAL;
    }
    if (!user_range(segment, offset, 1)) {
        return -EFAULT;
    }

    limit = data_extent - offset;
    if (limit > PATH_BYTES) {
        limit = PATH_BYTES;
    }
    exec_copy_from(path, segment, offset, limit);
    for (length = 0; length < limit && path[length] != 0; ++length) {
    }
    if (length == limit) {
        return limit < PATH_BYTES ? -EFAULT : -ENAMETOOLONG;
    }
    if (length == 0) {
        return -ENOENT;
    }
    if (*path != '/') {
        *--path = '/';
    }

    for (descriptor = 0; descriptor < APP_FD_COUNT; ++descriptor) {
        if (descriptors[descriptor].kind == FD_FREE) {
            status = vfs_open(&files, path, &slot);
            if (status != VFS_OK) {
                return vfs_error(status);
            }
            descriptors[descriptor].slot = slot;
            descriptors[descriptor].kind = FD_FILE;
            return (int16_t)descriptor;
        }
    }
    return -EMFILE;
}

/** Read a regular file through the VFS and copy bytes into application memory. */
static int16_t read_file(const struct app_descriptor *file, uint16_t offset,
                         uint16_t count, uint16_t segment)
{
    uint16_t total = 0;
    uint16_t chunk;
    uint16_t received;
    enum vfs_status status;

    if (file->kind == FD_OUTPUT) {
        return -EBADF;
    }
    if (count == 0) {
        return 0;
    }
    if (!user_range(segment, offset, count)) {
        return -EFAULT;
    }
    if (file->kind == FD_INPUT) {
        return -ENOSYS;
    }
    if (count > INT16_MAX) {
        count = INT16_MAX;
    }
    while (total < count) {
        chunk = count - total;
        if (chunk > SCRATCH_BYTES) {
            chunk = SCRATCH_BYTES;
        }
        status = vfs_read(&files, file->slot, transfer, chunk, &received);
        if (status != VFS_OK) {
            return total != 0 || status == VFS_END ? (int16_t)total : vfs_error(status);
        }
        exec_copy_to(segment, offset + total, transfer, received);
        total += received;
        if (received < chunk) {
            break;
        }
    }
    return (int16_t)total;
}

/** Write a near application buffer to a console output descriptor. */
static int16_t write_file(const struct app_descriptor *file, uint16_t offset,
                          uint16_t count, uint16_t segment)
{
    uint16_t remaining;
    uint16_t chunk;
    uint16_t index;
    uint8_t byte;

    if (file->kind != FD_OUTPUT) {
        return -EBADF;
    }
    if (count == 0) {
        return 0;
    }
    if (!user_range(segment, offset, count)) {
        return -EFAULT;
    }
    if (count > INT16_MAX) {
        count = INT16_MAX;
    }
    remaining = count;
    while (remaining != 0) {
        chunk = remaining < SCRATCH_BYTES ? remaining : SCRATCH_BYTES;
        exec_copy_from(transfer, segment, offset, chunk);
        for (index = 0; index < chunk; ++index) {
            byte = transfer[index];
            if (byte == '\n' && previous_output != '\r') {
                console_file_byte('\r');
            }
            console_file_byte(byte);
            previous_output = byte;
        }
        offset += chunk;
        remaining -= chunk;
    }
    return (int16_t)count;
}

/**
 * Read the signed offset from application memory. Write back the resulting
 * position only on success.
 */
static int16_t seek_file(const struct app_descriptor *file, uint16_t pointer,
                         uint16_t origin, uint16_t segment)
{
    uint8_t bytes[4];
    uint16_t index;
    uint32_t value = 0;
    uint32_t position;
    int32_t offset;
    enum vfs_status status;

    if (origin > VFS_FROM_END) {
        return -EINVAL;
    }
    if (file->kind != FD_FILE) {
        return -ESPIPE;
    }
    if (!user_range(segment, pointer, sizeof bytes)) {
        return -EFAULT;
    }
    exec_copy_from(bytes, segment, pointer, sizeof bytes);
    for (index = sizeof bytes; index != 0; --index) {
        value = (value << 8) | bytes[index - 1u];
    }
    offset = value <= INT32_MAX ? (int32_t)value : -1 - (int32_t)(UINT32_MAX - value);
    status = vfs_seek_bounded(&files, file->slot, offset, origin, INT32_MAX, &position);
    if (status != VFS_OK) {
        return vfs_error(status);
    }
    for (index = 0; index < sizeof bytes; ++index) {
        bytes[index] = (uint8_t)position;
        position >>= 8;
    }
    exec_copy_to(segment, pointer, bytes, sizeof bytes);
    return 0;
}

/** Dispatch INT 80h on the kernel stack with the user's DS and argument registers. */
int16_t exec_syscall(uint16_t number, uint16_t bx, uint16_t cx, uint16_t dx, uint16_t ds)
{
    struct app_descriptor *file;

    if (number == 5) {
        return open_file(bx, cx, ds);
    }
    if (number == 36) {
        /* Floppy writes complete synchronously. */
        return 0;
    }
    if (number != 3 && number != 4 && number != 6 && number != 19) {
        return -ENOSYS;
    }
    file = find_file(bx);
    if (file == 0) {
        return -EBADF;
    }
    switch (number) {
    case 3:
        return read_file(file, cx, dx, ds);
    case 4:
        return write_file(file, cx, dx, ds);
    case 6:
        close_file(file);
        return 0;
    default:
        return seek_file(file, cx, dx, ds);
    }
}
