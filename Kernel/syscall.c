#include "syscall.h"
#include "exec.h"
#include "process.h"
#include "tty.h"

#define SCRATCH_BYTES 512u
#define PATH_BYTES SCRATCH_BYTES

#define ENOENT 2
#define EIO 5
#define E2BIG 7
#define ENOEXEC 8
#define EBADF 9
#define ENOMEM 12
#define EFAULT 14
#define EBUSY 16
#define EEXIST 17
#define ENOTDIR 20
#define EISDIR 21
#define EINVAL 22
#define ENFILE 23
#define EMFILE 24
#define EFBIG 27
#define ENOSPC 28
#define ESPIPE 29
#define EROFS 30
#define EMLINK 31
#define ERANGE 34
#define ENAMETOOLONG 36
#define ENOSYS 38
#define ENOTEMPTY 39

#define OPEN_NOCTTY 0400u
#define OPEN_NONBLOCK 04000u
#define MODE_TYPE 0170000u
#define MODE_SYMLINK 0120000u
#define MODE_TERMINAL 0020600u
#define MODE_PIPE 0010600u
#define DATA_VOLUME_ID 1u
#define STAT_BYTES 32u

enum descriptor_kind {
    FD_FREE,
    FD_INPUT,
    FD_OUTPUT,
    FD_FILE,
    FD_PIPE_READ,
    FD_PIPE_WRITE,
};

extern void exec_copy_to(uint16_t segment, uint16_t offset, const void *data, uint16_t count);
extern void exec_copy_from(void *data, uint16_t segment, uint16_t offset, uint16_t count);

struct syscall_state *syscall_active;

static struct vfs_table files[PROCESS_LIMIT];
static uint8_t file_refs[PROCESS_LIMIT * VFS_DESCRIPTOR_COUNT];
static uint8_t *transfer;

void syscall_begin(const struct vfs_table *mount, uint8_t *scratch)
{
    unsigned index;

    for (index = 0; index < PROCESS_LIMIT; ++index) {
        vfs_mount(&files[index], mount->driver, mount->volume);
    }
    syscall_active->descriptors[0].kind = FD_INPUT;
    syscall_active->descriptors[1].kind = FD_OUTPUT;
    syscall_active->descriptors[2].kind = FD_OUTPUT;
    transfer = scratch;
    tty_reset();
}

void syscall_set_memory(uint16_t segment, uint16_t extent, uint16_t data_end, uint16_t heap_limit)
{
    syscall_active->data_segment = segment;
    syscall_active->data_extent = extent;
    syscall_active->heap_floor = data_end;
    syscall_active->heap_ceiling = heap_limit;
    syscall_active->program_break = (data_end + 1u) & 0xfffeu;
}

static int is_pipe(const struct app_descriptor *file)
{
    return file->kind == FD_PIPE_READ || file->kind == FD_PIPE_WRITE;
}

static enum pipe_direction endpoint(const struct app_descriptor *file)
{
    return file->kind == FD_PIPE_WRITE ? PIPE_WRITE : PIPE_READ;
}

/** Hold the shared file position or pipe end represented by a copied descriptor. */
static void hold_file(const struct app_descriptor *file)
{
    if (file->kind == FD_FILE) {
        ++file_refs[file->slot];
    } else if (is_pipe(file)) {
        pipe_hold(file->slot, endpoint(file));
    }
}

static void close_file(struct app_descriptor *file)
{
    if (is_pipe(file)) {
        pipe_drop(file->slot, endpoint(file));
        file->kind = FD_FREE;
        process_service_pipes();
        return;
    }
    if (file->kind == FD_FILE && --file_refs[file->slot] == 0) {
        vfs_close(&files[file->slot / VFS_DESCRIPTOR_COUNT], file->slot % VFS_DESCRIPTOR_COUNT);
    }
    file->kind = FD_FREE;
}

void syscall_clone(struct syscall_state *child, uint16_t segment)
{
    unsigned index;

    *child = *syscall_active;
    child->data_segment = segment;
    for (index = 0; index < APP_FD_COUNT; ++index) {
        hold_file(&child->descriptors[index]);
    }
}

