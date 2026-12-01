/**
 * @file fat.h
 * @brief Sector-backed FAT12 and FAT16 volume operations.
 */
#ifndef CUPID16_FAT_H
#define CUPID16_FAT_H

#include <stdint.h>

#define FAT_SECTOR_BYTES 512u
#define FAT_NAME_BYTES 13u

/** @brief Results of volume, directory and file operations. */
enum fat_status {
    FAT_OK,            ///< Operation completed.
    FAT_END,           ///< Iterator reached the end of a directory.
    FAT_IO,            ///< Sector read or output failed.
    FAT_CORRUPT,       ///< Volume metadata is inconsistent.
    FAT_UNSUPPORTED,   ///< Sector size, partition or FAT type is unsupported.
    FAT_BAD_PATH,      ///< Path needs an absolute, ASCII short name.
    FAT_NOT_FOUND,     ///< Component is absent.
    FAT_NOT_DIRECTORY, ///< A pathname component is a regular file.
    FAT_NOT_FILE,      ///< A regular file was required.
    FAT_EXISTS,        ///< Destination already has that short name.
    FAT_FULL,          ///< The data area or fixed root is full.
    FAT_NEEDS_CHECK,   ///< Metadata must be checked before another write.
};

/** @brief Read one absolute 512-byte device sector into the supplied buffer. */
typedef int (*fat_reader)(void *context, uint32_t sector, uint8_t *buffer);
/** @brief Write one absolute 512-byte device sector from the supplied buffer. */
typedef int (*fat_writer)(void *context, uint32_t sector, const uint8_t *buffer);

/** @brief FAT layout and two sector buffers for directory and chain traversal. */
struct fat_volume {
    fat_reader read;                     ///< Sector callback, returning zero on success.
    void *context;                       ///< Argument passed to the callback.
    uint32_t first;                      ///< Absolute sector of the volume boot record.
    uint32_t sectors;                    ///< Total sectors declared by the BPB.
    uint32_t table;                      ///< First sector of the first FAT.
    uint32_t root;                       ///< First sector of the fixed root directory.
    uint32_t data;                       ///< First sector of cluster 2.
    uint32_t cached_table;               ///< Sector currently in fat_bytes, or zero.
    uint16_t clusters;                   ///< Number of clusters in the data region.
    uint16_t root_entries;               ///< Number of 32-byte entries in the root.
    uint16_t table_sectors;              ///< Sector count in one FAT copy.
    uint8_t shift;                       ///< Base-two logarithm of sectors per cluster.
    uint8_t fat16;                       ///< Nonzero when each FAT link occupies 16 bits.
    uint8_t copies;                      ///< Number of FAT copies.
    uint8_t overlapping;                 ///< Selected partition overlaps another MBR entry.
    uint8_t bytes[FAT_SECTOR_BYTES];     ///< Boot, directory or payload sector.
    uint8_t fat_bytes[FAT_SECTOR_BYTES]; ///< Cached FAT sector.
};

/** @brief Decoded short-name directory entry. Cluster zero denotes the root. */
struct fat_entry {
    uint32_t size;             ///< File size in bytes.
    uint16_t cluster;          ///< First data cluster or zero for an empty file.
    uint8_t directory;         ///< Nonzero for a directory.
    char name[FAT_NAME_BYTES]; ///< Display name including any extension.
};

/** @brief Consume one entry. Return a FAT status to stop on an output error. */
typedef enum fat_status (*fat_visitor)(void *context, const struct fat_entry *entry);
/** @brief Consume one payload span. The buffer is valid during the callback. */
typedef enum fat_status (*fat_sink)(void *context, const uint8_t *bytes, uint16_t count);
/** @brief Supply exactly count source bytes or return the error that stopped the read. */
typedef enum fat_status (*fat_source)(void *context, uint8_t *bytes, uint16_t count);

/** @brief Packed DOS modification date and time for a new file. */
struct fat_stamp {
    uint16_t date; ///< Year since 1980, month and day.
    uint16_t time; ///< Hour, minute and two-second units.
};

/**
 * @brief Open a raw volume or a primary FAT partition.
 *
 * @param[out] volume Mount context, valid after FAT_OK.
 * @param[in] read Function that reads one 512-byte sector.
 * @param[in] context User argument passed to read.
 * @param[in] sectors Total device capacity in sectors.
 * @param[in] partition MBR slot 1 through 4, or zero for a raw volume.
 * @return FAT_OK or the error that prevented the mount.
 */
enum fat_status fat_mount(struct fat_volume *volume, fat_reader read, void *context,
                          uint32_t sectors, uint8_t partition);

/**
 * @brief Find an entry by its absolute, case-insensitive short-name path.
 *
 * @param[in,out] volume Mounted volume.
 * @param[in] path Slash-separated path starting at the volume root.
 * @param[out] entry Matched entry on success.
 * @return FAT_OK or a path, media or chain error.
 */
enum fat_status fat_lookup(struct fat_volume *volume, const char *path, struct fat_entry *entry);

/**
 * @brief Visit live short-name entries in directory order.
 *
 * @param[in,out] volume Mounted volume.
 * @param[in] directory Entry resolved by fat_lookup.
 * @param[in] visit Callback receiving each entry.
 * @param[in] context Argument passed to visit.
 * @return FAT_OK after the last entry, or a chain, I/O or callback error.
 */
enum fat_status fat_list(struct fat_volume *volume, const struct fat_entry *directory,
                         fat_visitor visit, void *context);

/**
 * @brief Check the entire cluster chain, then stream a file's exact length.
 *
 * @param[in,out] volume Mounted volume.
 * @param[in] file Entry resolved by fat_lookup.
 * @param[in] sink Callback receiving each span of the file.
 * @param[in] context Argument passed to sink.
 * @return FAT_OK at EOF or a chain, I/O or callback error.
 */
enum fat_status fat_copy(struct fat_volume *volume, const struct fat_entry *file, fat_sink sink,
                         void *context);

/**
 * @brief Write a new short-name file while holding exclusive access to the device.
 *
 * The application uses one allocation workspace for its export.
 *
 * @param[in,out] volume Mounted volume.
 * @param[in] write Synchronous absolute-sector writer using the mount context.
 * @param[in,out] path Mutable absolute destination path, restored before return.
 * @param[in] size Exact number of bytes supplied by source.
 * @param[in] stamp Packed DOS modification time and date.
 * @param[in] source Supplies successive spans of the file.
 * @param[in] context Argument passed to source.
 * @return FAT_OK or an error. FAT_NEEDS_CHECK means the volume requires inspection.
 */
enum fat_status fat_create(struct fat_volume *volume, fat_writer write, char *path, uint32_t size,
                           struct fat_stamp stamp, fat_source source, void *context);

#endif
