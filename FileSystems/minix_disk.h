/**
 * @file minix_disk.h
 * @brief Private block, bitmap and inode operations for the MINIX driver.
 */

#ifndef CUPID16_MINIX_DISK_H
#define CUPID16_MINIX_DISK_H

#include "minix_internal.h"

/**
 * @brief Maximum link count for a MINIX V1 inode.
 */
#define LINK_MAX 250u

/**
 * @brief Number of data zones addressed directly by a V1 inode.
 */
#define DIRECT_ZONES 7u

/**
 * @brief Number of little-endian zone pointers in an indirect block.
 */
#define ZONES_PER_BLOCK (MINIX_BLOCK_SIZE / 2u)

/**
 * @brief First inode bitmap block after the boot block and superblock.
 */
#define INODE_MAP_BLOCK 2u

/**
 * @brief File type bits for a regular file inode.
 */
#define MODE_REGULAR 0100000u

/**
 * @brief File type bits for a character device inode.
 */
#define MODE_CHARACTER 0020000u

/**
 * @brief File type bits for a block device inode.
 */
#define MODE_BLOCK 0060000u

/**
 * @brief Superblock bit marking a fully committed volume.
 */
#define STATE_CLEAN 0x0001u

/**
 * @brief Superblock bit marking a volume with recorded errors.
 */
#define STATE_ERRORS 0x0002u

/**
 * @brief Maximum zone replacements tracked for one write.
 */
#define MAX_ZONE_CHANGES 8u

/**
 * @brief Replacement for one pointer in an inode or indirect table.
 */
struct zone_change {
    uint16_t source; ///< Old zone, or zero for a hole.
    uint16_t target; ///< Selected free zone for the replacement.
    uint16_t parent; ///< Parent change index, or INODE_PARENT.
    uint16_t slot;   ///< Pointer index within the parent.
    uint16_t table;  ///< Nonzero for an indirect table.
};

/**
 * @brief Replacements shared by the block paths touched in one update.
 */
struct zone_changes {
    uint16_t count; ///< Number of entries in use.
    struct zone_change
        entries[MAX_ZONE_CHANGES]; ///< Planned replacements in parent-before-child order.
};

/**
 * @brief Decode a little-endian 16-bit field.
 *
 * @param[in] bytes First byte of the little-endian field.
 * @return Unsigned value of the two bytes.
 */
uint16_t minix_word_at(const uint8_t *bytes);

/**
 * @brief Check an allocation bit without evicting a directory or data block.
 *
 * @param[in,out] volume Mounted volume and its caches.
 * @param[in] map First block of the allocation bitmap.
 * @param[in] index Bit index in the bitmap.
 * @return MINIX_OK when allocated, MINIX_CORRUPT for a clear or invalid bit,
 *     or MINIX_IO on read failure.
 */
enum minix_status minix_check_bit(struct minix_volume *volume, uint16_t map, uint16_t index);

/**
 * @brief Read an allocated inode and check its size without interpreting links.
 *
 * @param[in,out] volume Mounted volume and its caches.
 * @param[in] number Allocated inode number.
 * @param[out] inode Decoded record on success.
 * @return MINIX_OK on success, or the filesystem error that stopped the
 *     operation.
 */
enum minix_status minix_load_inode_record(struct minix_volume *volume, uint16_t number,
                                          struct minix_inode *inode);

/**
 * @brief Encode a 16-bit field in disk byte order.
 *
 * @param[out] bytes Destination for two bytes.
 * @param[in] value Value to encode.
 */
void minix_store_word(uint8_t *bytes, uint16_t value);

/**
 * @brief Flush the sector containing a changed field in the block buffer.
 *
 * @param[in,out] volume Mounted volume and its caches.
 * @param[in] block Physical block number.
 * @param[in] offset Byte offset selecting the sector.
 * @return MINIX_OK on success or MINIX_IO on write failure.
 */
enum minix_status minix_flush_sector(struct minix_volume *volume, uint16_t block, uint16_t offset);

/**
 * @brief Mark the volume dirty before changing filesystem records.
 *
 * @param[in,out] volume Writable volume holding no incomplete update.
 * @return MINIX_OK when writes may proceed, or the state write error.
 */
enum minix_status minix_begin_update(struct minix_volume *volume);

/**
 * @brief Finish an update and mark the disk clean when no open inode is detached.
 *
 * @param[in,out] volume Volume whose record and bitmap writes finished.
 * @return MINIX_OK, or the error writing the clean state.
 */
enum minix_status minix_finish_update(struct minix_volume *volume);

/**
 * @brief Find the first unused bit in an inclusive range.
 *
 * @param[in,out] volume Mounted volume and its caches.
 * @param[in] map First block of the allocation bitmap.
 * @param[in] first First candidate bit.
 * @param[in] last Last candidate bit.
 * @param[out] found Index of the unused bit.
 * @return MINIX_OK when found, MINIX_NO_SPACE when exhausted, or a read error.
 */
