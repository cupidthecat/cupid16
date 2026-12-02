/**
 * @file vfs.h
 * @brief Defines filesystem driver callbacks, open descriptions and directory
 * records.
 */

#ifndef CUPID16_VFS_H
#define CUPID16_VFS_H

#include <stdint.h>

/**
 * @brief Number of open descriptions available in each VFS table.
 */
#define VFS_DESCRIPTOR_COUNT 8u
/**
 * @brief Maximum component bytes in a VFS directory record.
 */
#define VFS_NAME_MAX 30u
/** @brief Maximum native pathname length in bytes, excluding the terminator. */
#define VFS_PATH_MAX 511u

/** @brief Filesystem-specific inode identity shared by lookups and descriptors. */
typedef uint32_t vfs_ino_t;

/**
 * @brief Filesystem-independent status returned by a driver or file table.
 */
enum vfs_status {
    VFS_OK,             ///< Operation completed.
    VFS_END,            ///< End of file or directory.
    VFS_UNMOUNTED,      ///< No volume attached.
    VFS_BUSY,           ///< Volume or directory has live references.
    VFS_BAD_DESCRIPTOR, ///< Descriptor is invalid or closed.
    VFS_TABLE_FULL,     ///< No descriptor slot is available.
    VFS_BAD_PATH,       ///< Invalid pathname or component length.
    VFS_NOT_FOUND,      ///< Name could not be resolved.
    VFS_NOT_DIRECTORY,  ///< A directory was required.
    VFS_NOT_FILE,       ///< A regular file was required.
    VFS_CORRUPT,        ///< Invalid filesystem metadata.
    VFS_IO,             ///< Device transfer failed.
    VFS_BAD_SEEK,       ///< Invalid seek origin or resulting position.
    VFS_READ_ONLY,      ///< Volume does not allow writes.
    VFS_NO_SPACE,       ///< Storage allocation failed.
    VFS_FILE_LIMIT,     ///< File or directory size limit reached.
    VFS_EXISTS,         ///< Requested new name already exists.
    VFS_SHORT_BUFFER,   ///< Result buffer is too small.
    VFS_INVALID,        ///< Invalid operation or argument.
    VFS_NOT_EMPTY,      ///< Directory still contains entries.
    VFS_TOO_MANY_LINKS, ///< Inode link limit reached.
    VFS_PERMISSION,     ///< Operation is disallowed for this object.
    VFS_LINK_LOOP,      ///< Too many symbolic links during path resolution.
};

/**
 * @brief Reference position for a signed seek displacement.
 */
enum vfs_origin {
    VFS_FROM_START,   ///< Beginning of the file.
    VFS_FROM_CURRENT, ///< Current open-file position.
    VFS_FROM_END,     ///< Current size of the file.
};

/**
 * @brief Open flags shared with the native file ABI.
 */
enum vfs_open_flags {
    VFS_READ = 0,           ///< Read-only access.
    VFS_WRITE = 0001,       ///< Write-only access.
    VFS_RDWR = 0002,        ///< Read and write access.
    VFS_ACCESS = 0003,      ///< Mask for the access mode.
    VFS_CREATE = 0100,      ///< Create a missing file.
    VFS_EXCLUSIVE = 0200,   ///< Require creation of a new name.
    VFS_TRUNCATE = 01000,   ///< Truncate the regular file on open.
    VFS_APPEND = 02000,     ///< Start each write at the current EOF.
    VFS_DIRECTORY = 020000, ///< Require a directory.
    VFS_REGULAR = 040000,   ///< Require a regular file.
};

/**
 * @brief One directory record returned by the mounted driver.
 */
struct vfs_dirent {
    uint32_t offset;              ///< Byte offset of the directory entry.
    vfs_ino_t inode;              ///< Inode number named by the entry.
    char name[VFS_NAME_MAX + 1u]; ///< Inline name for MINIX and other short-name drivers.
    const char *full_name;        ///< Optional long name borrowed until the next driver call.
    const char *alias;            ///< Optional short alias when the name does not fit.
    const char *legacy_name;      ///< Optional OEM alias for older directory records.
};

