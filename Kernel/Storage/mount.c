/**
 * @file mount.c
 * @brief Attach external volumes and resolve paths across mount points.
 */
#include "mount.h"
#include "../../LibC/include/sys/mount.h"
#include "Fat/vfs_fat.h"
#include "minix.h"
#include "root_disk.h"
#include "rtc.h"

#define EXTERNAL_VOLUMES (CUPID16_MOUNT_LIMIT - 1u)
#define SECTOR_BYTES 512u
#define PATH_BYTES 512u
#define SYMLINK_LIMIT 6u
#define MODE_TYPE 0170000u
#define MODE_DIRECTORY 0040000u
#define MODE_SYMLINK 0120000u

/** @brief External device reservation and filesystem state for one mount slot. */
struct mounted_volume {
    struct vfs_table table; ///< Attached driver and volume.

    union {
        struct minix_volume minix; ///< Writable or read-only MINIX state.
        struct fat_vfs_volume fat; ///< Read-only FAT state.
    } fs;                          ///< Exactly one driver's fixed caches are active.
    struct mount_location point; ///< Covered directory in the parent volume.
    uint32_t first;              ///< First sector on the device.
    uint16_t drive;              ///< BIOS drive number.
    uint16_t partition;          ///< Selected MBR slot, or zero for raw floppy media.
    vfs_ino_t root;              ///< Root inode number within this volume.
    uint16_t lost;               ///< Nonzero after a diskette change or transfer failure.
};

static struct mounted_volume volumes[EXTERNAL_VOLUMES]; ///< Mounted external drives by slot.
static struct vfs_table *boot_volume;                   ///< Root of the native path namespace.
static uint16_t volume_count;                           ///< Number of attached external volumes.
static uint8_t sector_buffer[SECTOR_BYTES];             ///< Kernel DMA buffer for mounted media.

/** @brief Return the sector capacity of an external BIOS drive. */
extern uint32_t bios_media_size(uint16_t drive);
/** @brief Transfer one absolute sector. A return of one indicates success. */
extern int16_t bios_media_transfer(uint16_t drive, uint32_t sector, void *buffer, uint16_t write);
/** @brief Check for an unchanged diskette. A zero includes unsupported firmware. */
extern uint16_t bios_media_unchanged(uint16_t drive);

void mount_set_root(struct vfs_table *root) {
    boot_volume = root;
}

struct vfs_table *mount_table(uint16_t volume) {
    if (!volume)
        return boot_volume;
    if (volume <= EXTERNAL_VOLUMES && volumes[volume - 1u].table.driver)
        return &volumes[volume - 1u].table;
    return 0;
}

int mount_next(uint16_t after, struct mount_info *info) {
    for (uint16_t slot = after; slot <= EXTERNAL_VOLUMES; ++slot) {
        const struct vfs_table *table = mount_table(slot);
        if (!table)
            continue;
        *info = (struct mount_info){.device = slot + 1u};
        if (table->driver == &fat_vfs_driver ||
            !((const struct minix_volume *)table->volume)->write_sector)
            info->flags = MOUNT_READ_ONLY;
        if (!slot) {
            if (mount_ready(0) != VFS_OK)
                info->flags |= MOUNT_UNAVAILABLE;
            info->source[0] = 'r';
            info->source[1] = 'o';
            info->source[2] = 'o';
            info->source[3] = 't';
            info->target[0] = '/';
            return 1;
        }
        const struct mounted_volume *volume = &volumes[slot - 1u];
        info->source[0] = volume->partition ? 'h' : 'f';
        info->source[1] = 'd';
        info->source[2] = volume->partition ? '0' + (volume->drive - 0x80u) : '1';
        if (volume->partition) {
            info->source[3] = ':';
            info->source[4] = '0' + volume->partition;
        }
        if (mount_getcwd(volume->point, info->target, sizeof info->target) != VFS_OK) {
            info->target[0] = 0;
            info->flags |= MOUNT_UNAVAILABLE;
        }
        if (mount_ready(slot) != VFS_OK)
            info->flags |= MOUNT_UNAVAILABLE;
        return 1;
    }
    return 0;
}

uint16_t mount_number(const struct vfs_table *table) {
    if (table == boot_volume)
        return 0;
    for (uint16_t index = 0; index < EXTERNAL_VOLUMES; ++index) {
        if (table == &volumes[index].table)
            return index + 1u;
    }
    return 0;
}

