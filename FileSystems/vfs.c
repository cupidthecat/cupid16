/**
 * @file vfs.c
 * @brief Resolves descriptor operations through a mounted filesystem driver.
 */

#include "vfs.h"

enum vfs_status vfs_mount(struct vfs_table *table, const struct vfs_driver *driver, void *volume)
{
    if (table->driver != 0) {
        return VFS_BUSY;
    }
    table->volume = volume;
    table->driver = driver;
    return VFS_OK;
}

enum vfs_status vfs_unmount(struct vfs_table *table)
{
    uint16_t index;

    if (table->driver == 0) {
        return VFS_UNMOUNTED;
    }
    for (index = 0; index < VFS_DESCRIPTOR_COUNT; ++index) {
        if (table->files[index].used) {
            return VFS_BUSY;
        }
    }
    table->driver = 0;
    table->volume = 0;
    return VFS_OK;
}

/**
 * @brief Look up a live open-file slot.
 *
 * @param[in] table Mounted file table.
 * @param[in] descriptor Descriptor index to check.
 * @return Borrowed slot, or null for an invalid descriptor.
 */
static struct vfs_descriptor *file_at(struct vfs_table *table, uint16_t descriptor)
{
    if (descriptor >= VFS_DESCRIPTOR_COUNT || !table->files[descriptor].used) {
        return 0;
    }
    return &table->files[descriptor];
}

const struct vfs_table *vfs_descriptor_mount(struct vfs_table *table, uint16_t descriptor) {
    const struct vfs_descriptor *file = file_at(table, descriptor);
    return file ? file->mount : 0;
}

enum vfs_status vfs_open(struct vfs_table *table, const char *path, uint16_t *descriptor)
{
    return vfs_open_at(table, 0, path, VFS_REGULAR, 0, descriptor);
}

enum vfs_status vfs_open_mode(struct vfs_table *table, const char *path, uint16_t flags,
                              uint16_t mode, uint16_t *descriptor)
{
    return vfs_open_at(table, 0, path, flags, mode, descriptor);
}

enum vfs_status vfs_open_at(struct vfs_table *table, vfs_ino_t cwd, const char *path,
                            uint16_t flags, uint16_t mode, uint16_t *descriptor) {
    return vfs_open_on(table, table, cwd, path, flags, mode, descriptor);
}

enum vfs_status vfs_open_on(struct vfs_table *storage, const struct vfs_table *mount, vfs_ino_t cwd,
                            const char *path, uint16_t flags, uint16_t mode, uint16_t *descriptor) {
    uint16_t index;
    struct vfs_descriptor *file;
    enum vfs_status status;

    if (mount->driver == 0) {
        return VFS_UNMOUNTED;
    }
    for (index = 0; index < VFS_DESCRIPTOR_COUNT; ++index) {
        if (!storage->files[index].used) {
            file = &storage->files[index];
            status = mount->driver->open(mount->volume, cwd, path, flags, mode, &file->number);
            if (status == VFS_OK) {
                file->mount = mount;
                file->position = 0;
                file->flags = flags;
                file->used = 1;
                *descriptor = index;
            }
            return status;
        }
    }
    return VFS_TABLE_FULL;
}

enum vfs_status vfs_chdir(struct vfs_table *table, vfs_ino_t *cwd, const char *path) {
    vfs_ino_t next;
    enum vfs_status status;

    if (table->driver == 0) {
        return VFS_UNMOUNTED;
    }
    status = table->driver->open(table->volume, *cwd, path, VFS_DIRECTORY, 0, &next);
    if (status == VFS_OK && table->driver->close != 0) {
        status = table->driver->close(table->volume, next);
    }
    if (status == VFS_OK) {
        *cwd = next;
    }
    return status;
}

enum vfs_status vfs_directory_anchor(struct vfs_table *table, uint16_t descriptor, vfs_ino_t *cwd) {
    const struct vfs_descriptor *file = file_at(table, descriptor);
    if (!file)
        return VFS_BAD_DESCRIPTOR;
    if (!(file->flags & VFS_DIRECTORY))
        return VFS_NOT_DIRECTORY;
    *cwd = file->number;
    return VFS_OK;
}

enum vfs_status vfs_getcwd(struct vfs_table *table, vfs_ino_t cwd, char *path, uint16_t size) {
    return table->driver != 0 ? table->driver->getcwd(table->volume, cwd, path, size) : VFS_UNMOUNTED;
}

enum vfs_status vfs_mkdir(struct vfs_table *table, vfs_ino_t cwd, const char *path, uint16_t mode) {
    if (!table->driver)
        return VFS_UNMOUNTED;
    return table->driver->mkdir ? table->driver->mkdir(table->volume, cwd, path, mode)
                                : VFS_READ_ONLY;
}

/**
 * @brief Holds the local table and the check for outside references during
 * removal.
 */
struct directory_use {
    const struct vfs_table *table; ///< Table that requested the removal.
    vfs_inode_busy busy;           ///< Optional check for references outside the table.
};