/**
 * @brief Metadata returned by a filesystem for a path or an open inode.
 */
struct vfs_metadata {
    uint32_t size;     ///< Logical size in bytes.
    uint32_t modified; ///< Modification time in seconds since the Unix epoch.
    vfs_ino_t inode;   ///< Inode number on the mounted volume.
    uint16_t mode;     ///< File type and access bits.
    uint16_t links;    ///< Number of names referring to the inode.
    uint16_t uid;      ///< Owner ID.
    uint16_t gid;      ///< Group ID.
    uint16_t device;   ///< Device number stored in a special file.
};

struct vfs_table;

/**
 * @brief Checks references outside the table performing a directory removal.
 *
 * @param[in] mount Volume owning the directory.
 * @param[in] inode Directory inode on the mounted volume.
 * @return Nonzero while an outside reference is live.
 */
typedef int (*vfs_inode_busy)(const struct vfs_table *mount, vfs_ino_t inode);

/**
 * @brief Filesystem operations used by open descriptions and path lookups.
 *
 * Read buffers are borrowed until the next driver call.
 */
struct vfs_driver {
    /**
     * @brief Resolve or create an inode and apply the open flags.
     *
     * @param[in,out] volume Driver-specific mount context.
     * @param[in] cwd Working directory inode, or zero for the root.
     * @param[in] path Null-terminated pathname.
     * @param[in] flags Access mode and open flags.
     * @param[in] mode Permission bits for a new inode.
     * @param[out] number Resolved inode number.
     * @return VFS_OK or an open error.
     */
    enum vfs_status (*open)(void *volume, vfs_ino_t cwd, const char *path, uint16_t flags,
                            uint16_t mode, vfs_ino_t *number);
    /**
     * @brief Lend a contiguous span starting at a file offset.
     *
     * @param[in,out] volume Driver-specific mount context.
     * @param[in] number Inode number returned by open.
     * @param[in] position Starting byte offset.
     * @param[out] data Borrowed bytes valid until the next driver call.
     * @param[out] count Number of bytes available at data.
     * @return VFS_OK, VFS_END at EOF, or a read error.
     */
    enum vfs_status (*read)(void *volume, vfs_ino_t number, uint32_t position, const uint8_t **data,
                            uint16_t *count);
    /**
     * @brief Read the current logical length of an inode.
     *
     * @param[in,out] volume Driver-specific mount context.
     * @param[in] number Inode number returned by open.
     * @param[out] size Logical length in bytes.
     * @return VFS_OK or a lookup error.
     */
    enum vfs_status (*size)(void *volume, vfs_ino_t number, uint32_t *size);
    /**
     * @brief Write the supplied bytes and update the open file position.
     *
     * @param[in,out] volume Driver-specific mount context.
     * @param[in] number Inode number returned by open.
     * @param[in,out] position Byte offset, advanced on success.
     * @param[in] append Nonzero to select the current EOF as the starting offset.
     * @param[in] data Source buffer containing count bytes.
     * @param[in] count Number of bytes to write.
     * @return VFS_OK or a write error.
     */
    enum vfs_status (*write)(void *volume, vfs_ino_t number, uint32_t *position, uint16_t append,
                             const uint8_t *data, uint16_t count);
    /**
     * @brief Read the next live directory entry.
     *
     * @param[in,out] volume Driver-specific mount context.
     * @param[in] number Inode number returned by open.
     * @param[in,out] position Byte offset, advanced on success.
     * @param[out] entry Directory record on success.
     * @return VFS_OK, VFS_END after the last entry, or a read error.
     */
    enum vfs_status (*next)(void *volume, vfs_ino_t number, uint32_t *position,
                            struct vfs_dirent *entry);
    /**
     * @brief Resolve a directory inode to an absolute path.
     *
     * @param[in,out] volume Driver-specific mount context.
     * @param[in] cwd Working directory inode, or zero for the root.
     * @param[out] path Destination for the null-terminated absolute path.
     * @param[in] size Capacity of path in bytes.
     * @return VFS_OK, VFS_SHORT_BUFFER, or a lookup error.
     */
    enum vfs_status (*getcwd)(void *volume, vfs_ino_t cwd, char *path, uint16_t size);
    /**
     * @brief Create a directory relative to the supplied working directory.
     *
     * @param[in,out] volume Driver-specific mount context.
     * @param[in] cwd Working directory inode, or zero for the root.
     * @param[in] path Null-terminated pathname.
     * @param[in] mode Permission bits for a new inode.
     * @return VFS_OK or a creation error.
     */
    enum vfs_status (*mkdir)(void *volume, vfs_ino_t cwd, const char *path, uint16_t mode);
    /**
     * @brief Remove an empty directory after checking for outstanding references.
     *
     * @param[in,out] volume Driver-specific mount context.
     * @param[in] cwd Working directory inode, or zero for the root.
     * @param[in] path Null-terminated pathname.
     * @param[in] in_use Callback for checking references to a candidate inode.
     * @param[in] context Opaque argument forwarded to in_use.
     * @return VFS_OK or a removal error.
     */
    enum vfs_status (*rmdir)(void *volume, vfs_ino_t cwd, const char *path,
                             int (*in_use)(const void *context, vfs_ino_t inode),
                             const void *context);
    /**
     * @brief Look up attributes for the object named by a path.
     *
     * @param[in,out] volume Driver-specific mount context.
     * @param[in] cwd Working directory inode, or zero for the root.
     * @param[in] path NUL-terminated pathname.
     * @param[out] metadata Destination for the inode attributes.
     * @param[in] follow Nonzero to follow the final symbolic link.
     * @return VFS_OK or a lookup error.
     */
    enum vfs_status (*path_info)(void *volume, vfs_ino_t cwd, const char *path,
                                 struct vfs_metadata *metadata, int follow);
    /**
     * @brief Read attributes for an already open inode.
     *
     * @param[in,out] volume Driver-specific mount context.
     * @param[in] inode Inode number to inspect.
     * @param[out] metadata Destination for the inode attributes.
     * @return VFS_OK or an inode error.
     */
    enum vfs_status (*inode_info)(void *volume, vfs_ino_t inode, struct vfs_metadata *metadata);