/**
 * @brief Check for a diskette change before using the filesystem or its caches.
 * @param[in,out] volume External volume whose loss is latched until unmount.
 * @return VFS_OK or VFS_IO after the original diskette can no longer be verified.
 */
static enum vfs_status medium_ready(struct mounted_volume *volume) {
    if (volume->drive == 1u && !volume->lost && !bios_media_unchanged(1))
        volume->lost = 1;
    return volume->lost ? VFS_IO : VFS_OK;
}

enum vfs_status mount_ready(uint16_t volume) {
    if (!volume)
        return root_disk_ready() ? VFS_OK : VFS_IO;
    if (!mount_table(volume))
        return VFS_UNMOUNTED;
    return medium_ready(&volumes[volume - 1u]);
}

int mount_device(const char *source, uint16_t *drive, uint16_t *partition) {
    if (source[0] == 'f' && source[1] == 'd' && source[2] == '1' && !source[3]) {
        *drive = 1;
        *partition = 0;
        return 1;
    }
    if (source[0] == 'h' && source[1] == 'd' && (source[2] == '0' || source[2] == '1') &&
        source[3] == ':' && source[4] >= '1' && source[4] <= '4' && !source[5]) {
        *drive = 0x80u + (source[2] - '0');
        *partition = source[4] - '0';
        return 1;
    }
    return 0;
}

int mount_has_drive(uint16_t drive) {
    for (unsigned index = 0; index < EXTERNAL_VOLUMES; ++index) {
        if (volumes[index].table.driver && volumes[index].drive == drive)
            return 1;
    }
    return 0;
}

uint16_t mount_by_device(uint16_t drive, uint16_t partition) {
    for (uint16_t index = 0; index < EXTERNAL_VOLUMES; ++index) {
        const struct mounted_volume *volume = &volumes[index];
        if (volume->table.driver && volume->drive == drive && volume->partition == partition)
            return index + 1u;
    }
    return 0;
}

/**
 * @brief Find a mount covering a directory or depending on a parent volume.
 * @param[in] point Covered inode, or inode zero to match any child in the volume.
 * @return Slot of the first attached child, or zero when absent.
 */
static uint16_t covering_mount(struct mount_location point) {
    for (uint16_t index = 0; index < EXTERNAL_VOLUMES; ++index) {
        const struct mounted_volume *volume = &volumes[index];
        if (volume->table.driver && volume->point.volume == point.volume &&
            (!point.inode || volume->point.inode == point.inode))
            return index + 1u;
    }
    return 0;
}

int mount_has_child(struct mount_location location) {
    return covering_mount(location) != 0;
}

/**
 * @brief Transfer one sector through the BIOS kernel DMA buffer.
 * @param[in,out] volume External mount and its sticky media status.
 * @param[in] sector Absolute device sector.
 * @param[in] write Nonzero to store the prepared DMA buffer.
 * @return Nonzero after a complete transfer.
 */
static uint16_t transfer_sector(struct mounted_volume *volume, uint32_t sector, uint16_t write) {
    if (medium_ready(volume) != VFS_OK || !bios_media_size(volume->drive))
        return 0;
    if (bios_media_transfer(volume->drive, sector, sector_buffer, write) == 1)
        return 1;
    if (volume->drive == 1)
        volume->lost = 1;
    return 0;
}

/**
 * @brief Read an absolute device sector into a filesystem's cache.
 * @param[in,out] device External mount owning the drive.
 * @param[in] sector Absolute device sector.
 * @param[out] bytes Buffer of at least 512 bytes.
 * @return Zero on a complete read or nonzero on media failure.
 */
static int read_fat_sector(void *device, uint32_t sector, uint8_t *bytes) {
    if (!transfer_sector(device, sector, 0))
        return 1;
    for (unsigned index = 0; index < SECTOR_BYTES; ++index)
        bytes[index] = sector_buffer[index];
    return 0;
}

/**
 * @brief Fill a MINIX cache sector from the attached device.
 * @param[in,out] device Mount owning the partition and drive.
 * @param[in] sector Sector relative to that volume.
 * @param[out] destination Buffer of at least 512 bytes.
 * @return Nonzero after a complete read.
 */
