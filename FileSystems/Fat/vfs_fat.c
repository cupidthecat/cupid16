/**
 * @file vfs_fat.c
 * @brief Expose the shared FAT reader through the native filesystem interface.
 */
#include "vfs_fat.h"

/** @brief Directory identifiers hold a cluster. Regular files identify a short record. */
#define DIRECTORY_INODE 0x80000000ul
#define MODE_DIRECTORY 0040555u
#define MODE_REGULAR 0100444u

/**
 * @brief Translate a FAT result for the native filesystem interface.
 * @param[in] status Outcome from the FAT reader.
 * @return Equivalent VFS status.
 */
static enum vfs_status vfs_status_from_fat(enum fat_status status) {
    switch (status) {
        case FAT_OK:
            return VFS_OK;
        case FAT_END:
            return VFS_END;
        case FAT_IO:
            return VFS_IO;
        case FAT_BAD_PATH:
            return VFS_BAD_PATH;
        case FAT_NOT_FOUND:
            return VFS_NOT_FOUND;
        case FAT_NOT_DIRECTORY:
            return VFS_NOT_DIRECTORY;
        case FAT_NOT_FILE:
            return VFS_NOT_FILE;
        case FAT_UNSUPPORTED:
            return VFS_INVALID;
        default:
            return VFS_CORRUPT;
    }
}

enum vfs_status fat_vfs_mount(struct fat_vfs_volume *volume, fat_reader read, void *device,
                              uint32_t sectors, uint8_t partition) {
    enum fat_status status = fat_mount(&volume->disk, read, device, sectors, partition);
    if (status != FAT_OK)
        return vfs_status_from_fat(status);
    if (volume->disk.sectors > (DIRECTORY_INODE >> 4))
        return VFS_INVALID;
    status = fat_open_directory(&volume->disk, volume->disk.root_cluster, 0, &volume->directory);
    volume->directory_inode = 0;
    volume->file.inode = 0;
    volume->reader.first = 0;
    return vfs_status_from_fat(status);
}

/**
 * @brief Return the length of a validated on-disk name.
 * @param[in] text NUL-terminated filename or alias.
 * @return Length in bytes excluding its terminator.
 */
static uint16_t text_length(const char *text) {
    uint16_t length = 0;
    while (text[length])
        ++length;
    return length;
}

/**
 * @brief Check whether a short alias is dot or dot-dot.
 * @param[in] name Decoded short alias.
 * @return Nonzero for one of the two directory links.
 */
static int dot_name(const char *name) {
    return name[0] == '.' && (!name[1] || (name[1] == '.' && !name[2]));
}

/**
 * @brief Assign a volume-local identifier to a directory cluster or a short record.
 * @param[in] disk Mounted FAT geometry.
 * @param[in] entry Parsed entry, including its location for regular files.
 * @return Inode number or zero for malformed metadata.
 */
static vfs_ino_t entry_inode(const struct fat_volume *disk, const struct fat_entry *entry) {
    if (entry->directory) {
        uint32_t cluster = entry->cluster;
        if (!cluster && dot_name(entry->name))
            cluster = disk->root_cluster;
        if (cluster != disk->root_cluster && (cluster < 2 || cluster - 2u >= disk->clusters))
            return 0;
        if (!cluster && entry->sector && !dot_name(entry->name))
            return 0;
        return DIRECTORY_INODE | cluster;
    }
    return entry->sector * 16u + (entry->offset >> 5);
}

/**
 * @brief Decode a FAT modification time for the native 32-bit UTC field.
 * @param[in] date Packed DOS date.
 * @param[in] time Packed DOS time.
 * @return Seconds since 1970 treating the on-disk time as UTC, or zero if invalid.
 */
static uint32_t modified_time(uint16_t date, uint16_t time) {
    static const uint8_t month_days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    unsigned year = 1980u + (date >> 9), month = (date >> 5) & 15u, day = date & 31u;
    unsigned hour = time >> 11, minute = (time >> 5) & 63u, second = (time & 31u) * 2u;
    unsigned days;
    uint32_t stamp;

    if (year > 2038u || !month || month > 12u || !day || hour > 23u || minute > 59u ||
        second > 59u || day > (unsigned)month_days[month - 1u] + (month == 2u && !(year & 3u)))
        return 0;
    days = day - 1u;
    for (unsigned i = 1970u; i < year; ++i)
        days += 365u + !(i & 3u);
    for (unsigned i = 1; i < month; ++i)
        days += month_days[i - 1u] + (i == 2u && !(year & 3u));
    stamp = (uint32_t)days * 86400ul + (uint32_t)hour * 3600ul + minute * 60u + second;
    return stamp <= INT32_MAX ? stamp : 0;
}