/**
 * @brief Check open descriptors and caller-supplied directory references.
 *
 * @param[in] context Removal context containing the table and optional
 *     callback.
 * @param[in] inode Inode proposed for removal.
 * @return Nonzero while the inode is referenced.
 */
static int directory_in_use(const void *context, vfs_ino_t inode) {
    const struct directory_use *use = context;

    return vfs_is_open(use->table, inode) || (use->busy != 0 && use->busy(use->table, inode));
}

enum vfs_status vfs_rmdir(struct vfs_table *table, vfs_ino_t cwd, const char *path,
                          vfs_inode_busy busy) {
    const struct directory_use use = {table, busy};

    if (!table->driver)
        return VFS_UNMOUNTED;
    return table->driver->rmdir
               ? table->driver->rmdir(table->volume, cwd, path, directory_in_use, &use)
               : VFS_READ_ONLY;
}

enum vfs_status vfs_set_mtime(struct vfs_table *table, vfs_ino_t cwd, const char *path,
                              uint32_t seconds) {
    if (!table->driver)
        return VFS_UNMOUNTED;
    return table->driver->mtime ? table->driver->mtime(table->volume, cwd, path, seconds)
                                : VFS_READ_ONLY;
}

enum vfs_status vfs_rename_at(struct vfs_table *table, vfs_ino_t source_dir, const char *source,
                              vfs_ino_t destination_dir, const char *destination, int replace,
                              vfs_inode_busy busy) {
    const struct directory_use use = {table, busy};

    if (table->driver == 0) {
        return VFS_UNMOUNTED;
    }
    return table->driver->rename != 0
               ? table->driver->rename(table->volume, source_dir, source, destination_dir,
                                       destination, replace, directory_in_use, &use)
               : VFS_READ_ONLY;
}

enum vfs_status vfs_rename(struct vfs_table *table, vfs_ino_t cwd, const char *source,
                           const char *destination, vfs_inode_busy busy) {
    return vfs_rename_at(table, cwd, source, cwd, destination, 1, busy);
}

enum vfs_status vfs_rename_noreplace(struct vfs_table *table, vfs_ino_t cwd, const char *source,
                                     const char *destination) {
    return vfs_rename_at(table, cwd, source, cwd, destination, 0, 0);
}

int vfs_is_open(const struct vfs_table *table, vfs_ino_t inode) {
    return inode && vfs_is_open_on(table, table, inode);
}

int vfs_is_open_on(const struct vfs_table *storage, const struct vfs_table *mount,
                   vfs_ino_t inode) {
    for (unsigned index = 0; index < VFS_DESCRIPTOR_COUNT; ++index) {
        const struct vfs_descriptor *file = &storage->files[index];
        if (file->used && file->mount == mount && (!inode || file->number == inode)) {
            return 1;
        }
    }
    return 0;
}

enum vfs_status vfs_unlink(struct vfs_table *table, vfs_ino_t cwd, const char *path) {
    if (table->driver == 0) {
        return VFS_UNMOUNTED;
    }
    return table->driver->unlink != 0 ? table->driver->unlink(table->volume, cwd, path)
                                      : VFS_READ_ONLY;
}

enum vfs_status vfs_link(struct vfs_table *table, vfs_ino_t cwd, const char *source,
                         const char *destination) {
    return vfs_link_at(table, cwd, source, cwd, destination);
}

enum vfs_status vfs_link_at(struct vfs_table *table, vfs_ino_t source_dir, const char *source,
                            vfs_ino_t destination_dir, const char *destination) {
    if (table->driver == 0) {
        return VFS_UNMOUNTED;
    }
    return table->driver->link != 0 ? table->driver->link(table->volume, source_dir, source,
                                                          destination_dir, destination)
                                    : VFS_READ_ONLY;
}

enum vfs_status vfs_symlink(struct vfs_table *table, vfs_ino_t cwd, const char *target,
                            const char *path) {
    if (table->driver == 0) {
        return VFS_UNMOUNTED;
    }
    return table->driver->symlink != 0 ? table->driver->symlink(table->volume, cwd, target, path)
                                       : VFS_READ_ONLY;
}

enum vfs_status vfs_readlink(struct vfs_table *table, vfs_ino_t cwd, const char *path,
                             const uint8_t **target, uint16_t *length) {
    if (table->driver == 0) {
        return VFS_UNMOUNTED;
    }
    return table->driver->readlink != 0
               ? table->driver->readlink(table->volume, cwd, path, target, length)
               : VFS_INVALID;
}

enum vfs_status vfs_stat(struct vfs_table *table, vfs_ino_t cwd, const char *path,
                         struct vfs_metadata *metadata) {
    return table->driver != 0 ? table->driver->path_info(table->volume, cwd, path, metadata, 1)
                              : VFS_UNMOUNTED;
}

enum vfs_status vfs_lstat(struct vfs_table *table, vfs_ino_t cwd, const char *path,
                          struct vfs_metadata *metadata) {
    return table->driver != 0 ? table->driver->path_info(table->volume, cwd, path, metadata, 0)
                              : VFS_UNMOUNTED;
}