    /**
     * @brief Remove one file name and retain any outstanding open descriptions.
     *
     * @param[in,out] volume Driver-specific mount context.
     * @param[in] cwd Working directory inode, or zero for the root.
     * @param[in] path Null-terminated file pathname.
     * @return VFS_OK or a removal error.
     */
    enum vfs_status (*unlink)(void *volume, vfs_ino_t cwd, const char *path);

    /**
     * @brief Release one independently opened description.
     *
     * @param[in,out] volume Driver-specific mount context.
     * @param[in] inode Inode held by the closing description.
     * @return VFS_OK or a reclamation error. The description is closed either way.
     */
    enum vfs_status (*close)(void *volume, vfs_ino_t inode);

    /**
     * @brief Give an existing inode another name on this volume.
     *
     * @param[in,out] volume Driver-specific mount context.
     * @param[in] source_dir Directory for relative source paths, or zero for the root.
     * @param[in] source NUL-terminated existing pathname.
     * @param[in] destination_dir Directory for relative destination paths.
     * @param[in] destination NUL-terminated new pathname.
     * @return VFS_OK or an error resolving or creating the link.
     */
    enum vfs_status (*link)(void *volume, vfs_ino_t source_dir, const char *source,
                            vfs_ino_t destination_dir, const char *destination);

    /**
     * @brief Create a symbolic link containing the supplied target text.
     *
     * @param[in,out] volume Driver-specific mount context.
     * @param[in] cwd Working directory inode, or zero for the root.
     * @param[in] target NUL-terminated target text.
     * @param[in] path NUL-terminated pathname for the new link.
     * @return VFS_OK or a lookup or creation error.
     */
    enum vfs_status (*symlink)(void *volume, vfs_ino_t cwd, const char *target, const char *path);