/**
 * @brief Resolve a name from a VFS directory anchor on one FAT volume.
 * @param[in,out] volume Mounted volume whose scratch entry receives the result.
 * @param[in] cwd Directory inode, or zero for the root.
 * @param[in] path Pathname on this volume.
 * @param[out] inode Inode number of the resolved object on success.
 * @return VFS_OK or a lookup or metadata error.
 */
static enum vfs_status find_inode(struct fat_vfs_volume *volume, vfs_ino_t cwd, const char *path,
                                  vfs_ino_t *inode) {
    if (cwd && !(cwd & DIRECTORY_INODE))
        return VFS_NOT_DIRECTORY;
    uint32_t cluster = cwd ? cwd & ~DIRECTORY_INODE : volume->disk.root_cluster;
    enum fat_status status = fat_lookup_at(&volume->disk, cluster, path, &volume->entry);
    if (status != FAT_OK)
        return vfs_status_from_fat(status);
    *inode = entry_inode(&volume->disk, &volume->entry);
    return *inode ? VFS_OK : VFS_CORRUPT;
}

/**
 * @brief Set the attributes synthesized for a directory cluster.
 * @param[in] inode Directory inode.
 * @param[out] info Directory metadata.
 */
static void directory_info(vfs_ino_t inode, struct vfs_metadata *info) {
    *info = (struct vfs_metadata){.inode = inode, .mode = MODE_DIRECTORY, .links = 2};
}

/**
 * @brief Cache a regular file's parsed attributes and first cluster.
 * @param[in,out] volume Mounted volume with the file in its scratch entry.
 * @param[in] inode Identifier of the corresponding short record.
 */
static void remember_file(struct fat_vfs_volume *volume, vfs_ino_t inode) {
    const struct fat_entry *entry = &volume->entry;
    volume->file = (struct vfs_metadata){.inode = inode,
                                         .mode = MODE_REGULAR,
                                         .links = 1,
                                         .size = entry->size,
                                         .modified = modified_time(entry->date, entry->time)};
    volume->first_cluster = entry->cluster;
}

/**
 * @brief Open a readable object and verify its allocation chain.
 * @param[in,out] context Mounted FAT adapter.
 * @param[in] cwd Directory inode for relative paths.
 * @param[in] path Pathname on the volume.
 * @param[in] flags VFS open flags.
 * @param[in] mode Unused permissions for creation on a read-only mount.
 * @param[out] inode Identifier to store in the open description.
 * @return VFS_OK, VFS_READ_ONLY, or a lookup, type or media error.
 */
static enum vfs_status fat_open(void *context, vfs_ino_t cwd, const char *path, uint16_t flags,
                                uint16_t mode, vfs_ino_t *inode) {
    struct fat_vfs_volume *volume = context;
    enum fat_status status;
    (void)mode;
    if (flags & (VFS_ACCESS | VFS_CREATE | VFS_TRUNCATE))
        return VFS_READ_ONLY;
    enum vfs_status found = find_inode(volume, cwd, path, inode);
    if (found != VFS_OK)
        return found;
    if (*inode & DIRECTORY_INODE) {
        if (flags & VFS_REGULAR)
            return VFS_NOT_FILE;
        status = fat_open_directory(&volume->disk, volume->entry.cluster, 0, &volume->directory);
        volume->directory_inode = status == FAT_OK ? *inode : 0;
    } else {
        if (flags & VFS_DIRECTORY)
            return VFS_NOT_DIRECTORY;
        status = fat_validate_file(&volume->disk, &volume->entry);
        if (status == FAT_OK)
            remember_file(volume, *inode);
    }
    return vfs_status_from_fat(status);
}

/**
 * @brief Decode the short record for an already-resolved regular file.
 * @param[in,out] volume Mounted FAT adapter.
 * @param[in] inode Identifier of a regular file on this volume.
 * @return VFS_OK with cached attributes, or a type, format or media error.
 */
static enum vfs_status load_file(struct fat_vfs_volume *volume, vfs_ino_t inode) {
    if (!inode || (inode & DIRECTORY_INODE))
        return VFS_NOT_FILE;
    if (volume->file.inode != inode) {
        enum fat_status status =
            fat_entry_at(&volume->disk, inode >> 4, ((uint16_t)inode & 15u) * 32u, &volume->entry);
        if (status != FAT_OK)
            return vfs_status_from_fat(status);
        if (volume->entry.directory)
            return VFS_CORRUPT;
        remember_file(volume, inode);
    }
    return VFS_OK;
}

