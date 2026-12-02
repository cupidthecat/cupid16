/**
 * @file minix.h
 * @brief Defines the sector interface and cached state of a mounted MINIX V1
 * volume.
 */

#ifndef CUPID16_MINIX_H
#define CUPID16_MINIX_H

#include <stdint.h>
#include "vfs.h"

/**
 * @brief Number of bytes available for a name in a disk directory entry.
 */
#define MINIX_NAME_MAX VFS_NAME_MAX
/**
 * @brief Bytes in a supported MINIX V1 block and zone.
 */
#define MINIX_BLOCK_SIZE 1024u

/**
 * @brief Outcome of a MINIX volume or inode operation.
 */
enum minix_status {
    MINIX_OK,             ///< Operation completed.
    MINIX_END,            ///< End of file or directory.
    MINIX_IO,             ///< Sector transfer failed.
    MINIX_FORMAT,         ///< Unsupported superblock format.
    MINIX_CORRUPT,        ///< Invalid on-disk structure or reference.
    MINIX_PATH,           ///< Invalid path component or length.
    MINIX_MISSING,        ///< No matching directory entry.
    MINIX_NOT_DIRECTORY,  ///< A directory was required.
    MINIX_NOT_FILE,       ///< A regular file was required.
    MINIX_READ_ONLY,      ///< Mount lacks a sector writer.
    MINIX_UNCLEAN,        ///< Volume state prevents writes.
    MINIX_NO_SPACE,       ///< No free inode or data zone.
    MINIX_LIMIT,          ///< Operation exceeds a file or directory limit.
    MINIX_EXISTS,         ///< Name already exists.
    MINIX_INVALID,        ///< Invalid directory operation.
    MINIX_BUSY,           ///< Directory is still in use.
    MINIX_NOT_EMPTY,      ///< Directory contains children.
    MINIX_TOO_MANY_LINKS, ///< Inode link limit reached.
    MINIX_PERMISSION,     ///< Operation is disallowed for this object.
    MINIX_LINK_LOOP,      ///< Too many symbolic links during path resolution.
};

/**
 * @brief Read one 512-byte logical sector.
 *
 * @param[in] device Context supplied when mounting the volume.
 * @param[in] sector Zero-based device sector number.
 * @param[out] destination Buffer with room for 512 bytes.
 * @return Nonzero on a complete transfer, zero on failure.
 */
typedef uint16_t (*minix_sector_reader)(void *device, uint16_t sector, void *destination);
/**
 * @brief Write one 512-byte logical sector.
 *
 * @param[in] device Context supplied when mounting the volume.
 * @param[in] sector Zero-based device sector number.
 * @param[in] source Buffer containing 512 bytes.
 * @return Nonzero on a complete transfer, zero on failure.
 */
typedef uint16_t (*minix_sector_writer)(void *device, uint16_t sector, const void *source);

/**
 * @brief Host representation of a decoded MINIX V1 disk inode.
 */
struct minix_inode {
    uint16_t number;   ///< One-based inode number.
    uint16_t mode;     ///< File type and access bits.
    uint32_t size;     ///< Logical length in bytes.
    uint16_t zones[9]; ///< Seven direct zones, one indirect and one double-indirect root.
    uint8_t links;     ///< Directory link count.
    uint8_t gid;       ///< Owning group ID.
    uint16_t uid;      ///< Owning user ID.
    uint32_t modified; ///< Modification time in seconds since the Unix epoch.
};

/**
 * @brief Maximum distinct inodes held across the mount.
 *
 * Allow one entry for each slot in the four process tables, monitor table
 * and temporary executable loader table.
 */
#define MINIX_OPEN_LIMIT 48u

/**
 * @brief Open descriptions that share an inode on this volume.
 */
struct minix_reference {
    uint16_t number;  ///< Allocated inode number, or zero for a free entry.
    uint16_t count;   ///< Count of independently opened descriptions.
    uint8_t unlinked; ///< Nonzero after removal of the last directory entry.
};

/**
 * @brief Mounted volume geometry with separate data and bitmap caches.
 */