void syscall_close_all(void)
{
    uint16_t index;

    for (index = 0; index < APP_FD_COUNT; ++index) {
        close_file(&syscall_active->descriptors[index]);
    }
}

void syscall_end(void)
{
    unsigned index;

    for (index = 0; index < PROCESS_LIMIT; ++index) {
        vfs_unmount(&files[index]);
    }
    transfer = 0;
}

static struct app_descriptor *find_file(uint16_t descriptor)
{
    if (descriptor >= APP_FD_COUNT || syscall_active->descriptors[descriptor].kind == FD_FREE) {
        return 0;
    }
    return &syscall_active->descriptors[descriptor];
}

static uint16_t free_descriptor(uint16_t first)
{
    while (first < APP_FD_COUNT && syscall_active->descriptors[first].kind != FD_FREE) {
        ++first;
    }
    return first;
}

static uint16_t user_range(uint16_t segment, uint16_t offset, uint16_t count)
{
    return segment == syscall_active->data_segment && offset < syscall_active->data_extent &&
           count <= syscall_active->data_extent - offset;
}

/** Reserve both descriptors before publishing a new pipe. */
static int16_t open_pipe(uint16_t segment, uint16_t offset)
{
    struct app_descriptor *entries = syscall_active->descriptors;
    uint16_t descriptors[2];
    int16_t slot;

    if (offset == 0 || !user_range(segment, offset, sizeof descriptors)) {
        return -EFAULT;
    }
    descriptors[0] = free_descriptor(0);
    descriptors[1] = free_descriptor(descriptors[0] + 1u);
    if (descriptors[1] >= APP_FD_COUNT) {
        return -EMFILE;
    }
    slot = pipe_create();
    if (slot < 0) {
        return slot;
    }
    entries[descriptors[0]] = (struct app_descriptor){FD_PIPE_READ, (uint8_t)slot};
    entries[descriptors[1]] = (struct app_descriptor){FD_PIPE_WRITE, (uint8_t)slot};
    exec_copy_to(segment, offset, descriptors, sizeof descriptors);
    return 0;
}

/** Copy to the requested or lowest free slot, closing a replaced destination. */
static int16_t duplicate(uint16_t old, uint16_t target, int exact)
{
    const struct app_descriptor *source = find_file(old);
    struct app_descriptor *destination;

    if (source == 0 || (exact && target >= APP_FD_COUNT)) {
        return -EBADF;
    }
    if (!exact) {
        target = free_descriptor(0);
        if (target >= APP_FD_COUNT) {
            return -EMFILE;
        }
    }
    if (old != target) {
        destination = &syscall_active->descriptors[target];
        hold_file(source);
        close_file(destination);
        *destination = *source;
    }
    return (int16_t)target;
}

/** Move the heap end without entering static data, the stack, or its live frame. */
static int16_t set_break(int32_t offset, uint16_t frame)
{
    if (offset < syscall_active->heap_floor || offset > syscall_active->heap_ceiling || offset > frame) {
        return -ENOMEM;
    }
    syscall_active->program_break = (uint16_t)offset;
    return 0;
}

/** Apply a signed increment and write the old break back only on success. */
static int16_t change_break(int16_t increment, uint16_t pointer, uint16_t segment,
                            uint16_t frame)
{
    uint16_t previous = syscall_active->program_break;
    int16_t result;

    if (!user_range(segment, pointer, sizeof previous)) {
        return -EFAULT;
    }
    result = set_break((int32_t)previous + increment, frame);
    if (result == 0) {
        exec_copy_to(segment, pointer, &previous, sizeof previous);
    }
    return result;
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
    case VFS_READ_ONLY:
        return -EROFS;
    case VFS_NO_SPACE:
        return -ENOSPC;
    case VFS_FILE_LIMIT:
        return -EFBIG;
    case VFS_EXISTS:
        return -EEXIST;
    case VFS_SHORT_BUFFER:
        return -ERANGE;
    case VFS_INVALID:
        return -EINVAL;
    case VFS_BUSY:
        return -EBUSY;
    case VFS_NOT_EMPTY:
        return -ENOTEMPTY;
    case VFS_TOO_MANY_LINKS:
        return -EMLINK;
    default:
        return -EIO;
    }
}

