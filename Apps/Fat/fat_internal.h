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
    uint16_t tail;             ///< Existing last directory cluster if growth is needed.
};

/** @brief Read one relative sector after checking the volume bounds. */
enum fat_status fat_read_sector(struct fat_volume *volume, uint32_t sector, uint8_t *bytes);
/** @brief Return how many clusters are needed to hold the given byte count. */
uint32_t fat_clusters_for(const struct fat_volume *volume, uint32_t size);
/** @brief Return the first relative sector of a valid data cluster. */
uint32_t fat_cluster_sector(const struct fat_volume *volume, uint16_t cluster);
/** @brief Return the FAT-relative byte offset of a cluster's allocation entry. */
uint32_t fat_link_offset(const struct fat_volume *volume, uint16_t cluster);
/** @brief Read an allocation value from the first FAT without interpreting markers. */
enum fat_status fat_link_value(struct fat_volume *volume, uint16_t cluster, uint16_t *value);
/** @brief Find a free record or a tail to extend and reject an existing short name. */
enum fat_status fat_find_slot(struct fat_volume *volume, const struct fat_entry *directory,
                              const uint8_t name[11], struct fat_slot *slot);

#endif