/**
 * @brief Supply the bytes in the current sector at an open file position.
 * @param[in,out] context Mounted FAT adapter.
 * @param[in] inode Open file identifier.
 * @param[in] position Byte offset in the file.
 * @param[out] data Borrowed span until the next volume call.
 * @param[out] count Available byte count.
 * @return VFS_OK, VFS_END or a media or metadata error.
 */
static enum vfs_status fat_read(void *context, vfs_ino_t inode, uint32_t position,
                                const uint8_t **data, uint16_t *count) {
    struct fat_vfs_volume *volume = context;
    enum vfs_status status = load_file(volume, inode);
    if (status != VFS_OK)
        return status;
    return vfs_status_from_fat(fat_file_span(&volume->disk, &volume->reader, volume->first_cluster,
                                             volume->file.size, position, data, count));
}

/**
 * @brief Read the length of a regular file or zero for a directory.
 * @param[in,out] context Mounted FAT adapter.
 * @param[in] inode Open object identifier.
 * @param[out] size Byte length on success.
 * @return VFS_OK or a metadata or media error.
 */
static enum vfs_status fat_size(void *context, vfs_ino_t inode, uint32_t *size) {
    struct fat_vfs_volume *volume = context;
    if (inode & DIRECTORY_INODE) {
        *size = 0;
        return VFS_OK;
    }
    enum vfs_status status = load_file(volume, inode);
    if (status == VFS_OK)
        *size = volume->file.size;
    return status;
}

/**
 * @brief Advance a FAT directory and lend its decoded names.
 * @param[in,out] context Mounted FAT adapter.
 * @param[in] inode Directory identifier.
 * @param[in,out] position Byte offset in the raw directory stream.
 * @param[out] result Entry with names valid until the next driver call.
 * @return VFS_OK, VFS_END or a seek, metadata or media error.
 */
static enum vfs_status fat_next(void *context, vfs_ino_t inode, uint32_t *position,
                                struct vfs_dirent *result) {
    struct fat_vfs_volume *volume = context;
    enum fat_status status;
    if (!(inode & DIRECTORY_INODE))
        return VFS_NOT_DIRECTORY;
    if (*position & 31u)
        return VFS_BAD_SEEK;
    if (volume->directory_inode != inode || volume->directory.position != *position) {
        volume->directory_inode = 0;
        status = fat_open_directory(&volume->disk, inode & ~DIRECTORY_INODE, *position,
                                    &volume->directory);
        if (status != FAT_OK)
            return vfs_status_from_fat(status);
        volume->directory_inode = inode;
    }
    status = fat_next_entry(&volume->disk, &volume->directory, &volume->entry);
    if (status != FAT_OK) {
        volume->directory_inode = 0;
        return vfs_status_from_fat(status);
    }
    result->inode = entry_inode(&volume->disk, &volume->entry);
    if (!result->inode)
        return VFS_CORRUPT;
    result->offset = volume->directory.position - 32u;
    result->alias = volume->entry.name;
    result->legacy_name = volume->entry.oem_name;
    result->full_name = volume->entry.long_name[0] ? volume->entry.long_name : result->alias;
    *position = volume->directory.position;
    return VFS_OK;
}

/**
 * @brief Find the name of a directory in its parent by cluster number.
 * @param[in,out] volume Mounted FAT adapter and its scratch entry.
 * @param[in] parent Parent directory cluster.
 * @param[in] child Cluster identifying the child directory.
 * @return VFS_OK with a decoded entry or a metadata or media error.
 */
static enum vfs_status name_in_parent(struct fat_vfs_volume *volume, uint32_t parent,
                                      uint32_t child) {
    struct fat_cursor cursor;
    enum fat_status status = fat_open_directory(&volume->disk, parent, 0, &cursor);
    if (status != FAT_OK)
        return vfs_status_from_fat(status);
    for (;;) {
        status = fat_next_entry(&volume->disk, &cursor, &volume->entry);
        if (status != FAT_OK)
            return status == FAT_END ? VFS_CORRUPT : vfs_status_from_fat(status);
        if (volume->entry.directory && volume->entry.cluster == child &&
            !dot_name(volume->entry.name))
            return VFS_OK;
    }
}