static uint16_t read_sector(void *device, uint16_t sector, void *destination) {
    struct mounted_volume *volume = device;
    return !read_fat_sector(volume, volume->first + sector, destination);
}

/**
 * @brief Commit a MINIX sector from the caller's cache.
 * @param[in,out] device Mount owning the partition and drive.
 * @param[in] sector Sector relative to that volume.
 * @param[in] source Buffer containing 512 bytes to write.
 * @return Nonzero after a complete write.
 */
static uint16_t write_sector(void *device, uint16_t sector, const void *source) {
    struct mounted_volume *volume = device;
    const uint8_t *bytes = source;
    for (unsigned index = 0; index < SECTOR_BYTES; ++index)
        sector_buffer[index] = bytes[index];
    return transfer_sector(volume, volume->first + sector, 1);
}

/**
 * @brief Decode an unaligned 32-bit MBR field.
 * @param[in] bytes Four little-endian bytes.
 * @return Decoded value.
 */
static uint32_t read_long(const uint8_t *bytes) {
    uint16_t low = bytes[0] | (uint16_t)bytes[1] << 8;
    uint16_t high = bytes[2] | (uint16_t)bytes[3] << 8;
    return low | (uint32_t)high << 16;
}

/**
 * @brief Identify the filesystem type and reserve the selected primary partition.
 * @param[in,out] volume External volume receiving its start sector.
 * @param[in] slot Primary MBR entry number from 1 to 4.
 * @param[in,out] sectors Device capacity on entry and partition length on success.
 * @param[in] read_only Nonzero when an overlapping partition cannot be modified.
 * @param[out] has_minix Nonzero for a MINIX type, zero for a FAT type.
 * @return VFS_OK or an invalid partition or media error.
 */
static enum vfs_status read_partition(struct mounted_volume *volume, uint16_t slot,
                                      uint32_t *sectors, int read_only, int *has_minix) {
    const uint8_t *entries = sector_buffer + 446u;
    const uint8_t *entry = entries + (slot - 1u) * 16u;
    uint32_t first, length;
    if (bios_media_transfer(volume->drive, 0, sector_buffer, 0) != 1)
        return VFS_IO;
    if (sector_buffer[510] != 0x55u || sector_buffer[511] != 0xaau)
        return VFS_INVALID;
    *has_minix = entry[4] == 0x81u;
    if (!*has_minix && !fat_partition_type(entry[4]))
        return VFS_INVALID;
    first = read_long(entry + 8);
    length = read_long(entry + 12);
    if (!first || first >= *sectors || !length || length > *sectors - first)
        return VFS_CORRUPT;
    if (*has_minix && !read_only) {
        for (unsigned index = 0; index < 4; ++index) {
            const uint8_t *other = entries + index * 16u;
            if (other != entry && other[4]) {
                uint32_t start = read_long(other + 8), count = read_long(other + 12);
                if (count && start < first + length && (start >= first || count > first - start))
                    return VFS_CORRUPT;
            }
        }
    }
    volume->first = first;
    *sectors = length;
    return VFS_OK;
}