/** Copy a near pathname to scratch before passing it to the filesystem. */
static int16_t copy_path(uint16_t segment, uint16_t offset, const char **result)
{
    uint16_t limit;
    uint16_t length;
    char *path = (char *)transfer;
    if (offset == 0 || !user_range(segment, offset, 1)) {
        return -EFAULT;
    }

    limit = syscall_active->data_extent - offset;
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
    *result = path;
    return 0;
}

/** Open a pathname from the application segment and reserve a file description. */
static int16_t open_file(uint16_t offset, uint16_t flags, uint16_t mode, uint16_t segment)
{
    uint16_t slot;
    uint16_t table;
    uint16_t descriptor;
    struct app_descriptor *entries = syscall_active->descriptors;
    const char *path;
    enum vfs_status status;
    int16_t result;

    if ((flags & VFS_ACCESS) == VFS_ACCESS ||
        ((flags & VFS_TRUNCATE) && (flags & VFS_ACCESS) == VFS_READ) ||
        ((flags & VFS_DIRECTORY) && (flags & (VFS_ACCESS | VFS_CREATE | VFS_TRUNCATE))) ||
        flags & ~(VFS_ACCESS | VFS_CREATE | VFS_EXCLUSIVE | VFS_TRUNCATE |
                  VFS_APPEND | VFS_DIRECTORY | OPEN_NOCTTY | OPEN_NONBLOCK)) {
        return -EINVAL;
    }
    result = copy_path(segment, offset, &path);
    if (result < 0) {
        return result;
    }

    descriptor = free_descriptor(0);
    if (descriptor >= APP_FD_COUNT) {
        return -EMFILE;
    }
    for (table = 0; table < PROCESS_LIMIT; ++table) {
        status = vfs_open_at(&files[table], syscall_active->cwd, path, flags, mode, &slot);
        if (status == VFS_OK) {
            slot += table * VFS_DESCRIPTOR_COUNT;
            file_refs[slot] = 1;
            entries[descriptor].slot = (uint8_t)slot;
            entries[descriptor].kind = FD_FILE;
            return (int16_t)descriptor;
        }
        if (status != VFS_TABLE_FULL) {
            return vfs_error(status);
        }
    }
    return -ENFILE;
}

/** Load a new image through a temporary handle, leaving application slots alone. */
static int16_t replace_program(uint16_t pathname, uint16_t startup, uint16_t length,
                               uint16_t segment)
{
    struct vfs_table loader = {0};
    struct exec_image image;
    const char *path;
    uint16_t descriptor;
    enum vfs_status opened;
    enum exec_status status;
    int16_t result = copy_path(segment, pathname, &path);

    if (result < 0) {
        return result;
    }
    if (!user_range(segment, startup, length)) {
        return -EFAULT;
    }
    vfs_mount(&loader, files[0].driver, files[0].volume);
    opened = vfs_open_at(&loader, syscall_active->cwd, path, VFS_REGULAR, 0, &descriptor);
    if (opened != VFS_OK) {
        return vfs_error(opened);
    }
    status = exec_prepare(&loader, descriptor, segment, startup, length, &image);
    vfs_close(&loader, descriptor);
    switch (status) {
    case EXEC_OK:
        process_replace(&image);
    case EXEC_BAD_IMAGE:
        return -ENOEXEC;
    case EXEC_NO_MEMORY:
        return -ENOMEM;
    case EXEC_ARGUMENT_LIMIT:
        return -E2BIG;
    case EXEC_BAD_ARGUMENTS:
        return -EINVAL;
    default:
        return -EIO;
    }
}

/** Change only the calling process's working directory. */
static int16_t change_dir(uint16_t offset, uint16_t segment)
{
    const char *path;
    int16_t result = copy_path(segment, offset, &path);
    enum vfs_status status;

    if (result < 0) {
        return result;
    }
    status = vfs_chdir(&files[0], &syscall_active->cwd, path);
    return status == VFS_OK ? 0 : vfs_error(status);
}

