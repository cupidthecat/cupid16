/**
 * @file fat_internal.h
 * @brief Sector, chain and directory operations shared by the FAT reader and writer.
 */
#ifndef CUPID16_FAT_INTERNAL_H
#define CUPID16_FAT_INTERNAL_H

#include "fat.h"

/** @brief Sector and byte offset of an entry in a directory. */
struct fat_location {
    uint32_t sector; ///< Relative sector, or zero when absent.
    uint16_t offset; ///< Byte offset within the sector.
};

/** @brief Location of a new short-name record and its following end marker. */
struct fat_slot {
    struct fat_location entry; ///< Reusable directory record.
    struct fat_location end;   ///< Next record if the old end marker will move.
    uint32_t tail;             ///< Existing last directory cluster if growth is needed.
};

/** @brief One pending VFAT sequence preceding a short directory entry. */
struct fat_long_name {
    uint16_t units[260]; ///< Up to 20 entries of 13 UTF-16 code units each.
    uint16_t count;      ///< Number of units supplied by the full sequence.
    uint8_t expected;    ///< Ordinal of the next entry in descending order.
    uint8_t checksum;    ///< Checksum of the associated short name.
};

/** @brief Read one relative sector after checking the volume bounds. */
enum fat_status fat_read_sector(struct fat_volume *volume, uint32_t sector, uint8_t *bytes);
/** @brief Return how many clusters are needed to hold the given byte count. */
uint32_t fat_clusters_for(const struct fat_volume *volume, uint32_t size);
/**
 * @brief Return the first relative sector of a valid data cluster.
 *
 * @param[in] volume Mounted geometry.
 * @param[in] cluster Valid cluster number in the data region.
 * @return Sector relative to the start of the volume.
 */
uint32_t fat_cluster_sector(const struct fat_volume *volume, uint32_t cluster);
/**
 * @brief Return the offset of a cluster's allocation entry.
 *
 * @param[in] volume Geometry with the FAT width determined.
 * @param[in] cluster Cluster or reserved index in the allocation table.
 * @return Byte offset relative to the start of one FAT copy.
 */
uint32_t fat_link_offset(const struct fat_volume *volume, uint32_t cluster);
/**
 * @brief Read an allocation value from the active FAT without interpreting markers.
 *
 * @param[in,out] volume Mounted geometry and FAT cache.
 * @param[in] cluster Cluster number in the advertised data region.
 * @param[out] value The significant 12, 16 or 28 bits of the link on success.
 * @return FAT_OK, FAT_CORRUPT for an out-of-range number, or a media error.
 */
enum fat_status fat_link_value(struct fat_volume *volume, uint32_t cluster, uint32_t *value);
/**
 * @brief Find a free record or a tail to extend and reject an existing short name.
 *
 * @param[in,out] volume Mounted geometry and sector buffers.
 * @param[in] directory Parent directory entry.
 * @param[in] name Eleven-byte uppercased and space-padded short name to check.
 * @param[out] slot Insertion location or existing tail cluster on success.
 * @return FAT_OK, FAT_EXISTS, FAT_FULL for a fixed root, or a traversal error.
 */
enum fat_status fat_find_slot(struct fat_volume *volume, const struct fat_entry *directory,
                              const uint8_t name[11], struct fat_slot *slot);

/**
 * @brief Add one VFAT record or invalidate a broken sequence.
 *
 * @param[in,out] name Pending sequence initialized with a count of zero.
 * @param[in] raw The 32-byte long-name directory record.
 */
void fat_collect_name(struct fat_long_name *name, const uint8_t *raw);

/**
 * @brief Decode a complete VFAT sequence tied to the supplied short record.
 *
 * @param[in] name Pending sequence that immediately precedes the short record.
 * @param[in] raw The 32-byte short-name directory record.
 * @param[out] path Storage for FAT_LONG_NAME_BYTES bytes. Empty on invalid metadata.
 */
void fat_decode_long_name(const struct fat_long_name *name, const uint8_t *raw, char *path);

/**
 * @brief Decode a short name from DOS code page 437 to UTF-8.
 *
 * @param[in] raw The 32-byte short-name directory record including display-case flags.
 * @param[out] path Storage for FAT_SHORT_NAME_BYTES bytes.
 */
void fat_decode_short_name(const uint8_t *raw, char *path);

#endif
