/**
 * @file syscall.c
 * @brief Dispatches native system calls and checks accesses to the caller's
 * data segment.
 */

#include "syscall.h"
#include "../LibC/include/fcntl.h"
#include "../LibC/include/sys/event_timer.h"
#include "../LibC/include/sys/mount.h"
#include "Clipboard/clipboard.h"
#include "Input/Mouse/mouse.h"
#include "Resources/cache.h"
#include "exec.h"
#include "power.h"
#include "process.h"
#include "rtc.h"
#include "tty.h"
#include "video.h"

/**
 * @brief Capacity of the shared syscall transfer buffer in bytes.
 */
#define SCRATCH_BYTES 512u
/**
 * @brief Maximum syscall pathname size including its terminator.
 */
#define PATH_BYTES SCRATCH_BYTES
/** @brief MINIX V1 symbolic link target capacity, including the terminator. */
#define LINK_TEXT_BYTES 1024u

/** @brief The caller lacks permission for this operation. */
#define EPERM 1
/**
 * @brief No entry matches the pathname.
 */
#define ENOENT 2
/**
 * @brief A device transfer failed.
 */
#define EIO 5
/**
 * @brief The argument and environment block exceeds the available space.
 */
#define E2BIG 7
/**
 * @brief The executable format or layout is invalid.
 */
#define ENOEXEC 8
/**
 * @brief The descriptor is closed or lacks the required access.
 */
#define EBADF 9
/** @brief An expected file or clipboard snapshot changed. */
#define EAGAIN 11
/**
 * @brief The requested memory cannot be allocated.
 */
#define ENOMEM 12
/**
 * @brief A user address lies outside the accessible data segment.
 */
#define EFAULT 14
/**
 * @brief A live reference prevents the operation.
 */
#define EBUSY 16
/**
 * @brief The requested new name already exists.
 */
#define EEXIST 17
/** @brief The operation would move a name between filesystem volumes. */
#define EXDEV 18
/**
 * @brief A pathname component or descriptor must name a directory.
 */
#define ENOTDIR 20
/**
 * @brief A regular-file operation encountered a directory.
 */
#define EISDIR 21
/**
 * @brief An argument is invalid for this operation.
 */
#define EINVAL 22
/**
 * @brief The system has no free open-file or pipe slots.
 */
#define ENFILE 23
/**
 * @brief The process has no free descriptor slots.
 */
#define EMFILE 24
/**
 * @brief The operation exceeds the file size limit.
 */
#define EFBIG 27
/**
 * @brief The volume has no space for the allocation.
 */
#define ENOSPC 28
/**
 * @brief The descriptor does not support seeking.
 */
#define ESPIPE 29
/**
 * @brief The mounted volume cannot be modified.
 */
#define EROFS 30
/**
 * @brief Adding another link would exceed the inode's limit.
 */
#define EMLINK 31
/**
 * @brief The result does not fit in the supplied buffer.
 */
#define ERANGE 34
/**
 * @brief A path or component exceeds its byte limit.
 */
#define ENAMETOOLONG 36
/**
 * @brief The requested operation is unimplemented.
 */
#define ENOSYS 38
/**
 * @brief A directory proposed for removal still contains children.
 */
#define ENOTEMPTY 39
/** @brief The pathname traversed too many symbolic links. */
#define ELOOP 40

/**
 * @brief Controlling-terminal flag accepted by the native open ABI.
 */
#define OPEN_NOCTTY 0400u
/**
 * @brief Nonblocking flag accepted by the native open ABI.
 */
#define OPEN_NONBLOCK 04000u
/**
 * @brief Character-device mode reported for a console descriptor.
 */
#define MODE_TERMINAL 0020600u
/**
 * @brief FIFO mode reported for a pipe descriptor.
 */
#define MODE_PIPE 0010600u
/**
 * @brief Size of the packed native stat record in bytes.
 */
#define STAT_BYTES 32u

/**
 * @brief Resource bound to an application descriptor slot.
 */
enum descriptor_kind {
    FD_FREE,       ///< Slot available for reuse.
    FD_INPUT,      ///< Terminal input.
    FD_OUTPUT,     ///< Terminal output.
    FD_FILE,       ///< Open VFS file description.
    FD_PIPE_READ,  ///< Read end of a pipe.
    FD_PIPE_WRITE, ///< Write end of a pipe.
};

/**
 * @brief Copy a syscall result to the validated application range.
 *
 * @param[in] segment Destination segment address.
 * @param[in] offset Destination byte offset.
 * @param[in] data Kernel source buffer.
 * @param[in] count Number of bytes to copy.
 */
extern void exec_copy_to(uint16_t segment, uint16_t offset, const void *data, uint16_t count);
/**
 * @brief Fetch syscall arguments or bytes from application memory.
 *
 * @param[out] data Kernel destination buffer.
 * @param[in] segment Source segment.
 * @param[in] offset Source byte offset.
 * @param[in] count Number of bytes to copy.
 */
extern void exec_copy_from(void *data, uint16_t segment, uint16_t offset, uint16_t count);

/** @brief BIOS unit that loaded the kernel. */
extern uint8_t boot_drive;
/** @brief BIOS unit holding the selected MINIX volume. */
extern uint8_t volume_drive;

/**
 * @brief Read the BIOS capacity and prepare CHS addressing for a drive.
 *
 * @param[in] drive BIOS unit number.
 * @return Sector count, or zero if geometry is unavailable.
 */
extern uint32_t bios_media_size(uint16_t drive);
/**
 * @brief Transfer an absolute sector using the prepared BIOS geometry.
 *
 * @param[in] drive BIOS unit number.
 * @param[in] sector Zero-based 512-byte sector.
 * @param[in,out] buffer Kernel buffer with room for one sector.
 * @param[in] write Nonzero for a write, zero for a read.
 * @return One on success, zero on transfer failure or -1 after a media change.
 */
extern int16_t bios_media_transfer(uint16_t drive, uint32_t sector, void *buffer, uint16_t write);
/** @brief Return one if the BIOS diskette change line confirms the same disk. */
extern uint16_t bios_media_unchanged(uint16_t drive);

struct syscall_state *syscall_active;

/**
 * @brief VFS tables holding the group's shared open descriptions.
 */
static struct vfs_table files[PROCESS_LIMIT];
/**
 * @brief Number of process descriptors referencing each open description.
 */
static uint8_t file_refs[PROCESS_LIMIT * VFS_DESCRIPTOR_COUNT];
/**
 * @brief Borrowed scratch buffer supplied when the foreground group starts.
 */
static uint8_t *transfer;
/** @brief Disable graphics and external media writes for the active group. */
static uint16_t safe_session;

/** @brief Exclusive owners of diskette B and the first two fixed drives. */
static struct syscall_state *media_owner[3];
/** @brief A changed diskette stays inaccessible until the current lock ends. */
static uint8_t diskette_changed;
/** @brief Process holding the VGA display, or null when the console owns it. */
static struct syscall_state *display_owner;

/** @brief Restore the console if the running process owns the display. */
static void close_display(void) {
    if (display_owner == syscall_active) {
        mouse_end();
        screen_restore();
        display_owner = 0;
    }
}