/**
 * @brief Checks foreground references outside the table used for removal.
 * @param[in] inode Directory inode on the foreground volume.
 * @return Nonzero if a live process uses or has opened the directory.
 */
static int directory_busy(uint16_t inode)
{
    unsigned table;

    if (process_uses_directory(inode)) {
        return 1;
    }
    for (table = 1; table < PROCESS_LIMIT; ++table) {
        if (vfs_is_open(&files[table], inode)) {
            return 1;
        }
    }
    return 0;
}

static int16_t mutate_directory(uint16_t offset, uint16_t mode, uint16_t segment, int remove)
{
    const char *path;
    int16_t result = copy_path(segment, offset, &path);
    uint16_t cwd = syscall_active->cwd;
    enum vfs_status status;

    if (result < 0) {
        return result;
    }
    status = remove ? vfs_rmdir(&files[0], cwd, path, directory_busy) :
                      vfs_mkdir(&files[0], cwd, path, mode);
    return status == VFS_OK ? 0 : vfs_error(status);
}

/**
 * @brief Writes the 32-byte near ABI record to a validated result buffer.
 *
 * MINIX V1 stores one timestamp, so it supplies all three time fields.
 *
 * @param[in] segment Application data segment.
 * @param[in] pointer Validated offset of the result buffer.
 * @param[in] volume Device ID to report for the inode.
 * @param[in] metadata Filesystem or descriptor metadata.
 * @return Zero after copying the record.
 */
static int16_t return_metadata(uint16_t segment, uint16_t pointer, uint16_t volume,
                               const struct vfs_metadata *metadata)
{
    uint16_t low_time = (uint16_t)metadata->modified;
    uint16_t high_time = (uint16_t)(metadata->modified >> 16);
    uint16_t record[] = {
        volume, metadata->inode, 0, metadata->mode, metadata->links,
        metadata->uid, metadata->gid, metadata->device,
        (uint16_t)metadata->size, (uint16_t)(metadata->size >> 16),
        low_time, high_time, low_time, high_time, low_time, high_time,
    };

    _Static_assert(sizeof record == STAT_BYTES, "Invalid stat record size");
    exec_copy_to(segment, pointer, record, sizeof record);
    return 0;
}

static int16_t stat_path(uint16_t offset, uint16_t pointer, uint16_t segment, int follow)
{
    struct vfs_metadata metadata;
    const char *path;
    int16_t result = copy_path(segment, offset, &path);
    enum vfs_status status;

    if (result < 0) {
        return result;
    }
    if (pointer == 0 || !user_range(segment, pointer, STAT_BYTES)) {
        return -EFAULT;
    }
    status = vfs_stat(&files[0], syscall_active->cwd, path, &metadata);
    if (status != VFS_OK) {
        return vfs_error(status);
    }
    if (follow && (metadata.mode & MODE_TYPE) == MODE_SYMLINK) {
        return -ENOSYS;
    }
    return return_metadata(segment, pointer, DATA_VOLUME_ID, &metadata);
}

static int16_t stat_descriptor(uint16_t descriptor, uint16_t pointer, uint16_t segment)
{
    const struct app_descriptor *file = find_file(descriptor);
    struct vfs_metadata metadata = {0};
    enum vfs_status status;

    if (file == 0) {
        return -EBADF;
    }
    if (pointer == 0 || !user_range(segment, pointer, STAT_BYTES)) {
        return -EFAULT;
    }
    if (file->kind == FD_FILE) {
        status = vfs_fstat(&files[file->slot / VFS_DESCRIPTOR_COUNT],
                           file->slot % VFS_DESCRIPTOR_COUNT, &metadata);
        return status == VFS_OK ?
               return_metadata(segment, pointer, DATA_VOLUME_ID, &metadata) : vfs_error(status);
    }
    if (is_pipe(file)) {
        metadata.inode = 2u + file->slot;
        metadata.mode = MODE_PIPE;
    } else {
        metadata.inode = 1u;
        metadata.mode = MODE_TERMINAL;
    }
    return return_metadata(segment, pointer, 0, &metadata);
}

