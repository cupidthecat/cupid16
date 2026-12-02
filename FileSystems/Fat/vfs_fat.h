/**
 * @file vfs_fat.h
 * @brief Read-only VFS state for a mounted FAT volume.
 */
#ifndef CUPID16_VFS_FAT_H
#define CUPID16_VFS_FAT_H

#include "fat_internal.h"
#include "vfs.h"

/** @brief Bounded FAT state owned by one native mount. */
struct fat_vfs_volume {
    struct fat_volume disk;        ///< Geometry and the two sector buffers.
    struct fat_entry entry;        ///< Scratch record and borrowed directory names.
    struct fat_cursor directory;   ///< Resume point for the most recent directory stream.
    vfs_ino_t directory_inode;     ///< Directory whose cursor is cached, or zero.
    struct fat_read_cursor reader; ///< Last cluster visited during a positional read.
    struct vfs_metadata file;      ///< Cached regular file attributes, or inode zero.
    uint32_t first_cluster;        ///< First cluster of the cached regular file.
};

/** @brief VFS callbacks for a read-only FAT12, FAT16 or FAT32 mount. */
extern const struct vfs_driver fat_vfs_driver;

/**
 * @brief Open the read-only adapter and verify the root directory chain.
 * @param[out] volume Caller-owned adapter used only after VFS_OK.
 * @param[in] read Callback for absolute 512-byte device sectors.
 * @param[in] device Opaque context for read.
 * @param[in] sectors Total device capacity in sectors.
 * @param[in] partition Primary MBR slot, or zero for a raw volume.
 * @return VFS_OK or a mount error.
 */
enum vfs_status fat_vfs_mount(struct fat_vfs_volume *volume, fat_reader read, void *device,
                              uint32_t sectors, uint8_t partition);

#endif