/** @brief Release external media when the current process exits or execs. */
static void release_media(void) {
    unsigned index;
    for (index = 0; index < sizeof media_owner / sizeof *media_owner; ++index) {
        if (media_owner[index] == syscall_active)
            media_owner[index] = 0;
    }
}

void syscall_begin(const struct vfs_table *mount, uint8_t *scratch, uint16_t safe) {
    vfs_mount(&files[0], mount->driver, mount->volume);
    mount_set_root(&files[0]);
    syscall_active->descriptors[0].kind = FD_INPUT;
    syscall_active->descriptors[1].kind = FD_OUTPUT;
    syscall_active->descriptors[2].kind = FD_OUTPUT;
    transfer = scratch;
    safe_session = safe;
    tty_reset();
}

void syscall_set_memory(uint16_t segment, uint16_t extent, uint16_t data_end, uint16_t heap_limit)
{
    release_media();
    close_display();
    syscall_active->data_segment = segment;
    syscall_active->data_extent = extent;
    syscall_active->heap_floor = data_end;
    syscall_active->heap_ceiling = heap_limit;
    syscall_active->program_break = (data_end + 1u) & 0xfffeu;
}

/**
 * @brief Check whether a descriptor names either end of a pipe.
 *
 * @param[in] file Descriptor binding in the active process.
 * @return Nonzero for a pipe binding.
 */
static int is_pipe(const struct app_descriptor *file)
{
    return file->kind == FD_PIPE_READ || file->kind == FD_PIPE_WRITE;
}

/**
 * @brief Select the direction of a pipe binding.
 *
 * @param[in] file Descriptor binding in the active process.
 * @return PIPE_READ or PIPE_WRITE.
 */
static enum pipe_direction endpoint(const struct app_descriptor *file)
{
    return file->kind == FD_PIPE_WRITE ? PIPE_WRITE : PIPE_READ;
}

/**
 * @brief Hold the shared file position or pipe end represented by a copied
 * descriptor.
 *
 * @param[in] file Descriptor binding in the active process.
 */
static void hold_file(const struct app_descriptor *file)
{
    if (file->kind == FD_FILE) {
        ++file_refs[file->slot];
    } else if (is_pipe(file)) {
        pipe_hold(file->slot, endpoint(file));
    }
}

/**
 * @brief Release the underlying file or pipe reference and free the binding.
 *
 * @param[in,out] file Descriptor being closed.
 * @return VFS_OK, or a filesystem error after releasing the binding.
 */
static enum vfs_status close_file(struct app_descriptor *file) {
    enum vfs_status status = VFS_OK;

    if (is_pipe(file)) {
        pipe_drop(file->slot, endpoint(file));
        file->kind = FD_FREE;
        process_service_pipes();
        return VFS_OK;
    }
    if (file->kind == FD_FILE && --file_refs[file->slot] == 0) {
        status =
            vfs_close(&files[file->slot / VFS_DESCRIPTOR_COUNT], file->slot % VFS_DESCRIPTOR_COUNT);
    }
    file->kind = FD_FREE;
    return status;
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

    release_media();
    close_display();
    for (index = 0; index < APP_FD_COUNT; ++index) {
        close_file(&syscall_active->descriptors[index]);
    }
}

void syscall_end(void)
{
    vfs_unmount(&files[0]);
    transfer = 0;
    safe_session = 0;
}

/**
 * @brief Look up an occupied application descriptor.
 *
 * @param[in] descriptor Application descriptor number.
 * @return Borrowed binding, or null for a closed or out-of-range descriptor.
 */
static struct app_descriptor *find_file(uint16_t descriptor)
{
    if (descriptor >= APP_FD_COUNT || syscall_active->descriptors[descriptor].kind == FD_FREE) {
        return 0;
    }
    return &syscall_active->descriptors[descriptor];
}

/**
 * @brief Find the lowest unused slot at or above the start index.
 *
 * @param[in] first First descriptor index to consider.
 * @return Free slot index, or APP_FD_COUNT when the table is exhausted.
 */
static uint16_t free_descriptor(uint16_t first)
{
    while (first < APP_FD_COUNT && syscall_active->descriptors[first].kind != FD_FREE) {
        ++first;
    }
    return first;
}

/**
 * @brief Check that a byte range lies within the active data allocation.
 *
 * @param[in] segment Caller's data segment.
 * @param[in] offset Near offset in caller data.
 * @param[in] count Transfer length in bytes.
 * @return Nonzero for a valid range.
 */
static uint16_t user_range(uint16_t segment, uint16_t offset, uint16_t count)
{
    return segment == syscall_active->data_segment && offset < syscall_active->data_extent &&
           count <= syscall_active->data_extent - offset;
}

/**
 * @brief Reserve both descriptors before publishing a new pipe.
 *
 * @param[in] segment Caller's data segment.
 * @param[in] offset Near offset for two output descriptor words.
 * @return Zero on success or a negative errno value.
 */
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
    entries[descriptors[0]] = (struct app_descriptor){FD_PIPE_READ, (uint8_t)slot, 0};
    entries[descriptors[1]] = (struct app_descriptor){FD_PIPE_WRITE, (uint8_t)slot, 0};
    exec_copy_to(segment, offset, descriptors, sizeof descriptors);
    return 0;
}

/**
 * @brief Copy to the requested or lowest free slot, closing a replaced
 * destination.
 *
 * @param[in] old Open source descriptor.
 * @param[in] target Exact destination or first slot to search.
 * @param[in] exact Nonzero to replace target, zero to find a free slot.
 * @return New descriptor or a negative errno value.
 */
static int16_t duplicate(uint16_t old, uint16_t target, int exact)
{
    const struct app_descriptor *source = find_file(old);
    struct app_descriptor *destination;

    if (source == 0 || (exact && target >= APP_FD_COUNT)) {
        return -EBADF;
    }
    if (!exact) {
        if (target >= APP_FD_COUNT)
            return -EINVAL;
        target = free_descriptor(target);
        if (target >= APP_FD_COUNT) {
            return -EMFILE;
        }
    }
    if (old != target) {
        destination = &syscall_active->descriptors[target];
        hold_file(source);
        close_file(destination);
        *destination = *source;
        destination->flags = 0;
    }
    return (int16_t)target;
}

/**
 * @brief Apply a descriptor command to the active process's table.
 *
 * @param[in] fd Source descriptor.
 * @param[in] command Descriptor operation from CX.
 * @param[in] argument Minimum duplicate number or descriptor flags from DX.
 * @return The command result or a negative errno value.
 */
static int16_t control_descriptor(uint16_t fd, uint16_t command, uint16_t argument) {
    struct app_descriptor *file = find_file(fd);
    if (!file)
        return -EBADF;
    switch (command) {
        case F_DUPFD:
            return duplicate(fd, argument, 0);
        case F_GETFD:
            return file->flags;
        case F_SETFD:
            file->flags = argument & FD_CLOEXEC;
            return 0;
        case F_GETFL:
            if (!is_pipe(file))
                return -EINVAL;
            return (endpoint(file) == PIPE_WRITE ? O_WRONLY : O_RDONLY) |
                   (pipe_nonblocking(file->slot, endpoint(file)) ? O_NONBLOCK : 0);
        case F_SETFL:
            if (!is_pipe(file))
                return -EINVAL;
            pipe_set_nonblocking(file->slot, endpoint(file), argument & O_NONBLOCK);
            return 0;
        default:
            return -EINVAL;
    }
}