    /**
     * @brief Borrow a symbolic link's stored target.
     *
     * @param[in,out] volume Driver-specific mount context.
     * @param[in] cwd Working directory inode, or zero for the root.
     * @param[in] path NUL-terminated pathname ending in the link to read.
     * @param[out] target Borrowed target bytes valid until the next driver call.
     * @param[out] length Target length in bytes, excluding its terminator.
     * @return VFS_OK or a lookup or read error.
     */
    enum vfs_status (*readlink)(void *volume, vfs_ino_t cwd, const char *path,
                                const uint8_t **target, uint16_t *length);

    /**
     * @brief Move an entry within the mounted volume.
     *
     * @param[in,out] volume Driver-specific mount context.
     * @param[in] source_dir Directory for relative source paths, or zero for the root.
     * @param[in] source NUL-terminated old pathname.
     * @param[in] destination_dir Directory for relative destination paths.
     * @param[in] destination NUL-terminated new pathname.
     * @param[in] replace Nonzero to allow replacing a compatible destination.
     * @param[in] in_use Callback for directory references.
     * @param[in] context Opaque argument forwarded to the callback.
     * @return VFS_OK or a move error.
     */
    enum vfs_status (*rename)(void *volume, vfs_ino_t source_dir, const char *source,
                              vfs_ino_t destination_dir, const char *destination, int replace,
                              int (*in_use)(const void *context, vfs_ino_t inode),
                              const void *context);
    /**
     * @brief Set the modification time of a named inode.
     *
     * @param[in,out] volume Mounted driver context.
     * @param[in] cwd Starting directory for relative names.
     * @param[in] path NUL-terminated pathname, following symbolic links.
     * @param[in] seconds UTC seconds since 1970.
     * @return VFS_OK or a lookup or write error.
     */
    enum vfs_status (*mtime)(void *volume, vfs_ino_t cwd, const char *path, uint32_t seconds);
};

/**
 * @brief Open file description owned by a VFS table slot.
 */
struct vfs_descriptor {
    const struct vfs_table *mount; ///< Volume owning the open inode.
    uint32_t position; ///< Next byte to read or write.
    vfs_ino_t number;  ///< Inode number on the mounted volume.
    uint16_t flags;    ///< Access and append flags.
    uint16_t used;     ///< Nonzero while the slot is open.
};

/**
 * @brief Mounted filesystem and the open descriptions that refer to it.
 */
struct vfs_table {
    const struct vfs_driver *driver;                   ///< Borrowed driver, or null when unmounted.
    void *volume;                                      ///< Driver-specific mount context.
    struct vfs_descriptor files[VFS_DESCRIPTOR_COUNT]; ///< Fixed set of open descriptions.
};

/**
 * @brief Attach a prepared volume and its driver to a descriptor table.
 *
 * @param[in,out] table Zero-initialized or previously unmounted table.
 * @param[in] driver Borrowed driver valid until unmount.
 * @param[in] volume Borrowed driver state valid until unmount.
 * @return VFS_OK on success or VFS_BUSY if already mounted.
 */
enum vfs_status vfs_mount(struct vfs_table *table, const struct vfs_driver *driver, void *volume);

/**
 * @brief Detach a volume after the caller releases its open references.
 *
 * @param[in,out] table Table to detach.
 * @retval VFS_OK The volume was detached.
 * @retval VFS_UNMOUNTED The table had no attached volume.
 * @retval VFS_BUSY The table still has open descriptors.
 */
enum vfs_status vfs_unmount(struct vfs_table *table);

/**
 * @brief Open a regular file read-only from the volume root.
 *
 * @param[in,out] table Mounted table to receive the open description.
 * @param[in] path NUL-terminated path.
 * @param[out] descriptor Allocated descriptor, initially positioned at zero.
 * @return VFS_OK or an open error.
 */
