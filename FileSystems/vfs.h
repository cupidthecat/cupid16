#ifndef CUPID16_VFS_H
#define CUPID16_VFS_H

#include <stdint.h>

#define VFS_DESCRIPTOR_COUNT 8u
#define VFS_NAME_MAX 30u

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
    VFS_READ_ONLY,
    VFS_NO_SPACE,
    VFS_FILE_LIMIT,
    VFS_EXISTS,
    VFS_SHORT_BUFFER,
    VFS_INVALID,
    VFS_NOT_EMPTY,
    VFS_TOO_MANY_LINKS,
};

enum vfs_origin {
    VFS_FROM_START,
    VFS_FROM_CURRENT,
    VFS_FROM_END,
};

/** Open flags shared with the native file ABI. */
enum vfs_open_flags {
    VFS_READ = 0,
    VFS_WRITE = 0001,
    VFS_RDWR = 0002,
    VFS_ACCESS = 0003,
    VFS_CREATE = 0100,
    VFS_EXCLUSIVE = 0200,
    VFS_TRUNCATE = 01000,
    VFS_APPEND = 02000,
    VFS_DIRECTORY = 020000,
    VFS_REGULAR = 040000,
};

struct vfs_dirent {
    uint32_t offset;
    uint16_t inode;
    char name[VFS_NAME_MAX + 1u];
};

/** @brief Metadata returned by a filesystem for a path or an open inode. */
struct vfs_metadata {
    uint32_t size;     /**< Logical size in bytes. */
    uint32_t modified; /**< Modification time in seconds since the Unix epoch. */
    uint16_t inode;    /**< Inode number on the mounted volume. */
    uint16_t mode;     /**< File type and access bits. */
    uint16_t links;    /**< Number of names referring to the inode. */
    uint16_t uid;      /**< Owner ID. */
    uint16_t gid;      /**< Group ID. */
    uint16_t device;   /**< Device number stored in a special file. */
};

/**
 * @brief Checks references outside the table performing a directory removal.
 * @param[in] inode Directory inode on the mounted volume.
 * @return Nonzero while an outside reference is live.
 */
typedef int (*vfs_inode_busy)(uint16_t inode);

/**
 * Driver methods for files and directories. A read lends bytes until the next
 * driver call. A successful write returns the next file position.
 */
struct vfs_driver {
    enum vfs_status (*open)(void *volume, uint16_t cwd, const char *path, uint16_t flags,
                            uint16_t mode, uint16_t *number);
    enum vfs_status (*read)(void *volume, uint16_t number, uint32_t position,
                            const uint8_t **data, uint16_t *count);
    enum vfs_status (*size)(void *volume, uint16_t number, uint32_t *size);
    enum vfs_status (*write)(void *volume, uint16_t number, uint32_t *position,
                             uint16_t append, const uint8_t *data, uint16_t count);
    enum vfs_status (*next)(void *volume, uint16_t number, uint32_t *position,
                            struct vfs_dirent *entry);
    enum vfs_status (*getcwd)(void *volume, uint16_t cwd, char *path, uint16_t size);
    enum vfs_status (*mkdir)(void *volume, uint16_t cwd, const char *path, uint16_t mode);
    enum vfs_status (*rmdir)(void *volume, uint16_t cwd, const char *path,
                             int (*in_use)(const void *context, uint16_t inode),
                             const void *context);
    enum vfs_status (*path_info)(void *volume, uint16_t cwd, const char *path,
                                 struct vfs_metadata *metadata);
    enum vfs_status (*inode_info)(void *volume, uint16_t inode, struct vfs_metadata *metadata);
};