/** Copy the whole path on success, leaving the caller's buffer alone on error. */
static int16_t get_working_dir(uint16_t pointer, uint16_t size, uint16_t segment)
{
    const char *text = (char *)transfer;
    uint16_t length = 0;
    enum vfs_status status;

    if (size == 0) {
        return -EINVAL;
    }
    if (pointer == 0 || !user_range(segment, pointer, size)) {
        return -EFAULT;
    }
    status = vfs_getcwd(&files[0], syscall_active->cwd, (char *)transfer,
                        size < SCRATCH_BYTES ? size : SCRATCH_BYTES);
    if (status != VFS_OK) {
        return vfs_error(status);
    }
    do {
        ++length;
    } while (text[length - 1u] != 0);
    exec_copy_to(segment, pointer, transfer, length);
    return (int16_t)length;
}

/** Return one record in the native or legacy directory ABI. */
static int16_t read_directory(const struct app_descriptor *file, uint16_t pointer,
                              uint16_t segment, uint16_t name_limit)
{
    struct {
        uint32_t inode;
        uint32_t offset;
        uint16_t length;
        char name[VFS_NAME_MAX + 1u];
    } record;
    struct vfs_dirent entry;
    uint16_t length;
    enum vfs_status status;

    if (file->kind != FD_FILE) {
        return -ENOTDIR;
    }
    if (pointer == 0 || !user_range(segment, pointer, 12u + name_limit)) {
        return -EFAULT;
    }
    status = vfs_next(&files[file->slot / VFS_DESCRIPTOR_COUNT],
                      file->slot % VFS_DESCRIPTOR_COUNT, &entry);
    if (status != VFS_OK) {
        return status == VFS_END ? 0 : vfs_error(status);
    }
    record.inode = entry.inode;
    record.offset = entry.offset;
    for (length = 0; length < name_limit && entry.name[length] != 0; ++length) {
        record.name[length] = entry.name[length];
    }
    record.name[length] = 0;
    record.length = length;
    exec_copy_to(segment, pointer, &record, 11u + length);
    return 1;
}

/** Transfer through a pipe, retaining a caller's frame if it has to wait. */
static int16_t transfer_pipe(const struct app_descriptor *file, uint16_t offset,
                             uint16_t count, uint16_t segment, uint16_t frame)
{
    struct pipe_io io = {segment, offset, count, 0, file->slot, (uint8_t)endpoint(file)};

    return process_pipe(&io, frame);
}