enum vfs_status vfs_open(struct vfs_table *table, const char *path, uint16_t *descriptor);

/**
 * @brief Open a path from the volume root with explicit flags.
 *
 * @param[in,out] table Mounted descriptor table.
 * @param[in] path NUL-terminated path.
 * @param[in] flags Access mode and open flags.
 * @param[in] mode Creation mode when creating a file.
 * @param[out] descriptor Allocated descriptor on success.
 * @return VFS_OK or an open error.
 */
enum vfs_status vfs_open_mode(struct vfs_table *table, const char *path, uint16_t flags,
                              uint16_t mode, uint16_t *descriptor);

/**
 * @brief Open a path relative to a working directory.
 *
 * @param[in,out] table Mounted descriptor table.
 * @param[in] cwd Base directory inode for relative paths. Zero selects root.
 * @param[in] path NUL-terminated path.
 * @param[in] flags Access mode and open flags.
 * @param[in] mode Creation mode when creating a file.
 * @param[out] descriptor Allocated descriptor on success.
 * @return VFS_OK or an open error.
 */
enum vfs_status vfs_open_at(struct vfs_table *table, vfs_ino_t cwd, const char *path,
                            uint16_t flags, uint16_t mode, uint16_t *descriptor);

/**
 * @brief Open a file on the supplied mount using a free description in storage.
 * @param[in,out] storage Table that owns the description slot.
 * @param[in] mount Attached volume kept alive until the description closes.
 * @param[in] cwd Starting inode for relative paths.
 * @param[in] path Pathname on that volume.
 * @param[in] flags Access mode and open flags.
 * @param[in] mode Permissions for a newly created file.
 * @param[out] descriptor Slot index in storage on success.
 * @return VFS_OK or the open error.
 */
enum vfs_status vfs_open_on(struct vfs_table *storage, const struct vfs_table *mount, vfs_ino_t cwd,
                            const char *path, uint16_t flags, uint16_t mode, uint16_t *descriptor);

/**
 * @brief Read the mounted volume associated with an open description.
 * @param[in] table Table owning the description.
 * @param[in] descriptor Slot index.
 * @return Borrowed volume, or null if the description is closed.
 */
const struct vfs_table *vfs_descriptor_mount(struct vfs_table *table, uint16_t descriptor);

/**
 * @brief Resolve a directory and update the caller's working inode.
 *
 * @param[in,out] table Mounted filesystem.
 * @param[in,out] cwd Current working inode for resolving relative paths.
 * @param[in] path Directory path.
 * @return VFS_OK or a lookup error, leaving cwd unchanged on failure.
 */
enum vfs_status vfs_chdir(struct vfs_table *table, vfs_ino_t *cwd, const char *path);

/**
 * @brief Get the lookup anchor from an open directory stream.
 * @param[in] table Table holding the descriptor.
 * @param[in] descriptor Open slot requested with VFS_DIRECTORY.
 * @param[out] cwd Inode to use for lookup on the same volume.
 * @return VFS_OK, VFS_BAD_DESCRIPTOR or VFS_NOT_DIRECTORY.
 */
enum vfs_status vfs_directory_anchor(struct vfs_table *table, uint16_t descriptor, vfs_ino_t *cwd);

/**
 * @brief Reconstruct the absolute path to a directory.
 *
 * @param[in,out] table Mounted filesystem.
 * @param[in] cwd Directory inode to resolve.
 * @param[out] path Writable path buffer.
 * @param[in] size Capacity including the terminating NUL.
 * @return VFS_OK or a filesystem or capacity error.
 */
enum vfs_status vfs_getcwd(struct vfs_table *table, vfs_ino_t cwd, char *path, uint16_t size);

/**
 * @brief Creates a directory with entries for itself and its parent.
 *
 * @param[in,out] table Mounted filesystem and its open descriptions.
 * @param[in] cwd Working inode for relative paths. Zero selects the root.
 * @param[in] path Path of the new directory.
 * @param[in] mode Access bits for the new directory.
 * @return VFS_OK on success, or a filesystem error.
 */