enum minix_status minix_free_bit(struct minix_volume *volume, uint16_t map, uint16_t first,
                                 uint16_t last, uint16_t *found);

/**
 * @brief Persist one allocation change in the bitmap sector.
 *
 * @param[in,out] volume Mounted volume and its caches.
 * @param[in] map First block of the allocation bitmap.
 * @param[in] index Bit index in the bitmap.
 * @param[in] used Nonzero to allocate the bit, zero to release it.
 * @return MINIX_OK on success, or the filesystem error that stopped the
 *     operation.
 */
enum minix_status minix_change_bit(struct minix_volume *volume, uint16_t map, uint16_t index,
                                   uint16_t used);

/**
 * @brief Update a data zone's allocation bit.
 *
 * @param[in,out] volume Mounted volume and its caches.
 * @param[in] zone Physical data zone number.
 * @param[in] used Nonzero to allocate the bit, zero to release it.
 * @return MINIX_OK on success, or the filesystem error that stopped the
 *     operation.
 */
enum minix_status minix_mark_zone(struct minix_volume *volume, uint16_t zone, uint16_t used);

/**
 * @brief Write a prepared block while it is still unreferenced.
 *
 * @param[in,out] volume Mounted volume and its caches.
 * @param[in] zone Physical data zone number.
 * @return MINIX_OK on success, or the filesystem error that stopped the
 *     operation.
 */
enum minix_status minix_save_zone(struct minix_volume *volume, uint16_t zone);

/**
 * @brief Write an inode within one sector, preserving existing ownership and
 * times.
 *
 * @param[in,out] volume Mounted volume and its caches.
 * @param[in] inode Decoded inode containing the zone pointers.
 * @param[in] created Nonzero to clear a newly allocated disk inode before
 *     filling it.
 * @return MINIX_OK on success, or the filesystem error that stopped the
 *     operation.
 */
enum minix_status minix_save_inode(struct minix_volume *volume, const struct minix_inode *inode,
                                   uint16_t created);

/**
 * @brief Prepare an unreferenced block before publishing its allocation bit.
 *
 * @param[in,out] volume Mounted volume and its caches.
 * @param[in] target Unused destination zone.
 * @param[in] source Old data zone, or zero for a hole.
 * @param[in] valid Bytes of the old block to retain.
 * @param[in] offset Offset of the replacement payload within the block.
 * @param[in] data Payload of count bytes.
 * @param[in] count Payload length in bytes.
 * @return MINIX_OK on success, or the filesystem error that stopped the
 *     operation.
 */
enum minix_status minix_write_data(struct minix_volume *volume, uint16_t target, uint16_t source,
                                   uint16_t valid, uint16_t offset, const uint8_t *data,
                                   uint16_t count);

/**
 * @brief Plan the replacements along one inode path. Adjacent data blocks
 * share parent entries, so each indirect block is copied at most once.
 *
 * @param[in,out] volume Mounted volume and its caches.
 * @param[in] inode Decoded inode containing the zone pointers.
 * @param[in] block Logical file block to replace.
 * @param[in,out] changes Accumulated replacements shared across paths.
 * @param[out] leaf Index of the replacement data block.
 * @return MINIX_OK on success, or the filesystem error that stopped the
 *     operation.
 */
enum minix_status minix_plan_zone(struct minix_volume *volume, const struct minix_inode *inode,
                                  uint32_t block, struct zone_changes *changes, uint16_t *leaf);

/**
 * @brief Choose distinct free zones before publishing any allocation bits.
 *
 * @param[in,out] volume Mounted volume and its caches.
 * @param[in,out] changes Replacement entries to receive target zone numbers.
 * @param[in,out] bit Last bitmap index considered.
 * @return MINIX_OK on success, or the filesystem error that stopped the
 *     operation.
 */
enum minix_status minix_reserve_zones(struct minix_volume *volume, struct zone_changes *changes,
                                      uint16_t *bit);

/**
 * @brief Build replacement tables from the leaves up before saving the inode.
 *
 * @param[in,out] volume Mounted volume and its caches.
 * @param[in,out] inode Inode receiving the new root pointers.
 * @param[in] changes Replacement zones for this update.
 * @return MINIX_OK on success, or the filesystem error that stopped the
 *     operation.
 */
enum minix_status minix_publish_zones(struct minix_volume *volume, struct minix_inode *inode,
                                      const struct zone_changes *changes);

/**
 * @brief Release only the blocks replaced by the newly saved inode.
 *
 * @param[in,out] volume Mounted volume and its caches.
 * @param[in] changes Replacement zones for this update.
 * @return MINIX_OK on success, or the filesystem error that stopped the
 *     operation.
 */
enum minix_status minix_release_zones(struct minix_volume *volume,
                                      const struct zone_changes *changes);

#endif