/** Copy terminal, pipe, or file data into a validated application buffer. */
static int16_t read_descriptor(const struct app_descriptor *file, uint16_t offset,
                               uint16_t count, uint16_t segment, uint16_t frame)
{
    uint16_t total = 0;
    uint16_t chunk;
    uint16_t received;
    enum vfs_status status;

    if (file->kind == FD_OUTPUT || file->kind == FD_PIPE_WRITE ||
        (file->kind == FD_FILE &&
         !vfs_can_read(&files[file->slot / VFS_DESCRIPTOR_COUNT], file->slot % VFS_DESCRIPTOR_COUNT))) {
        return -EBADF;
    }
    if (count == 0) {
        return 0;
    }
    if (!user_range(segment, offset, count)) {
        return -EFAULT;
    }
    if (file->kind == FD_INPUT) {
        const uint8_t *bytes;

        received = tty_read(&bytes, count);
        if (received != 0) {
            exec_copy_to(segment, offset, bytes, received);
        }
        return (int16_t)received;
    }
    if (count > INT16_MAX) {
        count = INT16_MAX;
    }
    if (file->kind == FD_PIPE_READ) {
        return transfer_pipe(file, offset, count, segment, frame);
    }
    while (total < count) {
        chunk = count - total;
        if (chunk > SCRATCH_BYTES) {
            chunk = SCRATCH_BYTES;
        }
        status = vfs_read(&files[file->slot / VFS_DESCRIPTOR_COUNT], file->slot % VFS_DESCRIPTOR_COUNT,
                          transfer, chunk, &received);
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

/** Write a near application buffer to a file, pipe, or the console. */
static int16_t write_file(const struct app_descriptor *file, uint16_t offset,
                          uint16_t count, uint16_t segment, uint16_t frame)
{
    uint16_t remaining;
    uint16_t chunk;
    enum vfs_status status;

    if (file->kind == FD_INPUT || file->kind == FD_PIPE_READ ||
        (file->kind == FD_FILE &&
         !vfs_can_write(&files[file->slot / VFS_DESCRIPTOR_COUNT], file->slot % VFS_DESCRIPTOR_COUNT))) {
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
    if (file->kind == FD_PIPE_WRITE) {
        return transfer_pipe(file, offset, count, segment, frame);
    }
    remaining = count;
    while (remaining != 0) {
        chunk = remaining < SCRATCH_BYTES ? remaining : SCRATCH_BYTES;
        exec_copy_from(transfer, segment, offset, chunk);
        if (file->kind == FD_FILE) {
            status = vfs_write(&files[file->slot / VFS_DESCRIPTOR_COUNT], file->slot % VFS_DESCRIPTOR_COUNT,
                               transfer, chunk);
            if (status != VFS_OK) {
                return remaining != count ? (int16_t)(count - remaining) : vfs_error(status);
            }
        } else {
            tty_write(transfer, chunk);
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
    status = vfs_seek_bounded(&files[file->slot / VFS_DESCRIPTOR_COUNT], file->slot % VFS_DESCRIPTOR_COUNT,
                              offset, origin, INT32_MAX, &position);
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

/** Dispatch INT 80h with the caller's registers and saved stack frame offset. */
int16_t exec_syscall(uint16_t number, uint16_t bx, uint16_t cx, uint16_t dx, uint16_t ds,
                     uint16_t frame)
{
    struct app_descriptor *file;
    uint16_t parent;
    int16_t pid;

    switch (number) {
    case 1:
        process_exit(bx);
    case 2:
        return process_fork(frame);
    case 5:
        return open_file(bx, cx, dx, ds);
    case 7:
        if (cx != 0 && !user_range(ds, cx, sizeof(uint16_t))) {
            return -EFAULT;
        }
        return process_wait((int16_t)bx, cx, dx, frame);
    case 11:
        return replace_program(bx, cx, dx, ds);
    case 12:
        return change_dir(bx, ds);
    case 17:
        return set_break(bx, frame);
    case 18:
        return stat_path(bx, cx, ds, 1);
    case 20:
        if (bx != 0 && !user_range(ds, bx, sizeof parent)) {
            return -EFAULT;
        }
        pid = process_id(&parent);
        if (bx != 0) {
            exec_copy_to(ds, bx, &parent, sizeof parent);
        }
        return pid;
    case 28:
        return stat_descriptor(bx, cx, ds);
    case 36:
        /* Floppy writes complete synchronously. */
        return 0;
    case 39:
        return mutate_directory(bx, cx, ds, 0);
    case 40:
        return mutate_directory(bx, 0, ds, 1);
    case 41:
        return duplicate(bx, 0, 0);
    case 42:
        return open_pipe(ds, bx);
    case 45:
        return duplicate(bx, cx, 1);
    case 57:
        return stat_path(bx, cx, ds, 0);
    case 69:
        return change_break((int16_t)bx, cx, ds, frame);
    case 256:
        return get_working_dir(bx, cx, ds);
    default:
        break;
    }
    if (number != 3 && number != 4 && number != 6 && number != 19 && number != 64 && number != 257) {
        return -ENOSYS;
    }
    file = find_file(bx);
    if (file == 0) {
        return -EBADF;
    }
    switch (number) {
    case 3:
        return read_descriptor(file, cx, dx, ds, frame);
    case 4:
        return write_file(file, cx, dx, ds, frame);
    case 64:
        return read_directory(file, cx, ds, 26);
    case 257:
        return read_directory(file, cx, ds, VFS_NAME_MAX);
    case 6:
        close_file(file);
        return 0;
    default:
        return seek_file(file, cx, dx, ds);
    }
}