enum vfs_status vfs_mkdir(struct vfs_table *table, vfs_ino_t cwd, const char *path, uint16_t mode);

/**
 * @brief Remove an empty directory after checking live inode references.
 *
 * @param[in,out] table Mounted filesystem and open descriptions.
 * @param[in] cwd Working inode for relative paths. Zero selects root.
 * @param[in] path Directory to remove.
 * @param[in] busy Optional callback checking other descriptors and working
 *     directories.
 * @return VFS_OK on success, VFS_BUSY when in use, VFS_NOT_EMPTY when
 *     populated, or another filesystem error.
 */
enum vfs_status vfs_rmdir(struct vfs_table *table, vfs_ino_t cwd, const char *path,
                          vfs_inode_busy busy);

/**
 * @brief Move a name within the mounted volume, replacing a compatible entry.
 *
 * @param[in,out] table Mounted filesystem and its local open descriptions.
 * @param[in] cwd Working directory inode, or zero for the root.
 * @param[in] source NUL-terminated old pathname.
 * @param[in] destination NUL-terminated new pathname.
 * @param[in] busy Optional check for references to a directory outside table.
 * @return VFS_OK, VFS_UNMOUNTED, or a filesystem error.
 */
enum vfs_status vfs_rename(struct vfs_table *table, vfs_ino_t cwd, const char *source,
                           const char *destination, vfs_inode_busy busy);

/**
 * @brief Move a name only if the destination is unused.
 *
 * @param[in,out] table Mounted filesystem and its local open descriptions.
 * @param[in] cwd Working directory inode, or zero for the root.
 * @param[in] source NUL-terminated old pathname.
 * @param[in] destination NUL-terminated new pathname.
 * @return VFS_OK, VFS_EXISTS when a destination entry is present, or a filesystem error.
 */
enum vfs_status vfs_rename_noreplace(struct vfs_table *table, vfs_ino_t cwd, const char *source,
                                     const char *destination);

/**
 * @brief Move a name with separate directory anchors on one volume.
 * @param[in,out] table Attached filesystem.
 * @param[in] source_dir Starting directory for source.
 * @param[in] source Existing pathname.
 * @param[in] destination_dir Starting directory for destination.
 * @param[in] destination New pathname.
 * @param[in] replace Nonzero to allow replacing an occupied name.
 * @param[in] busy Optional external directory reference check.
 * @return VFS_OK or a lookup, reference or write error.
 */
enum vfs_status vfs_rename_at(struct vfs_table *table, vfs_ino_t source_dir, const char *source,
                              vfs_ino_t destination_dir, const char *destination, int replace,
                              vfs_inode_busy busy);

/**
 * @brief Set a file or directory's modification time.
 *
 * @param[in,out] table Descriptor table for the mount.
 * @param[in] cwd Starting directory for relative paths.
 * @param[in] path NUL-terminated pathname, following symbolic links.
 * @param[in] seconds UTC seconds since 1970.
 * @return VFS_OK, VFS_UNMOUNTED or the driver error.
 */
enum vfs_status vfs_set_mtime(struct vfs_table *table, vfs_ino_t cwd, const char *path,
                              uint32_t seconds);

/**
 * @brief Remove a file name relative to the supplied working directory.
 *
 * @param[in,out] table Mounted driver and volume.
 * @param[in] cwd Working directory inode, or zero for the root.
 * @param[in] path Null-terminated pathname.
 * @return VFS_OK or a removal error. Open descriptions remain usable.
 */
enum vfs_status vfs_unlink(struct vfs_table *table, vfs_ino_t cwd, const char *path);

/**
 * @brief Create a new name for an existing non-directory inode.
 *
 * @param[in,out] table Mounted filesystem.
 * @param[in] cwd Working directory inode, or zero for the root.
 * @param[in] source NUL-terminated pathname to resolve.
 * @param[in] destination NUL-terminated pathname to create.
 * @return VFS_OK, VFS_UNMOUNTED, or a filesystem error.
 */