enum vfs_status mount_attach(uint16_t drive, uint16_t partition, struct mount_location point,
                             int read_only) {
    struct mounted_volume *volume = 0;
    struct vfs_metadata root;
    uint32_t capacity, sectors;
    int has_minix = 1;
    enum vfs_status status;
    if (!point.inode || covering_mount(point) || mount_has_drive(drive))
        return VFS_BUSY;
    status = vfs_stat(mount_table(point.volume), 0, "/", &root);
    if (status != VFS_OK || point.inode == root.inode)
        return status == VFS_OK ? VFS_BUSY : status;
    for (unsigned index = 0; index < EXTERNAL_VOLUMES; ++index) {
        if (!volumes[index].table.driver) {
            volume = &volumes[index];
            break;
        }
    }
    if (!volume)
        return VFS_TABLE_FULL;
    capacity = bios_media_size(drive);
    if (!capacity)
        return VFS_IO;
    sectors = capacity;
    volume->drive = drive;
    volume->partition = partition;
    volume->lost = 0;
    volume->first = 0;
    if (partition) {
        status = read_partition(volume, partition, &sectors, read_only, &has_minix);
        if (status != VFS_OK)
            return status;
    } else {
        int16_t initial = bios_media_transfer(drive, 0, sector_buffer, 0);
        if (initial < 0)
            initial = bios_media_transfer(drive, 0, sector_buffer, 0);
        if (initial != 1 || medium_ready(volume) != VFS_OK)
            return VFS_IO;
    }
    if (has_minix) {
        uint16_t limit = sectors < UINT16_MAX ? (uint16_t)sectors : UINT16_MAX;
        enum minix_status result = minix_mount(&volume->fs.minix, limit, volume, read_sector,
                                               read_only ? 0 : write_sector);
        if (result == MINIX_OK) {
            volume->fs.minix.clock = rtc_time;
            vfs_mount(&volume->table, &minix_vfs_driver, &volume->fs.minix);
        } else if (partition || result != MINIX_FORMAT) {
            return vfs_status_from_minix(result);
        } else {
            has_minix = 0;
        }
    }
    if (!has_minix) {
        status =
            fat_vfs_mount(&volume->fs.fat, read_fat_sector, volume, capacity, (uint8_t)partition);
        if (status != VFS_OK)
            return status;
        if (!read_only)
            return VFS_READ_ONLY;
        vfs_mount(&volume->table, &fat_vfs_driver, &volume->fs.fat);
    }
    status = vfs_stat(&volume->table, 0, "/", &root);
    if (status != VFS_OK || (root.mode & MODE_TYPE) != MODE_DIRECTORY) {
        vfs_unmount(&volume->table);
        return status == VFS_OK ? VFS_CORRUPT : status;
    }
    volume->point = point;
    volume->root = root.inode;
    ++volume_count;
    return VFS_OK;
}

enum vfs_status mount_detach(uint16_t volume) {
    struct vfs_table *table = mount_table(volume);
    enum vfs_status status;
    if (!volume || !table)
        return VFS_INVALID;
    if (covering_mount((struct mount_location){volume, 0}))
        return VFS_BUSY;
    status = vfs_unmount(table);
    if (status == VFS_OK)
        --volume_count;
    return status;
}

/**
 * @brief Resolve one name without following its final symbolic link.
 * @param[in] start Parent directory for the lookup.
 * @param[in] name One NUL-terminated component with no trailing slash.
 * @param[out] info Inode metadata on success.
 * @return The lookup or media status.
 */
static enum vfs_status lookup_component(struct mount_location start, const char *name,
                                        struct vfs_metadata *info) {
    enum vfs_status status = mount_ready(start.volume);
    return status == VFS_OK ? vfs_lstat(mount_table(start.volume), start.inode, name, info)
                            : status;
}

/**
 * @brief Replace a symbolic link with its target and the unconsumed path.
 * @param[in] start Directory containing the symbolic link.
 * @param[in] name Name of the link in start.
 * @param[in] suffix Remaining original path, including any leading slash.
 * @param[out] expanded Buffer of PATH_BYTES bytes distinct from suffix.
 * @return VFS_OK or the lookup or pathname length error.
 */
static enum vfs_status expand_link(struct mount_location start, const char *name,
                                   const char *suffix, char *expanded) {
    const uint8_t *bytes;
    uint16_t length;
    enum vfs_status status =
        vfs_readlink(mount_table(start.volume), start.inode, name, &bytes, &length);
    if (status != VFS_OK)
        return status;
    if (length >= PATH_BYTES)
        return VFS_BAD_PATH;
    for (unsigned i = 0; i < length; ++i)
        expanded[i] = bytes[i];
    while (*suffix && length < PATH_BYTES - 1u)
        expanded[length++] = *suffix++;
    if (*suffix)
        return VFS_BAD_PATH;
    expanded[length] = 0;
    return VFS_OK;
}