/**
 * @brief Move the heap end without entering static data, the stack, or its
 * live frame.
 *
 * @param[in] offset Requested first byte beyond the heap.
 * @param[in] frame Near offset of the saved application register frame.
 * @return Zero on success or a negative errno value.
 */
static int16_t set_break(int32_t offset, uint16_t frame)
{
    if (offset < syscall_active->heap_floor || offset > syscall_active->heap_ceiling || offset > frame) {
        return -ENOMEM;
    }
    syscall_active->program_break = (uint16_t)offset;
    return 0;
}

/**
 * @brief Apply a signed increment and write the old break back only on
 * success.
 *
 * @param[in] increment Signed change in bytes.
 * @param[in] pointer Near offset for the previous break.
 * @param[in] segment Caller's data segment.
 * @param[in] frame Near offset of the saved application register frame.
 * @return Zero on success or a negative errno value.
 */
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

/**
 * @brief Translate a VFS failure to the syscall error convention.
 *
 * @param[in] status Failing VFS operation's status.
 * @return Negative errno value, defaulting to -EIO.
 */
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
    case VFS_PERMISSION:
        return -EPERM;
    case VFS_LINK_LOOP:
        return -ELOOP;
    default:
        return -EIO;
    }
}

/**
 * @brief Copy a nonempty NUL-terminated string from application data.
 *
 * @param[in] segment Caller's data segment.
 * @param[in] offset Near offset in caller data.
 * @param[out] path Destination with room for capacity bytes.
 * @param[in] capacity Destination size in bytes, including the terminator.
 * @return Zero on success or a negative errno value.
 */
static int16_t copy_path_into(uint16_t segment, uint16_t offset, char *path, uint16_t capacity) {
    uint16_t limit;
    uint16_t length;

    if (offset == 0 || !user_range(segment, offset, 1)) {
        return -EFAULT;
    }

    limit = syscall_active->data_extent - offset;
    if (limit > capacity) {
        limit = capacity;
    }
    exec_copy_from(path, segment, offset, limit);
    for (length = 0; length < limit && path[length] != 0; ++length) {
    }
    if (length == limit) {
        return limit < capacity ? -EFAULT : -ENAMETOOLONG;
    }
    if (length == 0) {
        return -ENOENT;
    }
    return 0;
}

/**
 * @brief Borrow a copied pathname from the shared syscall transfer buffer.
 *
 * @param[in] segment Caller's data segment.
 * @param[in] offset Near offset in caller data.
 * @param[out] result Pathname valid until the buffer is reused, on success.
 * @return Zero on success or a negative errno value.
 */
static int16_t copy_path(uint16_t segment, uint16_t offset, const char **result) {
    int16_t status = copy_path_into(segment, offset, (char *)transfer, PATH_BYTES);

    if (status == 0) {
        *result = (const char *)transfer;
    }
    return status;
}

/**
 * @brief Obtain a driver-local path and check that its volume is still accessible.
 * @param[in] cwd Directory anchor for relative names.
 * @param[in] path NUL-terminated pathname in the native namespace.
 * @param[in] lookup Handling of a final link or mount point.
 * @param[out] route Driver, start directory and path on success.
 * @return The path resolution or media status.
 */
static enum vfs_status route_path(struct mount_location cwd, const char *path,
                                  enum mount_lookup lookup, struct mount_path *route) {
    enum vfs_status status = mount_resolve(cwd, path, lookup, route);
    return status == VFS_OK ? mount_ready(route->start.volume) : status;
}

/**
 * @brief Identify the volume that owns an open file description.
 * @param[in] file Binding of a native file or directory descriptor.
 * @return Native volume slot for the description.
 */
static uint16_t file_volume(const struct app_descriptor *file) {
    return mount_number(vfs_descriptor_mount(&files[file->slot / VFS_DESCRIPTOR_COUNT],
                                             file->slot % VFS_DESCRIPTOR_COUNT));
}

const struct vfs_descriptor *resource_file(uint8_t slot) {
    return &files[slot / VFS_DESCRIPTOR_COUNT].files[slot % VFS_DESCRIPTOR_COUNT];
}

void resource_file_hold(uint8_t slot) {
    ++file_refs[slot];
}

void resource_file_drop(uint8_t slot) {
    struct app_descriptor file = {.kind = FD_FILE, .slot = slot};
    close_file(&file);
}

int16_t resource_file_ready(uint8_t slot) {
    enum vfs_status status = mount_ready(mount_number(resource_file(slot)->mount));
    return status == VFS_OK ? 0 : vfs_error(status);
}

/**
 * @brief Validate an asset range before the cache retains its backing descriptor.
 * @param[in] descriptor Descriptor in the calling process.
 * @param[in] pointer Near address of the requested range.
 * @param[in] segment Caller's data segment.
 * @return Positive handle or negative errno.
 */
static int16_t bind_resource(uint16_t descriptor, uint16_t pointer, uint16_t segment) {
    const struct app_descriptor *file = find_file(descriptor);
    if (!file || file->kind != FD_FILE)
        return -EBADF;
    if (!pointer || !user_range(segment, pointer, sizeof(struct resource_range)))
        return -EFAULT;

    uint8_t slot = file->slot;
    struct vfs_table *table = &files[slot / VFS_DESCRIPTOR_COUNT];
    uint16_t index = slot % VFS_DESCRIPTOR_COUNT;
    if (!vfs_can_read(table, index))
        return -EBADF;
    int16_t ready = resource_file_ready(slot);
    if (ready < 0)
        return ready;
    struct vfs_metadata info;
    enum vfs_status status = vfs_fstat(table, index, &info);
    if (status != VFS_OK)
        return vfs_error(status);

    struct resource_range range;
    exec_copy_from(&range, segment, pointer, sizeof range);
    if ((info.mode & 0170000u) != 0100000u || !range.bytes || range.offset > info.size ||
        info.size - range.offset < range.bytes)
        return -EINVAL;
    return resource_bind(syscall_active, slot, &range);
}

/**
 * @brief Open a pathname from the application segment and reserve a file
 * description.
 *
 * @param[in] cwd Directory anchor for relative paths.
 * @param[in] offset Near offset in caller data.
 * @param[in] flags Access and creation flags.
 * @param[in] mode Permission bits used for creation.
 * @param[in] segment Caller's data segment.
 * @return New descriptor or a negative errno value.
 */