enum vfs_status vfs_link(struct vfs_table *table, vfs_ino_t cwd, const char *source,
                         const char *destination);

/**
 * @brief Create a hard link with separate directory anchors on one volume.
 * @param[in,out] table Attached filesystem.
 * @param[in] source_dir Starting directory for source.
 * @param[in] source Existing pathname.
 * @param[in] destination_dir Starting directory for destination.
 * @param[in] destination New pathname.
 * @return VFS_OK or a lookup or write error.
 */
enum vfs_status vfs_link_at(struct vfs_table *table, vfs_ino_t source_dir, const char *source,
                            vfs_ino_t destination_dir, const char *destination);

/**
 * @brief Create a symbolic link at an unused pathname.
 *
 * @param[in,out] table Mounted filesystem.
 * @param[in] cwd Working directory inode, or zero for the root.
 * @param[in] target NUL-terminated text to store without resolving it.
 * @param[in] path NUL-terminated pathname for the new link.
 * @return VFS_OK, VFS_UNMOUNTED, or a filesystem error.
 */
enum vfs_status vfs_symlink(struct vfs_table *table, vfs_ino_t cwd, const char *target,
                            const char *path);

/**
 * @brief Borrow the stored text of a symbolic link.
 *
 * @param[in,out] table Mounted filesystem.
 * @param[in] cwd Working directory inode, or zero for the root.
 * @param[in] path NUL-terminated pathname ending in a symbolic link.
 * @param[out] target Borrowed bytes valid until the next driver call.
 * @param[out] length Number of target bytes, excluding its terminator.
 * @return VFS_OK, VFS_UNMOUNTED, or a filesystem error.
 */
enum vfs_status vfs_readlink(struct vfs_table *table, vfs_ino_t cwd, const char *path,
                             const uint8_t **target, uint16_t *length);

/**
 * @brief Checks the table for an open description of the inode.
 *
 * @param[in] table Descriptor table for the volume.
 * @param[in] inode Inode number on that volume.
 * @return Nonzero while at least one description holds the inode.
 */
int vfs_is_open(const struct vfs_table *table, vfs_ino_t inode);

/**
 * @brief Check references to a specified volume in a table of descriptions.
 * @param[in] storage Table that owns the description slots.
 * @param[in] mount Volume those descriptions must refer to.
 * @param[in] inode Inode number to check, or zero for any inode on the volume.
 * @return Nonzero while at least one matching description is open.
 */
int vfs_is_open_on(const struct vfs_table *storage, const struct vfs_table *mount, vfs_ino_t inode);

/**
 * @brief Read metadata after following the final symbolic link.
 *
 * @param[in,out] table Filesystem mount.
 * @param[in] cwd Working inode for relative paths. Zero selects the root.
 * @param[in] path Path to look up.
 * @param[out] metadata Result on success.
 * @return VFS_OK on success, or a lookup error.
 */
enum vfs_status vfs_stat(struct vfs_table *table, vfs_ino_t cwd, const char *path,
                         struct vfs_metadata *metadata);

/**
 * @brief Read metadata for the final link itself if the path ends in one.
 *
 * @param[in,out] table Filesystem mount.
 * @param[in] cwd Working inode for relative paths. Zero selects the root.
 * @param[in] path NUL-terminated path to look up.
 * @param[out] metadata Result on success.
 * @return VFS_OK on success, or a lookup error.
 */
enum vfs_status vfs_lstat(struct vfs_table *table, vfs_ino_t cwd, const char *path,
                          struct vfs_metadata *metadata);

/**
 * @brief Reads current metadata for an open descriptor.
 *
 * @param[in,out] table Filesystem mount and open descriptions.
 * @param[in] descriptor Open descriptor in the table.
 * @param[out] metadata Result on success.
 * @return VFS_OK on success, or a descriptor or filesystem error.
 */