struct vfs_descriptor {
    uint32_t position;
    uint16_t number;
    uint16_t flags;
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

/** Open or create a regular file with the requested access and attributes. */
enum vfs_status vfs_open_mode(struct vfs_table *table, const char *path, uint16_t flags,
                              uint16_t mode, uint16_t *descriptor);

/** Open a path relative to cwd. Directory zero selects the volume root. */
enum vfs_status vfs_open_at(struct vfs_table *table, uint16_t cwd, const char *path,
                            uint16_t flags, uint16_t mode, uint16_t *descriptor);

/** Validate a new working directory before changing the caller's directory number. */
enum vfs_status vfs_chdir(struct vfs_table *table, uint16_t *cwd, const char *path);

/** Return a working directory's physical path relative to the volume root. */
enum vfs_status vfs_getcwd(struct vfs_table *table, uint16_t cwd, char *path, uint16_t size);

/**
 * @brief Creates a directory with entries for itself and its parent.
 * @param[in,out] table Mounted filesystem and its open descriptions.
 * @param[in] cwd Working inode for relative paths. Zero selects the root.
 * @param[in] path Path of the new directory.
 * @param[in] mode Access bits for the new directory.
 * @return VFS_OK on success, or a filesystem error.
 */
enum vfs_status vfs_mkdir(struct vfs_table *table, uint16_t cwd, const char *path, uint16_t mode);

/**
 * @brief Removes an empty directory with no live references.
 * @param[in,out] table Mounted filesystem and its open descriptions.
 * @param[in] cwd Working inode for relative paths. Zero selects the root.
 * @param[in] path Path of the directory to remove.
 * @param[in] busy Optional callback to check other tables and working directories.
 * @return VFS_OK on success, or a filesystem error.
 * @retval VFS_BUSY The directory is open or in use as a working directory.
 * @retval VFS_NOT_EMPTY The directory contains entries other than dot entries.
 */
enum vfs_status vfs_rmdir(struct vfs_table *table, uint16_t cwd, const char *path, vfs_inode_busy busy);

/**
 * @brief Checks the table for an open description of the inode.
 * @param[in] table Descriptor table for the volume.
 * @param[in] inode Inode number on that volume.
 * @return Nonzero while at least one description holds the inode.
 */
int vfs_is_open(const struct vfs_table *table, uint16_t inode);

/**
 * @brief Reads the metadata of the object named by a path.
 * @param[in,out] table Filesystem mount.
 * @param[in] cwd Working inode for relative paths. Zero selects the root.
 * @param[in] path Path to look up.
 * @param[out] metadata Result on success.
 * @return VFS_OK on success, or a lookup error.
 */
enum vfs_status vfs_stat(struct vfs_table *table, uint16_t cwd, const char *path,
                         struct vfs_metadata *metadata);

/**
 * @brief Reads current metadata for an open descriptor.
 * @param[in,out] table Filesystem mount and open descriptions.
 * @param[in] descriptor Open descriptor in the table.
 * @param[out] metadata Result on success.
 * @return VFS_OK on success, or a descriptor or filesystem error.
 */
enum vfs_status vfs_fstat(struct vfs_table *table, uint16_t descriptor,
                          struct vfs_metadata *metadata);

/** Return the next directory entry and advance the open description. */
enum vfs_status vfs_next(struct vfs_table *table, uint16_t descriptor, struct vfs_dirent *entry);

/** Check the descriptor's access mode before inspecting a caller's buffer. */
int vfs_can_read(struct vfs_table *table, uint16_t descriptor);
int vfs_can_write(struct vfs_table *table, uint16_t descriptor);

/**
 * Copy up to the requested number of bytes and advance the descriptor.
 * @param buffer Caller storage outside the mounted volume.
 * @param count Receives the bytes actually copied. A short read can end
 *        at EOF or at an error, which the next read at that position reports.
 * @return VFS_END if a nonempty request starts at EOF.
 */
enum vfs_status vfs_read(struct vfs_table *table, uint16_t descriptor, uint8_t *buffer,
                         uint16_t requested, uint16_t *count);

/** Write a chunk, advancing the shared position after a successful write. */
enum vfs_status vfs_write(struct vfs_table *table, uint16_t descriptor,
                          const uint8_t *buffer, uint16_t count);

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