struct minix_volume {
    void *device;                     ///< Context for sector transfers.
    minix_sector_reader read_sector;  ///< Reads one 512-byte sector.
    minix_sector_writer write_sector; ///< Optional writer for one 512-byte sector.
    int16_t (*clock)(int32_t *seconds); ///< Optional UTC clock, returning zero on success.
    int32_t update_time;                ///< Clock sample for this update, or -1 if unavailable.
    uint16_t device_blocks;           ///< Device capacity in 1 KiB blocks.
    uint16_t cached;                  ///< Block in buffer, or UINT16_MAX if invalid.
    uint16_t cached_bitmap_sector;    ///< Sector in bitmap, or UINT16_MAX if invalid.
    uint16_t inode_count;             ///< Number of disk inodes.
    uint16_t zone_count;              ///< Upper bound on zone numbers.
    uint16_t zone_map;                ///< First zone bitmap block.
    uint16_t inode_table;             ///< First inode table block.
    uint16_t first_data;              ///< Lowest allocatable data zone.
    uint16_t state;                   ///< Cached superblock state bits.
    uint8_t updating;                 ///< Update started and not fully committed.
    uint8_t orphans;                  ///< Inodes awaiting deletion on last close.
    struct minix_reference references[MINIX_OPEN_LIMIT]; ///< Open inode lifetimes.
    uint32_t max_size;                ///< Maximum file size in bytes.
    struct minix_inode open_inode; ///< Streaming inode cache, cleared by setting its number to zero.
    uint8_t buffer[MINIX_BLOCK_SIZE];      ///< Cached data or metadata block.
    uint8_t bitmap[MINIX_BLOCK_SIZE / 2u]; ///< Separate sector for allocation checks.
};

/**
 * @brief VFS callbacks for a mounted MINIX V1 volume.
 */
extern const struct vfs_driver minix_vfs_driver;

/**
 * @brief Translate a MINIX driver status to the corresponding VFS status.
 * @param[in] status Outcome reported by the MINIX driver.
 * @return VFS result suitable for callers outside the driver.
 */
enum vfs_status vfs_status_from_minix(enum minix_status status);

/**
 * @brief Validate and open a MINIX V1 volume with 30-byte names and 1 KiB
 * zones.
 *
 * Close and detach any VFS tables using this storage before reinitializing it.
 *
 * @param[out] volume Caller-owned volume state and sector cache.
 * @param[in] sectors Device capacity in 512-byte sectors.
 * @param[in] device Context supplied to each transfer callback.
 * @param[in] read_sector Callback for one sector. Nonzero signals success.
 * @param[in] write_sector Optional single-sector write callback. Null selects
 *     read-only access.
 * @return MINIX_OK on success or a mount error. Use the volume only after
 *     success.
 */
enum minix_status minix_mount(struct minix_volume *volume, uint16_t sectors, void *device,
                              minix_sector_reader read_sector, minix_sector_writer write_sector);

/**
 * @brief Resolve an absolute path starting at the volume root.
 *
 * @param[in,out] volume Mounted volume and its cache.
 * @param[in] path NUL-terminated path. A trailing slash requires a directory.
 * @param[out] inode Resolved inode on success.
 * @return MINIX_OK on success or a lookup error.
 */
enum minix_status minix_lookup(struct minix_volume *volume, const char *path,
                               struct minix_inode *inode);

/**
 * @brief Read the next occupied directory entry.
 *
 * @param[in,out] volume Mounted volume and its cache.
 * @param[in] directory Directory inode on that volume.
 * @param[in,out] position Entry cursor. Start at zero and reuse the updated
 *     value.
 * @param[out] entry Copied entry on success.
 * @return MINIX_OK with an entry, MINIX_END at the end, or a filesystem error.
 */
enum minix_status minix_next(struct minix_volume *volume,
                             const struct minix_inode *directory, uint32_t *position,
                             struct vfs_dirent *entry);

/**
 * @brief Borrow a portion of a regular file up to EOF or the next block
 * boundary.
 *
 * @param[in,out] volume Mounted volume providing the read buffer.
 * @param[in] inode Regular file on that volume.
 * @param[in] position Starting byte offset.
 * @param[out] data Borrowed bytes valid until the next operation on the
 *     volume.
 * @param[out] count Number of bytes available at data.
 * @return MINIX_OK on success, MINIX_END at or beyond EOF, or a filesystem
 *     error.
 */
enum minix_status minix_read(struct minix_volume *volume, const struct minix_inode *inode,
                             uint32_t position, const uint8_t **data, uint16_t *count);

/**
 * @brief Append at most one block, creating the file if necessary.
 *
 * @param[in,out] volume Writable volume under serialized access.
 * @param[in] directory Parent inode. Look it up again after appending.
 * @param[in] name Single filename component.
 * @param[in] data Source bytes outside the volume buffer.
 * @param[in] count Byte count up to MINIX_BLOCK_SIZE. Zero creates an empty
 *     file when absent.
 * @return MINIX_OK on success or a filesystem error. After an I/O failure,
 *     remount and check the volume before another write.
 */
enum minix_status minix_append(struct minix_volume *volume, const struct minix_inode *directory,
                                const char *name, const uint8_t *data, uint16_t count);

#endif
