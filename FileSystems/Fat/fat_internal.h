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

/** @brief Position within the fixed root or a cluster-backed directory. */
struct fat_cursor {
    uint32_t position;         ///< Logical byte offset of the next raw record.
    uint32_t sector;           ///< Volume-relative sector containing the next record.
    uint32_t cluster;          ///< Cluster containing sector, or zero for a fixed root.
    uint32_t clusters_left;    ///< Number of validated clusters including this one.
    uint16_t remaining;        ///< Remaining entries in a fixed root.
    uint16_t offset;           ///< Offset within the current sector, possibly 512 at its end.
    uint8_t sector_in_cluster; ///< Sector index within the current cluster.
};

/** @brief Last cluster visited during a positional file read. */
struct fat_read_cursor {
    uint32_t first;   ///< First cluster of the file being read.
    uint32_t cluster; ///< Most recently reached cluster.
    uint32_t index;   ///< Zero-based index of cluster within the chain.
};

#define FAT_NAME_RECORD_UNITS 13u
#define FAT_NAME_RECORDS 21u

/** @brief Directory locations for a short record and any preceding VFAT records. */
struct fat_slot {
    struct fat_location records[FAT_NAME_RECORDS]; ///< Free slots in logical directory order.
    struct fat_location end; ///< New end marker when it lies in the old chain.
    uint32_t tail;           ///< Last cluster if these slots need growth.
    unsigned existing;       ///< Slots available in the existing directory.
    int moves_end;           ///< Selection takes up part of the unused tail.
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
 * @brief Find consecutive free records or a tail to extend and reject an existing short name.
 *
 * @param[in,out] volume Mounted geometry and sector buffers.
 * @param[in] directory Parent directory entry.
 * @param[in] name Eleven-byte uppercased and space-padded short name to check.
 * @param[in] count Total records needed, up to FAT_NAME_RECORDS.
 * @param[out] slot Insertion location or existing tail cluster on success.
 * @return FAT_OK, FAT_EXISTS, FAT_FULL for a fixed root, or a traversal error.
 */
enum fat_status fat_find_slot(struct fat_volume *volume, const struct fat_entry *directory,
                              const uint8_t name[11], unsigned count, struct fat_slot *slot);

/**
 * @brief Initialize a position within a validated directory.
 * @param[in,out] volume Mounted volume and sector buffers.
 * @param[in] cluster First cluster of the directory, or zero for a fixed root.
 * @param[in] position Byte offset of a raw 32-byte directory record.
 * @param[out] cursor Initialized iterator on success.
 * @return FAT_OK, FAT_END after the directory, or a validation or media error.
 */
enum fat_status fat_open_directory(struct fat_volume *volume, uint32_t cluster, uint32_t position,
                                   struct fat_cursor *cursor);

/**
 * @brief Read one occupied short record and any preceding validated long name.
 * @param[in,out] volume Mounted volume and sector buffers.
 * @param[in,out] cursor Directory position advanced past the returned entry.
 * @param[out] entry Decoded record on success.
 * @return FAT_OK, FAT_END, or a media or metadata error.
 */
enum fat_status fat_next_entry(struct fat_volume *volume, struct fat_cursor *cursor,
                               struct fat_entry *entry);

/**
 * @brief Resolve a pathname starting from a mounted FAT directory.
 * @param[in,out] volume Mounted volume.
 * @param[in] cluster Starting directory cluster for relative paths.
 * @param[in] path NUL-terminated absolute or relative pathname.
 * @param[out] entry Lookup result on success.
 * @return FAT_OK or a lookup or media error.
 */
enum fat_status fat_lookup_at(struct fat_volume *volume, uint32_t cluster, const char *path,
                              struct fat_entry *entry);

/**
 * @brief Decode a live short record at a previously resolved disk location.
 * @param[in,out] volume Mounted filesystem and sector buffers.
 * @param[in] sector Volume-relative sector of the record.
 * @param[in] offset Aligned byte offset within the sector.
 * @param[out] entry Entry metadata. Long names require a directory scan.
 * @return FAT_OK or a validation or media error.
 */
enum fat_status fat_entry_at(struct fat_volume *volume, uint32_t sector, uint16_t offset,
                             struct fat_entry *entry);

/**
 * @brief Validate a regular file's complete allocation chain.
 * @param[in,out] volume Mounted filesystem and sector buffers.
 * @param[in] file Decoded directory entry for the file.
 * @return FAT_OK if the chain covers exactly its file length, or an error.
 */
enum fat_status fat_validate_file(struct fat_volume *volume, const struct fat_entry *file);

/**
 * @brief Borrow bytes at an offset in a validated file.
 * @param[in,out] volume Mounted filesystem and sector buffers.
 * @param[in,out] cursor Chain position. Initialize its first field to zero before use.
 * @param[in] cluster First data cluster of the file.
 * @param[in] size File length in bytes.
 * @param[in] position Starting byte offset.
 * @param[out] bytes Borrowed sector span valid until the next driver call.
 * @param[out] count Number of available bytes.
 * @return FAT_OK, FAT_END at EOF, or a media or chain error.
 */
enum fat_status fat_file_span(struct fat_volume *volume, struct fat_read_cursor *cursor,
                              uint32_t cluster, uint32_t size, uint32_t position,
                              const uint8_t **bytes, uint16_t *count);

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
 * @param[out] oem Storage for FAT_OEM_NAME_BYTES legacy alias bytes.
 */
void fat_decode_short_name(const uint8_t *raw, char *path, char *oem);

/**
 * @brief Convert a legal UTF-8 destination leaf to UTF-16.
 * @param[in] path NUL-terminated name on its own.
 * @param[out] units Storage for FAT_LONG_NAME_UNITS UTF-16 code units.
 * @return Unit count, or zero for an invalid name.
 */
unsigned fat_encode_long_name(const char *path, uint16_t *units);

/**
 * @brief Encode one VFAT entry immediately before a short entry.
 * @param[out] raw Destination for the 32-byte entry.
 * @param[in] units UTF-16 code units without a terminator.
 * @param[in] count Number of units in the name.
 * @param[in] ordinal One-based VFAT record number, highest on disk first.
 * @param[in] short_record Entry whose alias is bound by the checksum.
 */
void fat_write_name_record(uint8_t *raw, const uint16_t *units, unsigned count, unsigned ordinal,
                           const uint8_t *short_record);

#endif