static int16_t open_file(struct mount_location cwd, uint16_t offset, uint16_t flags, uint16_t mode,
                         uint16_t segment) {
    uint16_t slot;
    uint16_t table;
    uint16_t descriptor;
    struct app_descriptor *entries = syscall_active->descriptors;
    struct mount_path route;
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
    status = route_path(cwd, path,
                        (flags & (VFS_CREATE | VFS_EXCLUSIVE)) == (VFS_CREATE | VFS_EXCLUSIVE)
                            ? MOUNT_NOFOLLOW
                            : MOUNT_FOLLOW,
                        &route);
    if (status != VFS_OK)
        return vfs_error(status);
    for (table = 0; table < PROCESS_LIMIT; ++table) {
        status = vfs_open_on(&files[table], route.table, route.start.inode, route.path, flags, mode,
                             &slot);
        if (status == VFS_OK) {
            slot += table * VFS_DESCRIPTOR_COUNT;
            file_refs[slot] = 1;
            entries[descriptor] = (struct app_descriptor){FD_FILE, (uint8_t)slot, 0};
            return (int16_t)descriptor;
        }
        if (status != VFS_TABLE_FULL) {
            return vfs_error(status);
        }
    }
    return -ENFILE;
}

/**
 * @brief Load a new image through a temporary handle, leaving application
 * slots alone.
 *
 * @param[in] pathname Near offset of executable pathname.
 * @param[in] startup Near offset of packed startup data.
 * @param[in] length Size of the startup block in bytes.
 * @param[in] segment Caller's data segment.
 * @return Negative errno on failure. Success enters the replacement image.
 */