/**
 * @brief Follow parent clusters and build a directory path from right to left.
 * @param[in,out] volume Mounted FAT adapter.
 * @param[in] cluster Directory whose path is needed.
 * @param[out] path Buffer for the returned absolute path.
 * @param[in] size Capacity of path including the terminator.
 * @param[in] aliases Nonzero to use only the shorter aliases.
 * @return VFS_OK or a buffer, metadata or media error.
 */
static enum vfs_status build_path(struct fat_vfs_volume *volume, uint32_t cluster, char *path,
                                  uint16_t size, int aliases) {
    if (size < 2u)
        return VFS_SHORT_BUFFER;
    char *start = path + size - 1u;
    *start = 0;
    while (cluster != volume->disk.root_cluster) {
        enum fat_status found = fat_lookup_at(&volume->disk, cluster, "..", &volume->entry);
        if (found != FAT_OK)
            return found == FAT_NOT_FOUND ? VFS_CORRUPT : vfs_status_from_fat(found);
        uint32_t parent = volume->entry.cluster;
        if (!volume->entry.directory || parent == cluster)
            return VFS_CORRUPT;
        enum vfs_status status = name_in_parent(volume, parent, cluster);
        if (status != VFS_OK)
            return status;
        const char *name =
            !aliases && volume->entry.long_name[0] ? volume->entry.long_name : volume->entry.name;
        uint16_t length = text_length(name);
        if (length >= (uint16_t)(start - path))
            return VFS_SHORT_BUFFER;
        for (unsigned i = length; i != 0; --i)
            *--start = name[i - 1u];
        *--start = '/';
        cluster = parent;
    }
    if (!*start)
        *--start = '/';
    while ((*path++ = *start++) != 0) {
    }
    return VFS_OK;
}

/**
 * @brief Return a pathname for a directory using long names when they fit.
 * @param[in,out] context Mounted FAT adapter.
 * @param[in] cwd Directory inode, or zero for the root.
 * @param[out] path NUL-terminated absolute path on success.
 * @param[in] size Capacity of path in bytes.
 * @return VFS_OK or a buffer, media or lookup error.
 */
static enum vfs_status fat_getcwd(void *context, vfs_ino_t cwd, char *path, uint16_t size) {
    struct fat_vfs_volume *volume = context;
    uint32_t cluster = cwd ? cwd & ~DIRECTORY_INODE : volume->disk.root_cluster;
    if (cwd && !(cwd & DIRECTORY_INODE))
        return VFS_NOT_DIRECTORY;
    enum vfs_status status = build_path(volume, cluster, path, size, 0);
    return status == VFS_SHORT_BUFFER ? build_path(volume, cluster, path, size, 1) : status;
}

/**
 * @brief Resolve attributes for a named object in a FAT directory.
 * @param[in,out] context Mounted FAT adapter.
 * @param[in] cwd Starting directory inode for relative paths.
 * @param[in] path Name of the object to inspect.
 * @param[out] info Attributes on success.
 * @param[in] follow Unused symbolic link policy on FAT.
 * @return VFS_OK or a path, metadata or media error.
 */
static enum vfs_status fat_path_info(void *context, vfs_ino_t cwd, const char *path,
                                     struct vfs_metadata *info, int follow) {
    struct fat_vfs_volume *volume = context;
    vfs_ino_t inode;
    (void)follow;
    enum vfs_status status = find_inode(volume, cwd, path, &inode);
    if (status == VFS_OK) {
        if (inode & DIRECTORY_INODE) {
            directory_info(inode, info);
        } else {
            remember_file(volume, inode);
            *info = volume->file;
        }
    }
    return status;
}

/**
 * @brief Report attributes of an open FAT file or directory.
 * @param[in,out] context Mounted FAT adapter.
 * @param[in] inode Open object identifier.
 * @param[out] info Metadata on success.
 * @return VFS_OK or a metadata or media error.
 */
static enum vfs_status fat_inode_info(void *context, vfs_ino_t inode, struct vfs_metadata *info) {
    struct fat_vfs_volume *volume = context;
    if (inode & DIRECTORY_INODE) {
        directory_info(inode, info);
        return VFS_OK;
    }
    enum vfs_status status = load_file(volume, inode);
    if (status == VFS_OK)
        *info = volume->file;
    return status;
}

const struct vfs_driver fat_vfs_driver = {
    .open = fat_open,
    .read = fat_read,
    .size = fat_size,
    .next = fat_next,
    .getcwd = fat_getcwd,
    .path_info = fat_path_info,
    .inode_info = fat_inode_info,
};