enum vfs_status mount_resolve(struct mount_location start, const char *path,
                              enum mount_lookup lookup, struct mount_path *result) {
    char redirects[2][PATH_BYTES];
    unsigned links = 0;
    struct vfs_metadata info;
    enum vfs_status status;
    const char *remainder;

    result->covered = 0;
    if (!volume_count || !*path) {
        if (*path == '/')
            start = (struct mount_location){0, 0};
        remainder = path;
        goto resolved;
    }
    if (*path == '/')
        start = (struct mount_location){0, 0};
    for (;;) {
        const char *suffix, *next;
        uint16_t length = 0, crossing;
        int dot, dotdot;
        while (*path == '/')
            ++path;
        if (!*path) {
            remainder = start.inode ? "." : "/";
            break;
        }
        while (path[length] && path[length] != '/') {
            if (length == VFS_PATH_MAX)
                return VFS_BAD_PATH;
            result->leaf[length] = path[length];
            ++length;
        }
        result->leaf[length] = 0;
        suffix = path + length;
        next = suffix;
        while (*next == '/')
            ++next;
        dot = length == 1 && path[0] == '.';
        dotdot = length == 2 && path[0] == '.' && path[1] == '.';
        if (lookup != MOUNT_ENTRY || *next || (!dot && !dotdot)) {
            if (dotdot && start.volume &&
                (!start.inode || start.inode == volumes[start.volume - 1u].root))
                start = volumes[start.volume - 1u].point;
            status = lookup_component(start, result->leaf, &info);
            if (status != VFS_OK && (status != VFS_NOT_FOUND || *next))
                return status;
        } else {
            status = VFS_NOT_FOUND;
        }
        if (status == VFS_OK) {
            crossing = !dot && !dotdot && (info.mode & MODE_TYPE) == MODE_DIRECTORY
                           ? covering_mount((struct mount_location){start.volume, info.inode})
                           : 0;
            if (crossing && lookup == MOUNT_ENTRY && !*next) {
                result->covered = crossing;
            } else if (crossing) {
                start = (struct mount_location){crossing, 0};
                path = next;
                continue;
            }
            if ((info.mode & MODE_TYPE) == MODE_SYMLINK &&
                (*next || (lookup != MOUNT_ENTRY && (lookup == MOUNT_FOLLOW || *suffix)))) {
                char *expanded = redirects[links % 2u];
                if (++links > SYMLINK_LIMIT)
                    return VFS_LINK_LOOP;
                status = expand_link(start, result->leaf, suffix, expanded);
                if (status != VFS_OK)
                    return status;
                path = expanded;
                if (*path == '/')
                    start = (struct mount_location){0, 0};
                continue;
            }
        }
        if (!*next) {
            if (*suffix) {
                result->leaf[length] = '/';
                result->leaf[length + 1u] = 0;
            }
            remainder = result->leaf;
            break;
        }
        if ((info.mode & MODE_TYPE) != MODE_DIRECTORY)
            return VFS_NOT_DIRECTORY;
        start.inode = info.inode;
        path = next;
    }
resolved:
    result->start = start;
    result->table = mount_table(start.volume);
    result->path = remainder;
    return result->table ? VFS_OK : VFS_UNMOUNTED;
}

enum vfs_status mount_find(struct mount_location start, const char *path, uint16_t *volume) {
    struct mount_path result;
    struct vfs_metadata info;
    enum vfs_status status = mount_resolve(start, path, MOUNT_FOLLOW, &result);
    if (status != VFS_OK)
        return status;
    if (!result.start.volume)
        return VFS_INVALID;
    if (result.path[0] != '/' || result.path[1]) {
        status = mount_ready(result.start.volume);
        if (status == VFS_OK)
            status = vfs_stat(result.table, result.start.inode, result.path, &info);
        if (status != VFS_OK)
            return status;
        if (info.inode != volumes[result.start.volume - 1u].root)
            return VFS_INVALID;
    }
    *volume = result.start.volume;
    return VFS_OK;
}

/**
 * @brief Count path bytes excluding the terminator.
 * @param[in] path A complete, bounded NUL-terminated path.
 * @return Number of path bytes.
 */
static uint16_t path_length(const char *path) {
    uint16_t length = 0;
    while (path[length])
        ++length;
    return length;
}

enum vfs_status mount_getcwd(struct mount_location start, char *path, uint16_t size) {
    struct mount_location ancestors[EXTERNAL_VOLUMES + 1u];
    char *end = path;
    uint16_t depth = 0;
    while (start.volume) {
        ancestors[depth++] = start;
        start = volumes[start.volume - 1u].point;
    }
    ancestors[depth++] = start;
    while (depth) {
        struct mount_location directory = ancestors[--depth];
        enum vfs_status status = mount_ready(directory.volume);
        if (status == VFS_OK)
            status = vfs_getcwd(mount_table(directory.volume), directory.inode, end, size);
        if (status != VFS_OK)
            return status;
        uint16_t length = path_length(end);
        if (length == 1u && end != path) {
            *end = 0;
        } else {
            end += length;
            size -= length;
        }
    }
    return VFS_OK;
}