enum vfs_status vfs_fstat(struct vfs_table *table, uint16_t descriptor,
                          struct vfs_metadata *metadata)
{
    const struct vfs_descriptor *file = file_at(table, descriptor);

    return file != 0 ? file->mount->driver->inode_info(file->mount->volume, file->number, metadata)
                     : VFS_BAD_DESCRIPTOR;
}

enum vfs_status vfs_next(struct vfs_table *table, uint16_t descriptor, struct vfs_dirent *entry)
{
    struct vfs_descriptor *file = file_at(table, descriptor);

    if (file == 0 || (file->flags & VFS_ACCESS) == VFS_WRITE) {
        return VFS_BAD_DESCRIPTOR;
    }
    entry->full_name = 0;
    entry->alias = 0;
    entry->legacy_name = 0;
    return file->mount->driver->next(file->mount->volume, file->number, &file->position, entry);
}

int vfs_can_read(struct vfs_table *table, uint16_t descriptor)
{
    struct vfs_descriptor *file = file_at(table, descriptor);

    return file != 0 && (file->flags & VFS_ACCESS) != VFS_WRITE;
}

int vfs_can_write(struct vfs_table *table, uint16_t descriptor)
{
    struct vfs_descriptor *file = file_at(table, descriptor);

    return file != 0 && (file->flags & VFS_ACCESS) != VFS_READ;
}

enum vfs_status vfs_read(struct vfs_table *table, uint16_t descriptor, uint8_t *buffer,
                         uint16_t requested, uint16_t *count)
{
    struct vfs_descriptor *file = file_at(table, descriptor);
    const uint8_t *data;
    uint16_t chunk;
    uint16_t index;
    enum vfs_status status;

    *count = 0;
    if (file == 0 || (file->flags & VFS_ACCESS) == VFS_WRITE) {
        return VFS_BAD_DESCRIPTOR;
    }
    while (*count < requested) {
        status = file->mount->driver->read(file->mount->volume, file->number, file->position, &data,
                                           &chunk);
        if (status != VFS_OK) {
            return *count != 0 ? VFS_OK : status;
        }
        if (chunk == 0 || chunk > UINT32_MAX - file->position) {
            return *count != 0 ? VFS_OK : VFS_CORRUPT;
        }
        if (chunk > requested - *count) {
            chunk = requested - *count;
        }
        for (index = 0; index < chunk; ++index) {
            buffer[*count + index] = data[index];
        }
        file->position += chunk;
        *count += chunk;
    }
    return VFS_OK;
}

enum vfs_status vfs_write(struct vfs_table *table, uint16_t descriptor,
                          const uint8_t *buffer, uint16_t count)
{
    struct vfs_descriptor *file = file_at(table, descriptor);

    if (file == 0 || (file->flags & VFS_ACCESS) == VFS_READ) {
        return VFS_BAD_DESCRIPTOR;
    }
    if (count == 0) {
        return VFS_OK;
    }
    return file->mount->driver->write(file->mount->volume, file->number, &file->position,
                                      file->flags & VFS_APPEND, buffer, count);
}

enum vfs_status vfs_seek_bounded(struct vfs_table *table, uint16_t descriptor, int32_t offset,
                                 enum vfs_origin origin, uint32_t limit, uint32_t *position)
{
    struct vfs_descriptor *file = file_at(table, descriptor);
    uint32_t base;
    uint32_t amount = (uint32_t)offset;
    enum vfs_status status;

    if (file == 0) {
        return VFS_BAD_DESCRIPTOR;
    }
    switch (origin) {
    case VFS_FROM_START:
        base = 0;
        break;
    case VFS_FROM_CURRENT:
        base = file->position;
        break;
    case VFS_FROM_END:
        status = file->mount->driver->size(file->mount->volume, file->number, &base);
        if (status != VFS_OK) {
            return status;
        }
        break;
    default:
        return VFS_BAD_SEEK;
    }
    if ((offset < 0 && (uint32_t)(0 - amount) > base) ||
        (offset >= 0 && amount > UINT32_MAX - base) || base + amount > limit) {
        return VFS_BAD_SEEK;
    }
    file->position = base + amount;
    *position = file->position;
    return VFS_OK;
}

enum vfs_status vfs_seek(struct vfs_table *table, uint16_t descriptor, int32_t offset,
                         enum vfs_origin origin, uint32_t *position)
{
    return vfs_seek_bounded(table, descriptor, offset, origin, UINT32_MAX, position);
}

enum vfs_status vfs_close(struct vfs_table *table, uint16_t descriptor)
{
    struct vfs_descriptor *file = file_at(table, descriptor);

    if (file == 0) {
        return VFS_BAD_DESCRIPTOR;
    }
    file->used = 0;
    return file->mount->driver->close != 0
               ? file->mount->driver->close(file->mount->volume, file->number)
               : VFS_OK;
}