static int16_t replace_program(uint16_t pathname, uint16_t startup, uint16_t length,
                               uint16_t segment)
{
    struct vfs_table loader = {0};
    struct exec_image image;
    struct mount_path route;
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
    opened = route_path(syscall_active->cwd, path, MOUNT_FOLLOW, &route);
    if (opened == VFS_OK)
        opened = vfs_open_on(&loader, route.table, route.start.inode, route.path, VFS_REGULAR, 0,
                             &descriptor);
    if (opened != VFS_OK) {
        return vfs_error(opened);
    }
    status = exec_prepare(&loader, descriptor, segment, startup, length, &image);
    vfs_close(&loader, descriptor);
    switch (status) {
    case EXEC_OK:
        for (unsigned i = 0; i < APP_FD_COUNT; ++i) {
            struct app_descriptor *file = &syscall_active->descriptors[i];
            if (file->kind != FD_FREE && (file->flags & FD_CLOEXEC))
                close_file(file);
        }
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

/**
 * @brief Change only the calling process's working directory.
 *
 * @param[in] offset Near offset in caller data.
 * @param[in] segment Caller's data segment.
 * @return Zero on success or a negative errno value.
 */
static int16_t change_dir(uint16_t offset, uint16_t segment)
{
    const char *path;
    int16_t result = copy_path(segment, offset, &path);
    enum vfs_status status;

    if (result < 0) {
        return result;
    }
    struct mount_path route;
    status = route_path(syscall_active->cwd, path, MOUNT_FOLLOW, &route);
    if (status == VFS_OK) {
        status = vfs_chdir(route.table, &route.start.inode, route.path);
        if (status == VFS_OK)
            syscall_active->cwd = route.start;
    }
    return status == VFS_OK ? 0 : vfs_error(status);
}

/**
 * @brief Checks foreground references outside the table used for removal.
 *
 * @param[in] mount Volume table owning the inode.
 * @param[in] inode Directory inode, or zero to check all references to the volume.
 * @return Nonzero while there is a working directory, descriptor or child mount reference.
 */
static int directory_busy(const struct vfs_table *mount, vfs_ino_t inode) {
    unsigned table;
    uint16_t volume = mount_number(mount);

    if (process_uses_directory(volume, inode) ||
        mount_has_child((struct mount_location){volume, inode})) {
        return 1;
    }
    for (table = 0; table < PROCESS_LIMIT; ++table) {
        if (vfs_is_open_on(&files[table], mount, inode)) {
            return 1;
        }
    }
    return 0;
}

/**
 * @brief Create or remove a directory relative to the current working
 * directory.
 *
 * @param[in] offset Near offset in caller data.
 * @param[in] mode Permission bits used for creation.
 * @param[in] segment Caller's data segment.
 * @param[in] remove Nonzero for removal, zero for creation.
 * @return Zero on success or a negative errno value.
 */
static int16_t mutate_directory(uint16_t offset, uint16_t mode, uint16_t segment, int remove)
{
    const char *path;
    int16_t result = copy_path(segment, offset, &path);
    struct mount_path route;
    enum vfs_status status;

    if (result < 0) {
        return result;
    }
    status = route_path(syscall_active->cwd, path, MOUNT_ENTRY, &route);
    if (status == VFS_OK) {
        if (remove)
            status = route.covered
                         ? VFS_BUSY
                         : vfs_rmdir(route.table, route.start.inode, route.path, directory_busy);
        else
            status = vfs_mkdir(route.table, route.start.inode, route.path, mode);
    }
    return status == VFS_OK ? 0 : vfs_error(status);
}

/** @brief Operations that take an existing and a new pathname. */
enum name_operation {
    NAME_LINK,             ///< Create a hard link.
    NAME_RENAME,           ///< Move and allow compatible replacement.
    NAME_RENAME_NOREPLACE, ///< Move to an unused name.
    NAME_RENAME_CURRENT,   ///< Replace only the inode held by a descriptor.
};

/**
 * @brief Link or move a name relative to the process's working directory.
 *
 * @param[in] source Near offset of the existing pathname.
 * @param[in] destination Near offset of the new pathname.
 * @param[in] segment Caller's data segment.
 * @param[in] operation Link or move behavior.
 * @param[in] current Expected destination descriptor for NAME_RENAME_CURRENT.
 * @return Zero on success or a negative errno value.
 */
static int16_t move_or_link(uint16_t source, uint16_t destination, uint16_t segment,
                            enum name_operation operation, uint16_t current) {
    char existing[PATH_BYTES];
    const char *name;
    struct mount_location cwd = syscall_active->cwd;
    struct mount_path old, next;
    int16_t result = copy_path_into(segment, source, existing, sizeof existing);
    enum vfs_status status;

    if (result == 0) {
        result = copy_path(segment, destination, &name);
    }
    if (result < 0) {
        return result;
    }
    status = route_path(cwd, existing, operation == NAME_LINK ? MOUNT_FOLLOW : MOUNT_ENTRY, &old);
    if (status == VFS_OK)
        status = route_path(cwd, name, MOUNT_ENTRY, &next);
    if (status != VFS_OK)
        return vfs_error(status);
    if (old.covered || (next.covered && operation != NAME_LINK))
        return -EBUSY;
    if (old.start.volume != next.start.volume)
        return -EXDEV;
    if (operation == NAME_RENAME_CURRENT) {
        const struct app_descriptor *file = find_file(current);
        if (!file || file->kind != FD_FILE)
            return -EBADF;
        struct vfs_metadata target;
        status = vfs_lstat(next.table, next.start.inode, next.path, &target);
        if (status == VFS_NOT_FOUND ||
            (status == VFS_OK && (file_volume(file) != next.start.volume ||
                                 resource_file(file->slot)->number != target.inode)))
            return -EAGAIN;
        if (status != VFS_OK)
            return vfs_error(status);
        if ((target.mode & 0170000u) != 0100000u)
            return -EINVAL;
    }
    if (operation == NAME_LINK)
        status = vfs_link_at(old.table, old.start.inode, old.path, next.start.inode, next.path);
    else
        status = vfs_rename_at(old.table, old.start.inode, old.path, next.start.inode, next.path,
                               operation != NAME_RENAME_NOREPLACE, directory_busy);
    return status == VFS_OK ? 0 : vfs_error(status);
}

/**
 * @brief Store target text in a new symbolic link.
 *
 * @param[in] target Near offset of the target text.
 * @param[in] destination Near offset of the new pathname.
 * @param[in] segment Caller's data segment.
 * @return Zero on success or a negative errno value.
 */
static int16_t symlink_file(uint16_t target, uint16_t destination, uint16_t segment) {
    char text[LINK_TEXT_BYTES];
    const char *path;
    int16_t result = copy_path_into(segment, target, text, sizeof text);
    enum vfs_status status;

    if (result == 0) {
        result = copy_path(segment, destination, &path);
    }
    if (result < 0) {
        return result;
    }
    struct mount_path route;
    status = route_path(syscall_active->cwd, path, MOUNT_ENTRY, &route);
    if (status == VFS_OK)
        status = vfs_symlink(route.table, route.start.inode, text, route.path);
    return status == VFS_OK ? 0 : vfs_error(status);
}

/**
 * @brief Copy a symbolic link's target text into application memory.
 *
 * @param[in] offset Near offset of the symbolic link pathname.
 * @param[in] destination Near offset of caller storage.
 * @param[in] count Destination byte capacity.
 * @param[in] segment Caller's data segment.
 * @return Bytes copied, or a negative errno value.
 */
static int16_t read_link(uint16_t offset, uint16_t destination, uint16_t count, uint16_t segment) {
    const char *path;
    const uint8_t *target;
    uint16_t length;
    int16_t result;
    enum vfs_status status;

    if (count == 0) {
        return -EINVAL;
    }
    if (destination == 0 || !user_range(segment, destination, count)) {
        return -EFAULT;
    }
    result = copy_path(segment, offset, &path);
    if (result < 0) {
        return result;
    }
    struct mount_path route;
    status = route_path(syscall_active->cwd, path, MOUNT_NOFOLLOW, &route);
    if (status == VFS_OK)
        status = vfs_readlink(route.table, route.start.inode, route.path, &target, &length);
    if (status != VFS_OK) {
        return vfs_error(status);
    }
    if (length > count) {
        length = count;
    }
    exec_copy_to(segment, destination, target, length);
    return (int16_t)length;
}

/**
 * @brief Remove a file name relative to the active process's working directory.
 *
 * @param[in] offset Near offset of the pathname in caller data.
 * @param[in] segment Caller's data segment.
 * @return Zero on success or a negative errno value.
 */
static int16_t unlink_file(uint16_t offset, uint16_t segment) {
    const char *path;
    int16_t result = copy_path(segment, offset, &path);
    enum vfs_status status;

    if (result < 0) {
        return result;
    }
    struct mount_path route;
    status = route_path(syscall_active->cwd, path, MOUNT_ENTRY, &route);
    if (status == VFS_OK)
        status = route.covered ? VFS_BUSY : vfs_unlink(route.table, route.start.inode, route.path);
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
        volume,
        (uint16_t)metadata->inode,
        (uint16_t)(metadata->inode >> 16),
        metadata->mode,
        metadata->links,
        metadata->uid,
        metadata->gid,
        metadata->device,
        (uint16_t)metadata->size,
        (uint16_t)(metadata->size >> 16),
        low_time,
        high_time,
        low_time,
        high_time,
        low_time,
        high_time,
    };

    _Static_assert(sizeof record == STAT_BYTES, "Invalid stat record size");
    exec_copy_to(segment, pointer, record, sizeof record);
    return 0;
}

/**
 * @brief Copy metadata for a named object to the caller.
 *
 * @param[in] cwd Directory anchor for relative paths.
 * @param[in] offset Near offset in caller data.
 * @param[in] pointer Near offset of the caller's result buffer.
 * @param[in] segment Caller's data segment.
 * @param[in] follow Nonzero if symbolic links should be followed.
 * @return Zero on success or a negative errno value.
 */
static int16_t stat_path(struct mount_location cwd, uint16_t offset, uint16_t pointer,
                         uint16_t segment, int follow) {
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
    struct mount_path route;
    status = route_path(cwd, path, follow ? MOUNT_FOLLOW : MOUNT_NOFOLLOW, &route);
    if (status == VFS_OK)
        status = follow ? vfs_stat(route.table, route.start.inode, route.path, &metadata)
                        : vfs_lstat(route.table, route.start.inode, route.path, &metadata);
    if (status != VFS_OK) {
        return vfs_error(status);
    }
    return return_metadata(segment, pointer, route.start.volume + 1u, &metadata);
}

/**
 * @brief Use an open directory descriptor as the start of a lookup.
 * @param[in] number Application directory descriptor.
 * @param[out] cwd Directory volume and inode on success.
 * @return Zero on success or a negative errno value.
 */
static int16_t directory_anchor(uint16_t number, struct mount_location *cwd) {
    const struct app_descriptor *file = find_file(number);
    if (!file)
        return -EBADF;
    if (file->kind != FD_FILE)
        return -ENOTDIR;
    enum vfs_status status = vfs_directory_anchor(&files[file->slot / VFS_DESCRIPTOR_COUNT],
                                                  file->slot % VFS_DESCRIPTOR_COUNT, &cwd->inode);
    if (status == VFS_OK)
        cwd->volume = file_volume(file);
    return status == VFS_OK ? 0 : vfs_error(status);
}

/**
 * @brief Copy metadata for a file, pipe or terminal descriptor.
 *
 * @param[in] descriptor Application descriptor number.
 * @param[in] pointer Near offset of the caller's result buffer.
 * @param[in] segment Caller's data segment.
 * @return Zero on success or a negative errno value.
 */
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
        uint16_t volume = file_volume(file);
        status = mount_ready(volume);
        if (status == VFS_OK)
            status = vfs_fstat(&files[file->slot / VFS_DESCRIPTOR_COUNT],
                               file->slot % VFS_DESCRIPTOR_COUNT, &metadata);
        return status == VFS_OK ? return_metadata(segment, pointer, volume + 1u, &metadata)
                                : vfs_error(status);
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

/**
 * @brief Copy the whole path on success, leaving the caller's buffer alone on
 * error.
 *
 * @param[in] pointer Near offset of the caller's result buffer.
 * @param[in] size Capacity of the result buffer in bytes.
 * @param[in] segment Caller's data segment.
 * @return Path length including the terminator, or a negative errno value.
 */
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
    status = mount_getcwd(syscall_active->cwd, (char *)transfer,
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

/**
 * @brief Return one record in the native or legacy directory ABI.
 *
 * @param[in] file Descriptor binding in the active process.
 * @param[in] pointer Near offset of the caller's result buffer.
 * @param[in] segment Caller's data segment.
 * @param[in] name_limit Maximum name bytes for the selected directory ABI.
 * @return One for an entry, zero at end of directory, or a negative errno
 *     value.
 */
static int16_t read_directory(const struct app_descriptor *file, uint16_t pointer,
                              uint16_t segment, uint16_t name_limit)
{
    struct {
        uint32_t inode;
        uint32_t offset;
        uint16_t length;
        char name[VFS_PATH_MAX + 1u];
    } record;
    struct vfs_dirent entry;
    uint16_t length;
    enum vfs_status status;

    if (file->kind != FD_FILE) {
        return -ENOTDIR;
    }
    if (pointer == 0 || !user_range(segment, pointer, 11u + name_limit)) {
        return -EFAULT;
    }
    status = mount_ready(file_volume(file));
    if (status == VFS_OK)
        status = vfs_next(&files[file->slot / VFS_DESCRIPTOR_COUNT],
                          file->slot % VFS_DESCRIPTOR_COUNT, &entry);
    if (status != VFS_OK) {
        return status == VFS_END ? 0 : vfs_error(status);
    }
    record.inode = entry.inode;
    record.offset = entry.offset;
    const char *name = entry.full_name ? entry.full_name : entry.name;
    for (length = 0; length < name_limit && name[length]; ++length) {
    }
    if (name[length] && entry.alias) {
        name = entry.alias;
        for (length = 0; length < name_limit && name[length]; ++length) {
        }
    }
    if (name[length] && entry.legacy_name) {
        name = entry.legacy_name;
        for (length = 0; length < name_limit && name[length]; ++length) {
        }
    }
    for (unsigned index = 0; index < length; ++index)
        record.name[index] = name[index];
    record.name[length] = 0;
    record.length = length;
    exec_copy_to(segment, pointer, &record, 11u + length);
    return 1;
}

/**
 * @brief Transfer through a pipe, retaining a caller's frame if it has to
 * wait.
 *
 * @param[in] file Descriptor binding in the active process.
 * @param[in] offset Near offset in caller data.
 * @param[in] count Transfer length in bytes.
 * @param[in] segment Caller's data segment.
 * @param[in] frame Near offset of the saved application register frame.
 * @return Completed byte count or the pipe operation's signed result.
 */
static int16_t transfer_pipe(const struct app_descriptor *file, uint16_t offset,
                             uint16_t count, uint16_t segment, uint16_t frame)
{
    struct pipe_io io = {segment, offset, count, 0, file->slot, (uint8_t)endpoint(file)};

    return process_pipe(&io, frame);
}

/**
 * @brief Copy terminal, pipe, or file data into a validated application
 * buffer.
 *
 * @param[in] file Descriptor binding in the active process.
 * @param[in] offset Near offset in caller data.
 * @param[in] count Transfer length in bytes.
 * @param[in] segment Caller's data segment.
 * @param[in] frame Near offset of the saved application register frame.
 * @return Transferred byte count, or a negative errno value on failure.
 */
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

        if (display_owner && display_owner != syscall_active)
            return -EBUSY;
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
    status = mount_ready(file_volume(file));
    if (status != VFS_OK)
        return vfs_error(status);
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

/**
 * @brief Write a near application buffer to a file, pipe, or the console.
 *
 * @param[in] file Descriptor binding in the active process.
 * @param[in] offset Near offset in caller data.
 * @param[in] count Transfer length in bytes.
 * @param[in] segment Caller's data segment.
 * @param[in] frame Near offset of the saved application register frame.
 * @return Transferred byte count, or a negative errno value on failure.
 */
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
    if (file->kind == FD_FILE) {
        status = mount_ready(file_volume(file));
        if (status != VFS_OK)
            return vfs_error(status);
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
 * @brief Read the signed offset from application memory. Write back the
 * resulting position only on success.
 *
 * @param[in] file Descriptor binding in the active process.
 * @param[in] pointer Near offset of the signed displacement, overwritten with
 *     the new position.
 * @param[in] origin Seek origin selector.
 * @param[in] segment Caller's data segment.
 * @return Zero on success or a negative errno value.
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
    status = mount_ready(file_volume(file));
    if (status == VFS_OK)
        status = vfs_seek_bounded(&files[file->slot / VFS_DESCRIPTOR_COUNT],
                                  file->slot % VFS_DESCRIPTOR_COUNT, offset, origin, INT32_MAX,
                                  &position);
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

/**
 * @brief Set the timestamp on the file named by a user pathname.
 *
 * @param[in] segment Caller's data segment.
 * @param[in] name Near pathname offset.
 * @param[in] times Offset of two 32-bit timestamps, or zero for the RTC time.
 * @return Zero on success or a negative errno.
 */
static int16_t change_file_time(uint16_t segment, uint16_t name, uint16_t times) {
    const char *path;
    uint32_t stamps[2];
    int32_t now;
    int16_t result = copy_path(segment, name, &path);
    if (result < 0)
        return result;
    if (times) {
        if (!user_range(segment, times, sizeof stamps))
            return -EFAULT;
        exec_copy_from(stamps, segment, times, sizeof stamps);
    } else {
        result = rtc_time(&now);
        if (result < 0)
            return result;
        stamps[1] = (uint32_t)now;
    }
    struct mount_path route;
    enum vfs_status status = route_path(syscall_active->cwd, path, MOUNT_FOLLOW, &route);
    if (status == VFS_OK)
        status = vfs_set_mtime(route.table, route.start.inode, route.path, stamps[1]);
    return status == VFS_OK ? 0 : vfs_error(status);
}

/**
 * @brief Copy UTC time and timezone to optional near pointers.
 *
 * @param[in] segment Caller's data segment.
 * @param[in] tv Output offset for two 32-bit fields, or zero.
 * @param[in] tz Output offset for two 16-bit fields, or zero.
 * @return Zero on success, or a negative errno on failure.
 */
static int16_t read_clock(uint16_t segment, uint16_t tv, uint16_t tz) {
    int32_t value[2] = {0, 0};
    const int16_t utc[2] = {0, 0};

    if ((tv && !user_range(segment, tv, sizeof value)) ||
        (tz && !user_range(segment, tz, sizeof utc)))
        return -EFAULT;
    if (tv) {
        int16_t error = rtc_time(&value[0]);
        if (error)
            return error;
        exec_copy_to(segment, tv, value, sizeof value);
    }
    if (tz)
        exec_copy_to(segment, tz, utc, sizeof utc);
    return 0;
}

/**
 * @brief Map a non-system BIOS drive to its owner slot, or return an errno.
 *
 * @param[in] drive BIOS unit for diskette B or one of two fixed disks.
 * @return A nonnegative owner slot or a negative errno.
 */
static int16_t media_index(uint16_t drive) {
    if (drive != 1 && drive != 0x80 && drive != 0x81)
        return -EINVAL;
    if (drive == boot_drive || drive == volume_drive || mount_has_drive(drive))
        return -EBUSY;
    return drive == 1 ? 0 : drive - 0x7f;
}

/**
 * @brief Attach an external filesystem at a directory in the native namespace.
 * @param[in] source Offset of the external drive name in caller memory.
 * @param[in] target Offset of the target pathname in caller memory.
 * @param[in] flags Mount options from the native ABI.
 * @param[in] segment Caller data segment.
 * @return Zero on success or a negative errno value.
 */
static int16_t attach_volume(uint16_t source, uint16_t target, uint16_t flags, uint16_t segment) {
    char device[6];
    const char *path;
    struct mount_path route;
    struct vfs_metadata metadata;
    uint16_t drive, partition;
    enum vfs_status status;
    int16_t result;

    if (flags & ~MOUNT_READ_ONLY)
        return -EINVAL;
    if (safe_session && !(flags & MOUNT_READ_ONLY))
        return -EROFS;
    result = copy_path_into(segment, source, device, sizeof device);
    if (result < 0)
        return result;
    if (!mount_device(device, &drive, &partition))
        return -EINVAL;
    result = media_index(drive);
    if (result < 0)
        return result;
    if (media_owner[result])
        return -EBUSY;
    result = copy_path(segment, target, &path);
    if (result < 0)
        return result;
    status = route_path(syscall_active->cwd, path, MOUNT_FOLLOW, &route);
    if (status == VFS_OK)
        status = vfs_stat(route.table, route.start.inode, route.path, &metadata);
    if (status != VFS_OK)
        return vfs_error(status);
    if ((metadata.mode & 0170000u) != 0040000u)
        return -ENOTDIR;
    status =
        mount_attach(drive, partition, (struct mount_location){route.start.volume, metadata.inode},
                     flags & MOUNT_READ_ONLY);
    return status == VFS_OK ? 0 : vfs_error(status);
}

/**
 * @brief Release a mounted volume after all processes have left it.
 * @param[in] target Offset of the mount point pathname in caller memory.
 * @param[in] segment Caller data segment.
 * @return Zero on success or a negative errno value.
 */
static int16_t detach_volume(uint16_t target, uint16_t segment) {
    const char *path;
    uint16_t volume, drive, partition;
    enum vfs_status status;
    int16_t result = copy_path(segment, target, &path);
    if (result < 0)
        return result;
    if (mount_device(path, &drive, &partition)) {
        volume = mount_by_device(drive, partition);
        if (!volume)
            return -EINVAL;
    } else {
        status = mount_find(syscall_active->cwd, path, &volume);
        if (status != VFS_OK)
            return vfs_error(status);
    }
    if (directory_busy(mount_table(volume), 0))
        return -EBUSY;
    status = mount_detach(volume);
    return status == VFS_OK ? 0 : vfs_error(status);
}

/**
 * @brief Acquire or release exclusive access to an external drive.
 *
 * @param[in] drive BIOS unit number.
 * @param[in] acquire One to acquire the drive or zero to release it.
 * @return Zero on success or a negative errno.
 */
static int16_t lock_media(uint16_t drive, uint16_t acquire) {
    int16_t index = media_index(drive);
    if (index < 0)
        return index;
    if (acquire == 0) {
        if (media_owner[index] != syscall_active)
            return -EPERM;
        media_owner[index] = 0;
        return 0;
    }
    if (acquire != 1)
        return -EINVAL;
    if (media_owner[index])
        return -EBUSY;
    // Read the diskette once to acknowledge a change before opening the volume.
    if (drive == 1) {
        int16_t status = bios_media_transfer(drive, 0, transfer, 0);
        if (status < 0)
            status = bios_media_transfer(drive, 0, transfer, 0);
        if (status != 1 || !bios_media_unchanged(drive))
            return -EIO;
        diskette_changed = 0;
    }
    media_owner[index] = syscall_active;
    return 0;
}

/**
 * @brief Return capacity or transfer one sector on an external BIOS drive.
 *
 * @param[in] segment Caller's data segment.
 * @param[in] drive BIOS unit number for B, the first or second hard disk.
 * @param[in] buffer Offset of a capacity word pair or a 512-byte sector buffer.
 * @param[in] address Offset of a 32-bit LBA, or zero for a capacity query.
 * @param[in] write Nonzero for a write, zero for a read or capacity query.
 * @return Zero on success or a negative errno.
 */
static int16_t transfer_media(uint16_t segment, uint16_t drive, uint16_t buffer, uint16_t address,
                              uint16_t write) {
    uint32_t limit, sector;
    int16_t index = media_index(drive);
    int16_t status;

    if (index < 0)
        return index;
    if (media_owner[index] && media_owner[index] != syscall_active)
        return -EBUSY;
    if (write && safe_session)
        return -EROFS;
    if (write && !media_owner[index])
        return -EPERM;
    if (write && !address)
        return -EFAULT;
    if (!buffer || !user_range(segment, buffer, address ? SCRATCH_BYTES : sizeof limit) ||
        (address && !user_range(segment, address, sizeof sector)))
        return -EFAULT;
    limit = bios_media_size(drive);
    if (!limit)
        return -EIO;
    if (!address) {
        exec_copy_to(segment, buffer, &limit, sizeof limit);
        return 0;
    }
    exec_copy_from(&sector, segment, address, sizeof sector);
    if (sector >= limit)
        return -EINVAL;
    if (drive == 1 && media_owner[index] && (diskette_changed || !bios_media_unchanged(drive))) {
        diskette_changed = 1;
        return -EIO;
    }
    if (write)
        exec_copy_from(transfer, segment, buffer, SCRATCH_BYTES);
    status = bios_media_transfer(drive, sector, transfer, write);
    if (status < 0 && drive == 1 && media_owner[index])
        diskette_changed = 1;
    if (status != 1)
        return -EIO;
    if (!write)
        exec_copy_to(segment, buffer, transfer, SCRATCH_BYTES);
    return 0;
}

/**
 * @brief Acquire, change or release the current process's display.
 *
 * @param[in] mode Requested native video mode.
 * @return Zero on success or a negative native error code.
 */
static int16_t change_display(uint16_t mode) {
    int16_t status;
    if (display_owner && display_owner != syscall_active)
        return -EBUSY;
    if (mode == VIDEO_RESTORE) {
        close_display();
        return 0;
    }
    if (safe_session)
        return -EPERM;
    status = screen_mode(mode);
    if (status == 0)
        display_owner = syscall_active;
    return status;
}

/**
 * @brief Fill a rectangle after validating its near pointer and display owner.
 *
 * @param[in] segment Caller's data segment.
 * @param[in] offset Rectangle location in the data segment.
 * @param[in] color Palette index in the active mode.
 * @return Zero on success or a negative native error code.
 */
static int16_t fill_display(uint16_t segment, uint16_t offset, uint16_t color) {
    struct video_rect area;
    if (display_owner != syscall_active)
        return -EPERM;
    if (!offset || !user_range(segment, offset, sizeof area))
        return -EFAULT;
    exec_copy_from(&area, segment, offset, sizeof area);
    return screen_fill(&area, color);
}

/**
 * @brief Read or write a span in the display owner's near segment.
 *
 * @param[in] segment Caller's data segment.
 * @param[in] offset Offset of the scanline description.
 * @param[in] pixels Offset of the palette-index bytes.
 * @param[in] read Nonzero to capture pixels from the screen.
 * @return Zero on success or a negative native error code.
 */
static int16_t display_row(uint16_t segment, uint16_t offset, uint16_t pixels, int read) {
    struct video_row row;
    if (display_owner != syscall_active)
        return -EPERM;
    if (!offset || !user_range(segment, offset, sizeof row))
        return -EFAULT;
    exec_copy_from(&row, segment, offset, sizeof row);
    unsigned width = graphics_active == VIDEO_PLANAR ? 640u : 320u;
    unsigned height = graphics_active == VIDEO_PLANAR ? 480u : 200u;
    if ((!read && graphics_active != VIDEO_INDEXED) || row.y >= height || row.x >= width ||
        row.count > width - row.x)
        return -EINVAL;
    if (row.count) {
        if (!pixels || !user_range(segment, pixels, row.count))
            return -EFAULT;
        if (read)
            screen_read_row(&row, segment, pixels);
        else
            vga_write_row(row.y * 320u + row.x, segment, pixels, row.count);
    }
    return 0;
}

/**
 * @brief Dispatch INT 80h with the caller's registers and saved stack frame
 * offset.
 *
 * @param[in] number System call number from AX.
 * @param[in] bx First argument word.
 * @param[in] cx Second argument word.
 * @param[in] dx Third argument word.
 * @param[in] ds Saved application data segment.
 * @param[in] frame Near offset of the saved application register frame.
 * @return Signed result for AX when the handler returns.
 */
int16_t exec_syscall(uint16_t number, uint16_t bx, uint16_t cx, uint16_t dx, uint16_t ds,
                     uint16_t frame)
{
    struct app_descriptor *file;
    uint16_t parent;
    int16_t pid;
    enum vfs_status status;

    switch (number) {
    case 1:
        process_exit(bx);
    case 2:
        return process_fork(frame);
    case 5:
        return open_file(syscall_active->cwd, bx, cx, dx, ds);
    case 7:
        if (cx != 0 && !user_range(ds, cx, sizeof(uint16_t))) {
            return -EFAULT;
        }
        return process_wait((int16_t)bx, cx, dx, frame);
    case 9:
        return move_or_link(bx, cx, ds, NAME_LINK, 0);
    case 10:
        return unlink_file(bx, ds);
    case 11:
        return replace_program(bx, cx, dx, ds);
    case 12:
        return change_dir(bx, ds);
    case 17:
        return set_break(bx, frame);
    case 18:
        return stat_path(syscall_active->cwd, bx, cx, ds, 1);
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
    case 30:
        return change_file_time(ds, bx, cx);
    case 36:
        // Filesystem sector writes complete synchronously.
        return 0;
    case 38:
        return move_or_link(bx, cx, ds, NAME_RENAME, 0);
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
    case 50:
        return control_descriptor(bx, cx, dx);
    case 55:
        return power_request(bx, cx, dx);
    case 57:
        return stat_path(syscall_active->cwd, bx, cx, ds, 0);
    case 58:
        return symlink_file(bx, cx, ds);
    case 59:
        return read_link(bx, cx, dx, ds);
    case 62:
        return read_clock(ds, bx, cx);
    case 69:
        return change_break((int16_t)bx, cx, ds, frame);
    case 256:
        return get_working_dir(bx, cx, ds);
    case 258:
        return transfer_media(ds, bx, cx, dx, 0);
    case 259:
        return lock_media(bx, cx);
    case 260:
        return transfer_media(ds, bx, cx, dx, 1);
    case 261:
        return change_display(bx);
    case 262:
        return fill_display(ds, bx, cx);
    case 263:
    case 271:
        return display_row(ds, bx, cx, number == 271);
    case 264:
    case 265:
    case 267:
    case 272: {
        int mixed = number == 265 || number == 267;
        if (display_owner != syscall_active)
            return -EPERM;
        if (!bx ||
            !user_range(ds, bx, mixed ? sizeof(struct video_event) : sizeof(struct video_key)))
            return -EFAULT;
        return process_read_input(bx, frame, mixed, number == 267 ? cx : 0, number == 272);
    }
    case 266:
        return move_or_link(bx, cx, ds, NAME_RENAME_NOREPLACE, 0);
    case 268: {
        struct video_transfer area;
        if (display_owner != syscall_active)
            return -EPERM;
        if (!bx || !user_range(ds, bx, sizeof area))
            return -EFAULT;
        exec_copy_from(&area, ds, bx, sizeof area);
        return screen_transfer(&area, cx);
    }
    case 269:
    case 270: {
        struct video_rgb color;
        int16_t result;
        if (display_owner != syscall_active)
            return -EPERM;
        if (!cx || !user_range(ds, cx, sizeof color))
            return -EFAULT;
        if (number == 270)
            exec_copy_from(&color, ds, cx, sizeof color);
        result = screen_palette(bx, &color, number == 270);
        if (!result && number == 269)
            exec_copy_to(ds, cx, &color, sizeof color);
        return result;
    }
    case 273:
    case 274: {
        struct mount_location cwd;
        int16_t result = directory_anchor(bx, &cwd);
        if (result < 0)
            return result;
        return number == 273 ? open_file(cwd, cx, VFS_DIRECTORY, 0, ds)
                             : stat_path(cwd, cx, dx, ds, 0);
    }
    case 275:
        return attach_volume(bx, cx, dx, ds);
    case 276:
        return detach_volume(bx, ds);
    case 278: {
        struct mount_info info;
        _Static_assert(sizeof info == 522, "Invalid mount information record size");
        if (!cx || !user_range(ds, cx, sizeof info))
            return -EFAULT;
        if (!mount_next(bx, &info))
            return 0;
        exec_copy_to(ds, cx, &info, sizeof info);
        return 1;
    }
    case 279:
        return process_timer_start(bx, cx);
    case 280:
        return process_timer_at((int32_t)(((uint32_t)cx << 16) | bx));
    case 281:
        return process_timer_cancel(bx);
    case 282:
        if (cx & ~EVENT_TIMER_NONBLOCK)
            return -EINVAL;
        if (!bx || !user_range(ds, bx, sizeof(struct timer_event)))
            return -EFAULT;
        return process_read_timer(bx, frame, cx & EVENT_TIMER_NONBLOCK);
    case 283:
        return bind_resource(bx, cx, ds);
    case 284: {
        struct resource_view view;
        if (cx == RESOURCE_LOCK && (!dx || !user_range(ds, dx, sizeof view)))
            return -EFAULT;
        int16_t result = resource_control(syscall_active, bx, cx, &view);
        if (!result && cx == RESOURCE_LOCK)
            exec_copy_to(ds, dx, &view, sizeof view);
        return result;
    }
    case 285:
        return move_or_link(bx, cx, ds, NAME_RENAME_CURRENT, dx);
    case 286: {
        struct clipboard_item item;
        if (!bx || !user_range(ds, bx, sizeof item))
            return -EFAULT;
        exec_copy_from(&item, ds, bx, sizeof item);
        if (item.bytes && (!cx || !user_range(ds, cx, item.bytes)))
            return -EFAULT;
        return clipboard_store(&item, ds, cx);
    }
    case 287:
        if (!bx || !user_range(ds, bx, sizeof(struct clipboard_item)) ||
            (dx && (!cx || !user_range(ds, cx, dx))))
            return -EFAULT;
        return clipboard_fetch(ds, bx, cx, dx);
    case 288:
        return process_terminate_child(bx);
    default:
        break;
    }
    if (number != 3 && number != 4 && number != 6 && number != 19 && number != 64 &&
        number != 257 && number != 277) {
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
    case 277:
        return read_directory(file, cx, ds, VFS_PATH_MAX);
    case 6:
        status = close_file(file);
        return status == VFS_OK ? 0 : vfs_error(status);
    default:
        return seek_file(file, cx, dx, ds);
    }
}
