#ifndef CUPID16_MINIX_H
#define CUPID16_MINIX_H

#include <stdint.h>
#include "vfs.h"

#define MINIX_NAME_MAX VFS_NAME_MAX
#define MINIX_BLOCK_SIZE 1024u

enum minix_status {
    MINIX_OK,
    MINIX_END,
    MINIX_IO,
    MINIX_FORMAT,
    MINIX_CORRUPT,
    MINIX_PATH,
    MINIX_MISSING,
    MINIX_NOT_DIRECTORY,
    MINIX_NOT_FILE,
    MINIX_READ_ONLY,
    MINIX_UNCLEAN,
    MINIX_NO_SPACE,
    MINIX_LIMIT,
    MINIX_EXISTS,
    MINIX_INVALID,
    MINIX_BUSY,
    MINIX_NOT_EMPTY,
    MINIX_TOO_MANY_LINKS,
};

typedef uint16_t (*minix_sector_reader)(uint16_t sector, void *destination);
typedef uint16_t (*minix_sector_writer)(uint16_t sector, const void *source);

struct minix_inode {
    uint16_t number;
    uint16_t mode;
    uint32_t size;
    uint16_t zones[9];
    uint8_t links; /**< Number of on-disk directory references. */
    uint8_t gid;   /**< Group ID stored in the V1 inode. */
    uint16_t uid;  /**< Owner ID stored in the V1 inode. */
    uint32_t modified; /**< Modification time stored in the V1 inode. */
};

struct minix_volume {
    minix_sector_reader read_sector;
    minix_sector_writer write_sector;
    uint16_t device_blocks;
    uint16_t cached;
    uint16_t cached_bitmap_sector;
    uint16_t inode_count;
    uint16_t zone_count;
    uint16_t zone_map;
    uint16_t inode_table;
    uint16_t first_data;
    uint16_t state;
    uint32_t max_size;
    struct minix_inode open_inode;
    uint8_t buffer[MINIX_BLOCK_SIZE];
    uint8_t bitmap[MINIX_BLOCK_SIZE / 2u];
};

extern const struct vfs_driver minix_vfs_driver;

/**
 * Open a MINIX V1 volume with 30-byte directory names and 1 KiB zones.
 * @param sectors Device capacity in 512-byte sectors.
 * @param read_sector Returns one on success or zero on failure.
 * @param write_sector Writes one sector and returns one on success. Use zero
 *        to open the volume for reading.
 * @return The mount status. Use the volume after a successful mount.
 */
enum minix_status minix_mount(struct minix_volume *volume, uint16_t sectors,
                              minix_sector_reader read_sector, minix_sector_writer write_sector);

/**
 * Resolve an absolute path from the root inode. A trailing slash requires
 * a directory.
 * @param inode Receives the inode on success.
 */
enum minix_status minix_lookup(struct minix_volume *volume, const char *path,
                               struct minix_inode *inode);

/**
 * Copy the next occupied directory entry.
 * @param position Start at zero and retain the updated position between calls.
 * @return MINIX_END when the directory is exhausted.
 */
enum minix_status minix_next(struct minix_volume *volume,
                             const struct minix_inode *directory, uint32_t *position,
                             struct vfs_dirent *entry);

/**
 * Read from a regular file up to the next block boundary or end of file.
 * @param data Receives bytes valid until the next operation on the volume.
 * @param count Receives the number of bytes available at the given position.
 * @return MINIX_END when the position is at or beyond the end of the file.
 */
enum minix_status minix_read(struct minix_volume *volume, const struct minix_inode *inode,
                             uint32_t position, const uint8_t **data, uint16_t *count);

/**
 * Append up to 1 KiB to a regular file, creating it if necessary. Serialize
 * access and look up the parent directory again after an append.
 * @param directory Parent directory from this volume.
 * @param name One filename component.
 * @param data Bytes to append. Keep them outside the volume buffer.
 * @param count Number of bytes. Zero creates an empty file if absent.
 * @return The append status. After an I/O failure, reopen the volume and
 *         check its state before attempting another write.
 */
enum minix_status minix_append(struct minix_volume *volume, const struct minix_inode *directory,
                                const char *name, const uint8_t *data, uint16_t count);

#endif