enum vfs_status vfs_fstat(struct vfs_table *table, uint16_t descriptor,
                          struct vfs_metadata *metadata);

/**
 * @brief Copy the next occupied directory entry and advance its position.
 *
 * @param[in,out] table Mounted descriptor table.
 * @param[in] descriptor Open, readable directory descriptor.
 * @param[out] entry Copied entry on success.
 * @return VFS_OK with an entry, VFS_END at the end, or a descriptor or driver
 *     error.
 */
enum vfs_status vfs_next(struct vfs_table *table, uint16_t descriptor, struct vfs_dirent *entry);

/**
 * @brief Check whether an open descriptor permits reading.
 *
 * @param[in] table Mounted descriptor table.
 * @param[in] descriptor Descriptor number to test.
 * @return Nonzero when readable.
 */
int vfs_can_read(struct vfs_table *table, uint16_t descriptor);
/**
 * @brief Check whether an open descriptor permits writing.
 *
 * @param[in] table Mounted descriptor table.
 * @param[in] descriptor Descriptor number to test.
 * @return Nonzero when writable.
 */
int vfs_can_write(struct vfs_table *table, uint16_t descriptor);

/**
 * @brief Copy bytes from an open file and advance its shared position.
 *
 * @param[in,out] table Mounted descriptor table.
 * @param[in] descriptor Open readable descriptor.
 * @param[out] buffer Caller storage outside the volume buffer, with room for
 *     requested bytes.
 * @param[in] requested Maximum bytes to copy.
 * @param[out] count Bytes copied. After a partial read the next read retries
 *     at the new position.
 * @return VFS_OK for a successful or partial read, VFS_END if a nonempty
 *     request starts at EOF, or an error before any bytes were copied.
 */
enum vfs_status vfs_read(struct vfs_table *table, uint16_t descriptor, uint8_t *buffer,
                         uint16_t requested, uint16_t *count);

/**
 * @brief Write bytes at the shared file position or at EOF for append mode.
 *
 * @param[in,out] table Mounted descriptor table.
 * @param[in] descriptor Open writable descriptor.
 * @param[in] buffer Source range of at least count bytes.
 * @param[in] count Bytes to write.
 * @return VFS_OK on success or a descriptor or filesystem error.
 */
enum vfs_status vfs_write(struct vfs_table *table, uint16_t descriptor,
                          const uint8_t *buffer, uint16_t count);

/**
 * @brief Set an open description's position, allowing seeks past EOF.
 *
 * @param[in,out] table Mounted descriptor table.
 * @param[in] descriptor Open descriptor.
 * @param[in] offset Signed displacement in the descriptor's cursor units.
 * @param[in] origin Start, current position or end.
 * @param[out] position New position on success.
 * @return VFS_OK or an error with the previous position retained.
 */
enum vfs_status vfs_seek(struct vfs_table *table, uint16_t descriptor, int32_t offset,
                         enum vfs_origin origin, uint32_t *position);

/**
 * @brief Seek within the offset range supported by a caller's ABI.
 *
 * @param[in,out] table Mounted descriptor table.
 * @param[in] descriptor Open descriptor.
 * @param[in] offset Signed displacement in cursor units.
 * @param[in] origin Start, current position or end.
 * @param[in] limit Largest permitted result, inclusive.
 * @param[out] position New position on success.
 * @return VFS_OK or an error with the previous position retained.
 */
enum vfs_status vfs_seek_bounded(struct vfs_table *table, uint16_t descriptor, int32_t offset,
                                 enum vfs_origin origin, uint32_t limit, uint32_t *position);

/**
 * @brief Release a descriptor slot and its driver reference.
 *
 * A driver error leaves the descriptor closed.
 *
 * @param[in,out] table Mounted descriptor table.
 * @param[in] descriptor Descriptor to close.
 * @return VFS_OK, VFS_BAD_DESCRIPTOR, or an error from the driver's close.
 */
enum vfs_status vfs_close(struct vfs_table *table, uint16_t descriptor);

#endif
