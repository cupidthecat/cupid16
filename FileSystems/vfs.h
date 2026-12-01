#ifndef CUPID16_VFS_H
#define CUPID16_VFS_H

#include <stdint.h>

#define VFS_DESCRIPTOR_COUNT 8u

enum vfs_status {
    VFS_OK,
    VFS_END,
    VFS_UNMOUNTED,
    VFS_BUSY,
    VFS_BAD_DESCRIPTOR,
    VFS_TABLE_FULL,
    VFS_BAD_PATH,
    VFS_NOT_FOUND,
    VFS_NOT_DIRECTORY,
    VFS_NOT_FILE,
    VFS_CORRUPT,
    VFS_IO,
    VFS_BAD_SEEK,
};

enum vfs_origin {
    VFS_FROM_START,
    VFS_FROM_CURRENT,
    VFS_FROM_END,
};

struct vfs_node {
    uint16_t number;
    uint32_t size;
};

/**
 * Driver methods for a read-only mount. Keep inode numbers and sizes stable
 * across opens and reads. A read lends bytes until the next driver call.
 */
struct vfs_driver {
    enum vfs_status (*lookup)(void *volume, const char *path, struct vfs_node *node);
    enum vfs_status (*read)(void *volume, uint16_t number, uint32_t position,
                            const uint8_t **data, uint16_t *count);
};

struct vfs_descriptor {
    struct vfs_node node;
    uint32_t position;
    uint16_t used;
};

/** Start with zeroed storage and serialize all access to the mount and table. */
struct vfs_table {
    const struct vfs_driver *driver;
    void *volume;
    struct vfs_descriptor files[VFS_DESCRIPTOR_COUNT];
};

/**
 * Attach a prepared volume. Keep it and its driver valid until unmounting.
 * @return VFS_BUSY if a volume is already attached.
 */
enum vfs_status vfs_mount(struct vfs_table *table, const struct vfs_driver *driver, void *volume);

/** Detach a volume after all its descriptors have been closed. */
enum vfs_status vfs_unmount(struct vfs_table *table);

/** Open a regular file with its own position, initially zero. */
enum vfs_status vfs_open(struct vfs_table *table, const char *path, uint16_t *descriptor);

/**
 * Copy up to the requested number of bytes and advance the descriptor.
 * @param buffer Caller storage outside the mounted volume.
 * @param count Receives the bytes actually copied. A short read can end
 *        at EOF or at an error, which the next read at that position reports.
 * @return VFS_END if a nonempty request starts at EOF.
 */
enum vfs_status vfs_read(struct vfs_table *table, uint16_t descriptor, uint8_t *buffer,
                         uint16_t requested, uint16_t *count);

/**
 * Set the descriptor position relative to the start, current position, or EOF.
 * Seeking past EOF is allowed. Out-of-range seeks leave the position unchanged.
 * @param position Receives the new position on success.
 */
enum vfs_status vfs_seek(struct vfs_table *table, uint16_t descriptor, int32_t offset,
                         enum vfs_origin origin, uint32_t *position);

/** Seek within an ABI's offset range without changing position on failure. */
enum vfs_status vfs_seek_bounded(struct vfs_table *table, uint16_t descriptor, int32_t offset,
                                 enum vfs_origin origin, uint32_t limit, uint32_t *position);

/** Release a descriptor so a subsequent open can reuse the slot. */
enum vfs_status vfs_close(struct vfs_table *table, uint16_t descriptor);

#endif
