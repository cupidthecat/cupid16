/**
 * @file mount.h
 * @brief Locate paths and manage external volumes in the native mount table.
 */
#ifndef CUPID16_MOUNT_H
#define CUPID16_MOUNT_H

#include "vfs.h"

/** @brief A directory or inode in the native mount table. */
struct mount_location {
    uint16_t volume; ///< Mount slot. Zero denotes the boot volume.
    vfs_ino_t inode; ///< Inode within the volume, or zero for its root.
};

/** @brief How to resolve the last component of a path. */
enum mount_lookup {
    MOUNT_FOLLOW,   ///< Follow a final symbolic link.
    MOUNT_NOFOLLOW, ///< Inspect a final symbolic link unless followed by a slash.
    MOUNT_ENTRY,    ///< Resolve the parent and preserve the final component.
};

/** @brief Driver, starting directory and remainder of a resolved path. */
struct mount_path {
    struct vfs_table *table;      ///< Driver and volume that receive the operation.
    struct mount_location start;  ///< Anchor for the remaining pathname.
    const char *path;             ///< Borrows the input path or the local component buffer.
    uint16_t covered;             ///< Nonzero if an entry lookup ended on a live mount point.
    char leaf[VFS_PATH_MAX + 2u]; ///< Single component with room for a final slash.
};

/**
 * @brief Set the boot volume used by native programs.
 * @param[in] root Persistent VFS table used for the boot volume.
 */
void mount_set_root(struct vfs_table *root);

/**
 * @brief Map a borrowed VFS table to its native volume slot.
 * @param[in] table An attached volume table.
 * @return Native volume slot, zero for the boot volume.
 */
uint16_t mount_number(const struct vfs_table *table);

/**
 * @brief Look up an attached volume by slot.
 * @param[in] volume Native volume slot.
 * @return Borrowed VFS table, or null for a detached slot.
 */
struct vfs_table *mount_table(uint16_t volume);

struct mount_info;

/**
 * @brief Describe the next attached volume in device-number order.
 * @param[in] after Last device returned, or zero for the system volume.
 * @param[out] info Record filled if another attachment exists.
 * @return Nonzero if a record was filled.
 */
int mount_next(uint16_t after, struct mount_info *info);

/**
 * @brief Check that a volume is still accessible, including cached operations.
 * @param[in] volume Native volume slot.
 * @return VFS_OK or the error preventing access.
 */
enum vfs_status mount_ready(uint16_t volume);

/**
 * @brief Parse an external BIOS drive and optional primary partition.
 * @param[in] source A NUL-terminated fd1, hd0:N or hd1:N device name.
 * @param[out] drive BIOS drive on success.
 * @param[out] partition MBR slot 1 to 4, or zero on a diskette.
 * @return Nonzero on success.
 */
int mount_device(const char *source, uint16_t *drive, uint16_t *partition);

/**
 * @brief Check whether an external drive is reserved by a mount.
 * @param[in] drive BIOS drive number.
 * @return Nonzero while a volume from that drive is attached.
 */
int mount_has_drive(uint16_t drive);

/**
 * @brief Find an attachment by device, including mounts behind lost media.
 * @param[in] drive BIOS drive number.
 * @param[in] partition MBR slot or zero for a diskette.
 * @return Attached volume slot or zero when the device is not mounted.
 */
uint16_t mount_by_device(uint16_t drive, uint16_t partition);

/**
 * @brief Test for a mount that covers a node or depends on its volume.
 * @param[in] location Covered inode, or inode zero to check the whole volume.
 * @return Nonzero if an attached volume depends on that location.
 */
int mount_has_child(struct mount_location location);

/**
 * @brief Open a device and attach its root over an existing directory.
 * @param[in] drive BIOS drive number with exclusive access available.
 * @param[in] partition MBR slot, or zero for a diskette.
 * @param[in] point Covered directory inode on its original volume.
 * @param[in] read_only Nonzero to suppress all writes.
 * @return VFS_OK or the error that prevented attaching the volume.
 */
enum vfs_status mount_attach(uint16_t drive, uint16_t partition, struct mount_location point,
                             int read_only);

/**
 * @brief Detach an external volume after the caller has checked open references.
 * @param[in] volume Slot of the external mount to release.
 * @return VFS_OK, VFS_BUSY for a nested mount, or an invalid mount error.
 */
enum vfs_status mount_detach(uint16_t volume);

/**
 * @brief Resolve a path from its anchor and switch drivers at mount points.
 * @param[in] start Starting directory for relative paths.
 * @param[in] path NUL-terminated path. An absolute path starts at the boot volume.
 * @param[in] lookup Handling of the final component.
 * @param[out] result Route to pass to the selected driver on success.
 * @return VFS_OK or the error while resolving an intermediate component.
 */
enum vfs_status mount_resolve(struct mount_location start, const char *path,
                              enum mount_lookup lookup, struct mount_path *result);

/**
 * @brief Resolve an attached volume root by path, even after its medium is lost.
 * @param[in] start Starting directory for relative paths.
 * @param[in] path NUL-terminated pathname of the mount point.
 * @param[out] volume Slot of the mount to release on success.
 * @return VFS_OK or the lookup or mount error.
 */
enum vfs_status mount_find(struct mount_location start, const char *path, uint16_t *volume);

/**
 * @brief Return a native working directory path through all its mount points.
 * @param[in] start Directory to describe.
 * @param[out] path Buffer for the NUL-terminated result.
 * @param[in] size Capacity of path in bytes.
 * @return VFS_OK or a path, media or buffer error.
 */
enum vfs_status mount_getcwd(struct mount_location start, char *path, uint16_t size);

#endif
