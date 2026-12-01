/**
 * @file FileSystems/minix.c
 * @brief Reads and updates MINIX V1 volumes with 30-byte directory names.
 */

#include "minix_internal.h"

/**
 * @brief Sector size expected by the MINIX device callbacks, in bytes.
 */
#define SECTOR_BYTES 512u

/**
 * @brief Size of a V1 disk inode, in bytes.
 */
#define INODE_BYTES 32u

/**
 * @brief Maximum link count for a MINIX V1 inode.
 */
#define LINK_MAX 250u

/**
 * @brief Number of complete disk inodes in a filesystem block.
 */
#define INODES_PER_BLOCK (MINIX_BLOCK_SIZE / INODE_BYTES)

/**
 * @brief Allocation entries covered by one cached bitmap sector.
 */
#define BITS_PER_SECTOR (SECTOR_BYTES * 8u)

/**
 * @brief Allocation entries covered by one bitmap block.
 */
#define BITS_PER_BLOCK (MINIX_BLOCK_SIZE * 8u)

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
 * @brief File blocks reachable through the direct and two indirect levels.
 */
#define MAX_FILE_BLOCKS (DIRECT_ZONES + ZONES_PER_BLOCK + (uint32_t)ZONES_PER_BLOCK * ZONES_PER_BLOCK)

/**
 * @brief Maximum byte length addressable by the supported zone layout.
 */
#define MAX_FILE_SIZE (MAX_FILE_BLOCKS * MINIX_BLOCK_SIZE)

/**
 * @brief Sentinel for a replacement pointer stored directly in the inode.
 */
#define INODE_PARENT UINT16_MAX

/**
 * @brief Maximum zone replacements tracked for one write.
 */
#define MAX_ZONE_CHANGES 8u

/**
 * @brief Decode a little-endian 16-bit field.
 *
 * @param[in] bytes First byte of the little-endian field.
 * @return Unsigned value of the two bytes.
 */
static uint16_t word_at(const uint8_t *bytes)
{
    return bytes[0] | ((uint16_t)bytes[1] << 8);
}

/**
 * @brief Decode a little-endian 32-bit field.
 *
 * @param[in] bytes First byte of the little-endian field.
 * @return Unsigned value of the four bytes.
 */
static uint32_t long_at(const uint8_t *bytes)
{
    return word_at(bytes) | ((uint32_t)word_at(bytes + 2) << 16);
}

/**
 * @brief Invalidate the cached block before issuing the first sector read.
 *
 * @param[in,out] volume Mounted volume and its caches.
 * @param[in] block Physical block number.
 * @return MINIX_OK when cached, MINIX_CORRUPT for an invalid block, or
 *     MINIX_IO on read failure.
 */
static enum minix_status load_block(struct minix_volume *volume, uint16_t block)
{
    if (block >= volume->device_blocks) {
        return MINIX_CORRUPT;
    }
    if (block != volume->cached) {
        volume->cached = UINT16_MAX;
        if (!volume->read_sector(block * 2u, volume->buffer) ||
            !volume->read_sector(block * 2u + 1u, volume->buffer + SECTOR_BYTES)) {
            return MINIX_IO;
        }
        volume->cached = block;
    }
    return MINIX_OK;
}

enum minix_status minix_mount(struct minix_volume *volume, uint16_t sectors,
                              minix_sector_reader read_sector, minix_sector_writer write_sector)
{
    const uint8_t *super = volume->buffer;
    uint16_t imap;
    uint16_t zmap;
    uint16_t inode_blocks;
    uint16_t slot;
    enum minix_status status;

    volume->device_blocks = sectors / 2u;
    volume->read_sector = read_sector;
    volume->write_sector = write_sector;
    volume->cached = UINT16_MAX;
    volume->cached_bitmap_sector = UINT16_MAX;
    volume->open_inode.number = 0;
    volume->updating = 0;
    volume->orphans = 0;
    for (slot = 0; slot < MINIX_OPEN_LIMIT; ++slot) {
        volume->references[slot] = (struct minix_reference){0};
    }
    status = load_block(volume, 1);
    if (status != MINIX_OK) {
        return status;
    }
    if (word_at(super + 16) != 0x138fu || word_at(super + 10) != 0) {
        return MINIX_FORMAT;
    }

    volume->inode_count = word_at(super);
    volume->zone_count = word_at(super + 2);
    imap = word_at(super + 4);
    zmap = word_at(super + 6);
    volume->first_data = word_at(super + 8);
    volume->max_size = long_at(super + 12);
    volume->state = word_at(super + 18);
    if (volume->inode_count == 0 || volume->zone_count > volume->device_blocks ||
        volume->first_data >= volume->zone_count || volume->max_size == 0 ||
        volume->max_size > MAX_FILE_SIZE || imap < volume->inode_count / BITS_PER_BLOCK + 1u ||
        zmap < (volume->zone_count - volume->first_data) / BITS_PER_BLOCK + 1u ||
        (uint32_t)INODE_MAP_BLOCK + imap + zmap > volume->first_data) {
        return MINIX_CORRUPT;
    }
    volume->zone_map = INODE_MAP_BLOCK + imap;
    volume->inode_table = volume->zone_map + zmap;
    inode_blocks = (volume->inode_count - 1u) / INODES_PER_BLOCK + 1u;
    if (inode_blocks > volume->first_data - volume->inode_table) {
        return MINIX_CORRUPT;
    }
    return MINIX_OK;
}

/**
 * @brief Check an allocation bit without evicting a directory or data block.
 *
 * @param[in,out] volume Mounted volume and its caches.
 * @param[in] map First block of the allocation bitmap.
 * @param[in] index Bit index in the bitmap.
 * @return MINIX_OK when allocated, MINIX_CORRUPT for a clear or invalid bit,
 *     or MINIX_IO on read failure.
 */
static enum minix_status check_bit(struct minix_volume *volume, uint16_t map,
                                  uint16_t index)
{
    uint16_t block = map + index / BITS_PER_BLOCK;
    uint16_t sector = map * 2u + index / BITS_PER_SECTOR;

    if (block >= volume->device_blocks) {
        return MINIX_CORRUPT;
    }
    if (sector != volume->cached_bitmap_sector) {
        volume->cached_bitmap_sector = UINT16_MAX;
        if (!volume->read_sector(sector, volume->bitmap)) {
            return MINIX_IO;
        }
        volume->cached_bitmap_sector = sector;
    }
    return volume->bitmap[(index % BITS_PER_SECTOR) / 8u] & (1u << (index % 8u))
        ? MINIX_OK : MINIX_CORRUPT;
}

/**
 * @brief Read an allocated inode and check its size without interpreting links.
 *
 * @param[in,out] volume Mounted volume and its caches.
 * @param[in] number Allocated inode number.
 * @param[out] inode Decoded record on success.
 * @return MINIX_OK on success, or the filesystem error that stopped the
 *     operation.
 */
static enum minix_status load_inode_record(struct minix_volume *volume, uint16_t number,
                                           struct minix_inode *inode) {
    const uint8_t *bytes;
    uint16_t index;
    enum minix_status status;

    if (number == 0 || number > volume->inode_count) {
        return MINIX_CORRUPT;
    }
    status = check_bit(volume, INODE_MAP_BLOCK, number);
    if (status != MINIX_OK) {
        return status;
    }
    inode->number = number--;
    status = load_block(volume, volume->inode_table + number / INODES_PER_BLOCK);
    if (status != MINIX_OK) {
        return status;
    }
    bytes = volume->buffer + (number % INODES_PER_BLOCK) * INODE_BYTES;
    inode->mode = word_at(bytes);
    inode->uid = word_at(bytes + 2);
    inode->size = long_at(bytes + 4);
    inode->modified = long_at(bytes + 8);
    inode->gid = bytes[12];
    inode->links = bytes[13];
    for (index = 0; index < 9; ++index) {
        inode->zones[index] = word_at(bytes + 14 + index * 2u);
    }
    return inode->size <= volume->max_size ? MINIX_OK : MINIX_CORRUPT;
}

enum minix_status minix_load_inode(struct minix_volume *volume, uint16_t number,
                                    struct minix_inode *inode) {
    enum minix_status status = load_inode_record(volume, number, inode);

    return status == MINIX_OK && inode->links == 0 ? MINIX_CORRUPT : status;
}

enum minix_status minix_load_zone(struct minix_volume *volume, uint16_t zone)
{
    enum minix_status status;

    if (zone < volume->first_data || zone >= volume->zone_count) {
        return MINIX_CORRUPT;
    }
    if (zone == volume->cached) {
        return MINIX_OK;
    }
    status = check_bit(volume, volume->zone_map, zone - volume->first_data + 1u);
    return status == MINIX_OK ? load_block(volume, zone) : status;
}

/**
 * @brief Read a zone pointer from an indirect table.
 *
 * @param[in,out] volume Mounted volume and its caches.
 * @param[in] table Table zone, or zero for an absent subtree.
 * @param[in] index Slot within the table.
 * @param[out] zone Referenced zone, or zero for a hole.
 * @return MINIX_OK on success, or the filesystem error that stopped the
 *     operation.
 */
static enum minix_status indirect(struct minix_volume *volume, uint16_t table,
                                  uint16_t index, uint16_t *zone)
{
    enum minix_status status;

    *zone = 0;
    if (index >= ZONES_PER_BLOCK) {
        return MINIX_CORRUPT;
    }
    if (table == 0) {
        return MINIX_OK;
    }
    status = minix_load_zone(volume, table);
    if (status == MINIX_OK) {
        *zone = word_at(volume->buffer + index * 2u);
    }
    return status;
}

/**
 * @brief Return the inode slot and any indirect slots for a logical block.
 *
 * @param[in] index Logical block number.
 * @param[out] slots Three slots for the path from inode to leaf.
 * @return Number of occupied slots from one to three, or zero if out of range.
 */
static uint16_t zone_path(uint32_t index, uint16_t slots[3])
{
    if (index >= MAX_FILE_BLOCKS) {
        return 0;
    }
    if (index < DIRECT_ZONES) {
        slots[0] = (uint16_t)index;
        return 1;
    }
    index -= DIRECT_ZONES;
    if (index < ZONES_PER_BLOCK) {
        slots[0] = 7;
        slots[1] = (uint16_t)index;
        return 2;
    }
    index -= ZONES_PER_BLOCK;
    slots[0] = 8;
    slots[1] = (uint16_t)(index / ZONES_PER_BLOCK);
    slots[2] = (uint16_t)(index % ZONES_PER_BLOCK);
    return 3;
}

enum minix_status minix_file_zone(struct minix_volume *volume,
                                   const struct minix_inode *inode,
                                   uint32_t index, uint16_t *zone)
{
    uint16_t slots[3];
    uint16_t depth = zone_path(index, slots);
    uint16_t level;
    enum minix_status status;

    if (depth == 0) {
        return MINIX_CORRUPT;
    }
    *zone = inode->zones[slots[0]];
    for (level = 1; level < depth; ++level) {
        status = indirect(volume, *zone, slots[level], zone);
        if (status != MINIX_OK) {
            return status;
        }
    }
    return MINIX_OK;
}

/**
 * @brief Expose bytes up to the next block boundary or end of file.
 *
 * @param[in,out] volume Mounted volume and its caches.
 * @param[in] inode Decoded inode containing the zone pointers.
 * @param[in] position Byte offset in the file.
 * @param[out] data Borrowed bytes valid until the volume buffer is reused.
 * @param[out] count Length of the span in bytes.
 * @return MINIX_OK, MINIX_END at EOF, or a filesystem error.
 */
static enum minix_status read_chunk(struct minix_volume *volume,
                                    const struct minix_inode *inode, uint32_t position,
                                    const uint8_t **data, uint16_t *count)
{
    uint16_t zone;
    uint16_t offset;
    uint16_t available;
    uint16_t index;
    enum minix_status status;

    if (position >= inode->size) {
        return MINIX_END;
    }
    status = minix_file_zone(volume, inode, position / MINIX_BLOCK_SIZE, &zone);
    if (status != MINIX_OK) {
        return status;
    }
    if (zone != 0) {
        status = minix_load_zone(volume, zone);
        if (status != MINIX_OK) {
            return status;
        }
    } else {
        if ((inode->mode & MODE_TYPE) == MODE_DIRECTORY) {
            return MINIX_CORRUPT;
        }
        volume->cached = UINT16_MAX;
        for (index = 0; index < MINIX_BLOCK_SIZE; ++index) {
            volume->buffer[index] = 0;
        }
    }
    offset = (uint16_t)(position % MINIX_BLOCK_SIZE);
    available = MINIX_BLOCK_SIZE - offset;
    *count = inode->size - position < available ? (uint16_t)(inode->size - position) : available;
    *data = volume->buffer + offset;
    return MINIX_OK;
}

enum minix_status minix_read(struct minix_volume *volume, const struct minix_inode *inode,
                             uint32_t position, const uint8_t **data, uint16_t *count)
{
    if ((inode->mode & MODE_TYPE) != MODE_REGULAR) {
        return MINIX_NOT_FILE;
    }
    return read_chunk(volume, inode, position, data, count);
}

enum minix_status minix_next(struct minix_volume *volume,
                             const struct minix_inode *directory, uint32_t *position,
                             struct vfs_dirent *entry)
{
    const uint8_t *bytes;
    uint16_t count;
    uint16_t index;
    enum minix_status status;

    if ((directory->mode & MODE_TYPE) != MODE_DIRECTORY) {
        return MINIX_NOT_DIRECTORY;
    }
    if (directory->size % DIR_ENTRY_BYTES != 0 || *position % DIR_ENTRY_BYTES != 0) {
        return MINIX_CORRUPT;
    }
    do {
        status = read_chunk(volume, directory, *position, &bytes, &count);
        if (status != MINIX_OK) {
            return status;
        }
        *position += DIR_ENTRY_BYTES;
        entry->inode = word_at(bytes);
    } while (entry->inode == 0);

    if (entry->inode > volume->inode_count || bytes[2] == 0) {
        return MINIX_CORRUPT;
    }
    for (index = 0; index < MINIX_NAME_MAX && bytes[2 + index] != 0; ++index) {
        if (bytes[2 + index] == '/') {
            return MINIX_CORRUPT;
        }
        entry->name[index] = (char)bytes[2 + index];
    }
    entry->name[index] = 0;
    entry->offset = *position - DIR_ENTRY_BYTES;
    return check_bit(volume, INODE_MAP_BLOCK, entry->inode);
}

/**
 * @brief Encode a 16-bit field in disk byte order.
 *
 * @param[out] bytes Destination for two bytes.
 * @param[in] value Value to encode.
 */
static void store_word(uint8_t *bytes, uint16_t value)
{
    bytes[0] = (uint8_t)value;
    bytes[1] = (uint8_t)(value >> 8);
}

/**
 * @brief Encode a 32-bit field in disk byte order.
 *
 * @param[out] bytes Destination for four bytes.
 * @param[in] value Value to encode.
 */
static void store_long(uint8_t *bytes, uint32_t value)
{
    store_word(bytes, (uint16_t)value);
    store_word(bytes + 2, (uint16_t)(value >> 16));
}

/**
 * @brief Flush the sector containing a changed field in the block buffer.
 *
 * @param[in,out] volume Mounted volume and its caches.
 * @param[in] block Physical block number.
 * @param[in] offset Byte offset selecting the sector.
 * @return MINIX_OK on success or MINIX_IO on write failure.
 */
static enum minix_status flush_sector(struct minix_volume *volume, uint16_t block,
                                     uint16_t offset)
{
    uint16_t in_block = offset / SECTOR_BYTES;
    uint16_t sector = block * 2u + in_block;

    if (sector == volume->cached_bitmap_sector) {
        volume->cached_bitmap_sector = UINT16_MAX;
    }
    if (!volume->write_sector(sector, volume->buffer + in_block * SECTOR_BYTES)) {
        volume->cached = UINT16_MAX;
        return MINIX_IO;
    }
    return MINIX_OK;
}

/**
 * @brief Persist the superblock state before updating the cached state.
 *
 * @param[in,out] volume Mounted volume and its caches.
 * @param[in] state State bits to store.
 * @return MINIX_OK on success, or the filesystem error that stopped the
 *     operation.
 */
static enum minix_status set_state(struct minix_volume *volume, uint16_t state)
{
    enum minix_status status = load_block(volume, 1);

    volume->state = state & ~STATE_CLEAN;
    if (status == MINIX_OK) {
        store_word(volume->buffer + 18, state);
        status = flush_sector(volume, 1, 18);
    }
    if (status == MINIX_OK) {
        volume->state = state;
    }
    return status;
}

/**
 * @brief Mark the volume dirty before changing filesystem records.
 *
 * @param[in,out] volume Writable volume holding no incomplete update.
 * @return MINIX_OK when writes may proceed, or the state write error.
 */
static enum minix_status begin_update(struct minix_volume *volume) {
    volume->open_inode.number = 0;
    volume->updating = 1;
    if (volume->state & STATE_CLEAN) {
        return set_state(volume, volume->state & ~STATE_CLEAN);
    }
    return MINIX_OK;
}

/**
 * @brief Finish an update and mark the disk clean when no open inode is detached.
 *
 * @param[in,out] volume Volume whose record and bitmap writes finished.
 * @return MINIX_OK, or the error writing the clean state.
 */
static enum minix_status finish_update(struct minix_volume *volume) {
    enum minix_status status = MINIX_OK;

    if (volume->orphans == 0) {
        status = set_state(volume, volume->state | STATE_CLEAN);
    }
    if (status == MINIX_OK) {
        volume->updating = 0;
    }
    return status;
}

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
static enum minix_status free_bit(struct minix_volume *volume, uint16_t map,
                                  uint16_t first, uint16_t last, uint16_t *found)
{
    uint16_t index;
    enum minix_status status;

    if (first > last) {
        return MINIX_NO_SPACE;
    }
    for (index = first;; ++index) {
        status = load_block(volume, map + index / BITS_PER_BLOCK);
        if (status != MINIX_OK) {
            return status;
        }
        if (!(volume->buffer[(index % BITS_PER_BLOCK) / 8u] & (1u << (index % 8u)))) {
            *found = index;
            return MINIX_OK;
        }
        if (index == last) {
            return MINIX_NO_SPACE;
        }
    }
}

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
static enum minix_status change_bit(struct minix_volume *volume, uint16_t map,
                                    uint16_t index, uint16_t used)
{
    uint16_t block = map + index / BITS_PER_BLOCK;
    uint16_t offset = (index % BITS_PER_BLOCK) / 8u;
    uint8_t mask = (uint8_t)(1u << (index % 8u));
    enum minix_status status = load_block(volume, block);

    if (status != MINIX_OK) {
        return status;
    }
    if (used) {
        volume->buffer[offset] |= mask;
    } else {
        volume->buffer[offset] &= (uint8_t)~mask;
    }
    return flush_sector(volume, block, offset);
}

/**
 * @brief Update a data zone's allocation bit.
 *
 * @param[in,out] volume Mounted volume and its caches.
 * @param[in] zone Physical data zone number.
 * @param[in] used Nonzero to allocate the bit, zero to release it.
 * @return MINIX_OK on success, or the filesystem error that stopped the
 *     operation.
 */
static enum minix_status mark_zone(struct minix_volume *volume, uint16_t zone, uint16_t used)
{
    return change_bit(volume, volume->zone_map, zone - volume->first_data + 1u, used);
}

/**
 * @brief Write a prepared block while it is still unreferenced.
 *
 * @param[in,out] volume Mounted volume and its caches.
 * @param[in] zone Physical data zone number.
 * @return MINIX_OK on success, or the filesystem error that stopped the
 *     operation.
 */
static enum minix_status save_zone(struct minix_volume *volume, uint16_t zone)
{
    enum minix_status status;

    volume->cached = UINT16_MAX;
    status = flush_sector(volume, zone, 0);
    if (status == MINIX_OK) {
        status = flush_sector(volume, zone, SECTOR_BYTES);
    }
    return status == MINIX_OK ? mark_zone(volume, zone, 1) : status;
}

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
static enum minix_status save_inode(struct minix_volume *volume, const struct minix_inode *inode,
                                   uint16_t created)
{
    uint16_t index = inode->number - 1u;
    uint16_t block = volume->inode_table + index / INODES_PER_BLOCK;
    uint16_t offset = (index % INODES_PER_BLOCK) * INODE_BYTES;
    uint8_t *bytes = volume->buffer + offset;
    enum minix_status status = load_block(volume, block);

    if (status != MINIX_OK) {
        return status;
    }
    if (created) {
        for (index = 0; index < INODE_BYTES; ++index) {
            bytes[index] = 0;
        }
    }
    store_word(bytes, inode->mode);
    bytes[13] = inode->links;
    store_long(bytes + 4, inode->size);
    for (index = 0; index < 9; ++index) {
        store_word(bytes + 14 + index * 2u, inode->zones[index]);
    }
    return flush_sector(volume, block, offset);
}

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
static enum minix_status write_data(struct minix_volume *volume, uint16_t target,
                                    uint16_t source, uint16_t valid, uint16_t offset,
                                    const uint8_t *data, uint16_t count)
{
    uint16_t index;
    enum minix_status status;

    if (source != 0) {
        status = minix_load_zone(volume, source);
        if (status != MINIX_OK) {
            return status;
        }
    } else {
        valid = 0;
    }
    for (index = valid; index < MINIX_BLOCK_SIZE; ++index) {
        volume->buffer[index] = 0;
    }
    for (index = 0; index < count; ++index) {
        volume->buffer[offset + index] = data[index];
    }
    return save_zone(volume, target);
}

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
static enum minix_status plan_zone(struct minix_volume *volume, const struct minix_inode *inode,
                                   uint32_t block, struct zone_changes *changes, uint16_t *leaf)
{
    uint16_t slots[3];
    uint16_t depth = zone_path(block, slots);
    uint16_t parent = INODE_PARENT;
    uint16_t level;
    uint16_t index;
    uint16_t other;
    struct zone_change *entry;
    enum minix_status status;

    if (depth == 0) {
        return MINIX_LIMIT;
    }
    for (level = 0; level < depth; ++level) {
        for (index = 0; index < changes->count; ++index) {
            entry = &changes->entries[index];
            if (entry->parent == parent && entry->slot == slots[level]) {
                break;
            }
        }
        if (index < changes->count) {
            parent = index;
            continue;
        }
        if (index == MAX_ZONE_CHANGES) {
            return MINIX_LIMIT;
        }
        entry = &changes->entries[index];
        entry->parent = parent;
        entry->slot = slots[level];
        entry->table = level + 1u < depth;
        if (parent == INODE_PARENT) {
            entry->source = inode->zones[slots[level]];
        } else {
            status = indirect(volume, changes->entries[parent].source, entry->slot, &entry->source);
            if (status != MINIX_OK) {
                return status;
            }
        }
        if (entry->source != 0) {
            for (other = 0; other < 9; ++other) {
                if (inode->zones[other] == entry->source &&
                    (parent != INODE_PARENT || other != entry->slot)) {
                    return MINIX_CORRUPT;
                }
            }
            for (other = 0; other < changes->count; ++other) {
                if (changes->entries[other].source == entry->source) {
                    return MINIX_CORRUPT;
                }
            }
            status = minix_load_zone(volume, entry->source);
            if (status != MINIX_OK) {
                return status;
            }
        }
        ++changes->count;
        parent = index;
    }
    *leaf = parent;
    return MINIX_OK;
}

/**
 * @brief Choose distinct free zones before publishing any allocation bits.
 *
 * @param[in,out] volume Mounted volume and its caches.
 * @param[in,out] changes Replacement entries to receive target zone numbers.
 * @param[in,out] bit Last bitmap index considered.
 * @return MINIX_OK on success, or the filesystem error that stopped the
 *     operation.
 */
static enum minix_status reserve_zones(struct minix_volume *volume, struct zone_changes *changes,
                                     uint16_t *bit)
{
    uint16_t index;
    enum minix_status status;

    for (index = 0; index < changes->count; ++index) {
        status = free_bit(volume, volume->zone_map, *bit + 1u,
                          volume->zone_count - volume->first_data, bit);
        if (status != MINIX_OK) {
            return status;
        }
        changes->entries[index].target = volume->first_data + *bit - 1u;
    }
    return MINIX_OK;
}

/**
 * @brief Build replacement tables from the leaves up before saving the inode.
 *
 * @param[in,out] volume Mounted volume and its caches.
 * @param[in,out] inode Inode receiving the new root pointers.
 * @param[in] changes Replacement zones for this update.
 * @return MINIX_OK on success, or the filesystem error that stopped the
 *     operation.
 */
static enum minix_status publish_zones(struct minix_volume *volume, struct minix_inode *inode,
                                      const struct zone_changes *changes)
{
    uint16_t index = changes->count;
    uint16_t child;
    const struct zone_change *entry;
    enum minix_status status;

    while (index != 0) {
        --index;
        entry = &changes->entries[index];
        if (entry->table) {
            if (entry->source != 0) {
                status = minix_load_zone(volume, entry->source);
                if (status != MINIX_OK) {
                    return status;
                }
            } else {
                for (child = 0; child < MINIX_BLOCK_SIZE; ++child) {
                    volume->buffer[child] = 0;
                }
            }
            for (child = index + 1u; child < changes->count; ++child) {
                const struct zone_change *link = &changes->entries[child];
                if (link->parent == index) {
                    store_word(volume->buffer + link->slot * 2u, link->target);
                }
            }
            status = save_zone(volume, entry->target);
            if (status != MINIX_OK) {
                return status;
            }
        }
        if (entry->parent == INODE_PARENT) {
            inode->zones[entry->slot] = entry->target;
        }
    }
    return MINIX_OK;
}

/**
 * @brief Release only the blocks replaced by the newly saved inode.
 *
 * @param[in,out] volume Mounted volume and its caches.
 * @param[in] changes Replacement zones for this update.
 * @return MINIX_OK on success, or the filesystem error that stopped the
 *     operation.
 */
static enum minix_status release_zones(struct minix_volume *volume, const struct zone_changes *changes)
{
    uint16_t index;
    enum minix_status status;

    for (index = 0; index < changes->count; ++index) {
        if (changes->entries[index].source != 0) {
            status = mark_zone(volume, changes->entries[index].source, 0);
            if (status != MINIX_OK) {
                return status;
            }
        }
    }
    return MINIX_OK;
}

/**
 * @brief Blocks to replace before publishing a file write.
 */
struct write_plan {
    struct zone_changes changes; ///< Data and indirect block replacements.
    uint32_t position;           ///< Starting byte offset.
    uint16_t blocks;             ///< Number of data blocks touched by the payload.
    uint16_t data_entries[2];    ///< Change index for each touched data block.
    uint16_t tail_entry;         ///< Change for old EOF slack, or UINT16_MAX.
};

/**
 * @brief Plan the blocks touched by a write and clear any old EOF slack it
 * exposes.
 *
 * @param[in,out] volume Mounted volume and its caches.
 * @param[in] file Regular file inode to update.
 * @param[in] position Byte offset in the file.
 * @param[in] count Payload length in bytes.
 * @param[out] plan Storage for the prepared update.
 * @return MINIX_OK on success, or the filesystem error that stopped the
 *     operation.
 */
static enum minix_status plan_write(struct minix_volume *volume, const struct minix_inode *file,
                                    uint32_t position, uint16_t count, struct write_plan *plan)
{
    uint32_t first = position / MINIX_BLOCK_SIZE;
    uint32_t tail = file->size / MINIX_BLOCK_SIZE;
    uint16_t offset = (uint16_t)(position % MINIX_BLOCK_SIZE);
    uint16_t index, zone;
    enum minix_status status;

    if (count > MINIX_BLOCK_SIZE || position > volume->max_size ||
        count > volume->max_size - position) {
        return MINIX_LIMIT;
    }
    plan->position = position;
    plan->blocks = count == 0 ? 0 : (offset + count - 1u) / MINIX_BLOCK_SIZE + 1u;
    plan->tail_entry = UINT16_MAX;
    plan->changes.count = 0;
    if (count != 0 && first > tail && file->size % MINIX_BLOCK_SIZE != 0) {
        status = minix_file_zone(volume, file, tail, &zone);
        if (status != MINIX_OK) {
            return status;
        }
        if (zone != 0) {
            status = plan_zone(volume, file, tail, &plan->changes, &plan->tail_entry);
            if (status != MINIX_OK) {
                return status;
            }
        }
    }
    for (index = 0; index < plan->blocks; ++index) {
        status = plan_zone(volume, file, first + index, &plan->changes, &plan->data_entries[index]);
        if (status != MINIX_OK) {
            return status;
        }
        if ((first + index) * MINIX_BLOCK_SIZE >= file->size &&
            plan->changes.entries[plan->data_entries[index]].source != 0) {
            return MINIX_CORRUPT;
        }
    }
    return MINIX_OK;
}

/**
 * @brief Prepare the data and replacement tables before saving the new inode.
 *
 * @param[in,out] volume Mounted volume and its caches.
 * @param[in,out] file Inode receiving the replacement pointers.
 * @param[in] plan Prepared write and target zones.
 * @param[in] data Payload of count bytes.
 * @param[in] count Payload length in bytes.
 * @return MINIX_OK on success, or the filesystem error that stopped the
 *     operation.
 */
static enum minix_status save_write(struct minix_volume *volume, struct minix_inode *file,
                                    const struct write_plan *plan, const uint8_t *data,
                                    uint16_t count)
{
    uint32_t block = plan->position / MINIX_BLOCK_SIZE * MINIX_BLOCK_SIZE;
    uint32_t valid;
    uint16_t offset = (uint16_t)(plan->position % MINIX_BLOCK_SIZE);
    uint16_t index, chunk, remaining = count;
    const struct zone_change *entry;
    enum minix_status status;

    if (plan->tail_entry != UINT16_MAX) {
        entry = &plan->changes.entries[plan->tail_entry];
        status = write_data(volume, entry->target, entry->source,
                            (uint16_t)(file->size % MINIX_BLOCK_SIZE), 0, 0, 0);
        if (status != MINIX_OK) {
            return status;
        }
    }
    for (index = 0; index < plan->blocks; ++index) {
        entry = &plan->changes.entries[plan->data_entries[index]];
        valid = file->size > block ? file->size - block : 0;
        if (valid > MINIX_BLOCK_SIZE) {
            valid = MINIX_BLOCK_SIZE;
        }
        chunk = MINIX_BLOCK_SIZE - offset;
        if (chunk > remaining) {
            chunk = remaining;
        }
        status = write_data(volume, entry->target, entry->source, (uint16_t)valid, offset, data, chunk);
        if (status != MINIX_OK) {
            return status;
        }
        data += chunk;
        remaining -= chunk;
        offset = 0;
        block += MINIX_BLOCK_SIZE;
    }
    if (plan->position + count > file->size) {
        file->size = plan->position + count;
    }
    return publish_zones(volume, file, &plan->changes);
}

/**
 * @brief Location and allocation work for a directory entry.
 */
struct entry_plan {
    uint32_t slot;               ///< Byte offset within the directory.
    uint16_t zone;               ///< Existing directory zone when reusing a block.
    uint16_t leaf;               ///< Change index of a newly allocated directory block.
    struct zone_changes changes; ///< Replacements required for directory growth.
};

/**
 * @brief Plan a directory entry in an existing block or a newly allocated
 * block.
 *
 * @param[in,out] volume Mounted volume and its caches.
 * @param[in] directory Parent directory inode.
 * @param[in] slot Byte offset of the directory entry.
 * @param[out] plan Storage for the prepared update.
 * @return MINIX_OK on success, or the filesystem error that stopped the
 *     operation.
 */
static enum minix_status plan_entry(struct minix_volume *volume, const struct minix_inode *directory,
                                     uint32_t slot, struct entry_plan *plan)
{
    uint32_t dir_index = slot / MINIX_BLOCK_SIZE;
    enum minix_status status;

    plan->slot = slot;
    plan->changes.count = 0;
    if (slot == directory->size && slot + DIR_ENTRY_BYTES > volume->max_size) {
        return MINIX_LIMIT;
    }
    if (slot == directory->size && slot % MINIX_BLOCK_SIZE == 0) {
        status = plan_zone(volume, directory, dir_index, &plan->changes, &plan->leaf);
        if (status == MINIX_OK && plan->changes.entries[plan->leaf].source != 0) {
            return MINIX_CORRUPT;
        }
        return status;
    }
    status = minix_file_zone(volume, directory, dir_index, &plan->zone);
    return status == MINIX_OK ? minix_load_zone(volume, plan->zone) : status;
}

/**
 * @brief Initialize an empty inode and select a free inode number.
 *
 * @param[in,out] volume Mounted volume and its caches.
 * @param[out] inode Prepared inode on success.
 * @param[in] mode Access bits for a new inode.
 * @param[in] links Initial directory link count.
 * @return MINIX_OK on success, or the filesystem error that stopped the
 *     operation.
 */
static enum minix_status plan_inode(struct minix_volume *volume, struct minix_inode *inode,
                                     uint16_t mode, uint8_t links)
{
    *inode = (struct minix_inode){0};
    inode->mode = mode;
    inode->links = links;
    return free_bit(volume, INODE_MAP_BLOCK, 1, volume->inode_count, &inode->number);
}

/**
 * @brief Resources needed to append data or create a directory entry.
 */
struct append_plan {
    struct minix_inode file; ///< Target inode before publication.
    struct entry_plan entry; ///< Location for a new name.
    struct write_plan write; ///< Replacements for the file payload.
    uint16_t created;        ///< Nonzero when a new inode is required.
};

/**
 * @brief Plan a regular file write or the creation of a symbolic link.
 *
 * @param[in,out] volume Mounted volume and its caches.
 * @param[in] directory Parent directory inode.
 * @param[in] name Final path component and byte length.
 * @param[in] mode Inode type and access bits for a new file.
 * @param[in] count Payload length in bytes.
 * @param[out] plan Storage for the prepared update.
 * @return MINIX_OK on success, or the filesystem error that stopped the
 *     operation.
 */
static enum minix_status plan_append(struct minix_volume *volume,
                                     const struct minix_inode *directory,
                                     const struct minix_name *name, uint16_t mode, uint16_t count,
                                     struct append_plan *plan)
{
    uint16_t number;
    uint16_t bit = 0;
    uint32_t slot;
    enum minix_status status;

    if (name->length == 0 || minix_dot_name(name->text, name->length)) {
        return MINIX_PATH;
    }
    status = minix_find_child(volume, directory, name->text, name->length, &number, &slot);
    plan->created = status == MINIX_MISSING;
    if (status == MINIX_OK && (mode & MODE_TYPE) == MODE_SYMLINK) {
        return MINIX_EXISTS;
    }
    plan->entry.changes.count = 0;
    if (plan->created) {
        status = plan_entry(volume, directory, slot, &plan->entry);
        if (status == MINIX_OK) {
            status = plan_inode(volume, &plan->file, mode, 1);
        }
    } else if (status == MINIX_OK) {
        status = minix_load_inode(volume, number, &plan->file);
    }
    if (status != MINIX_OK) {
        return status;
    }
    if (!plan->created && (plan->file.mode & MODE_TYPE) != MODE_REGULAR) {
        return MINIX_NOT_FILE;
    }
    status = plan_write(volume, &plan->file, plan->file.size, count, &plan->write);
    if (status != MINIX_OK) {
        return status;
    }
    status = reserve_zones(volume, &plan->write.changes, &bit);
    return status == MINIX_OK ? reserve_zones(volume, &plan->entry.changes, &bit) : status;
}

/**
 * @brief Encode an inode number and zero-pad its directory name.
 *
 * @param[out] entry Destination for one directory entry.
 * @param[in] number Inode named by the entry.
 * @param[in] name Name bytes to copy.
 * @param[in] length Name length, at most 30 bytes.
 */
static void store_entry(uint8_t *entry, uint16_t number, const char *name, uint16_t length)
{
    uint16_t index;

    store_word(entry, number);
    for (index = 0; index < MINIX_NAME_MAX; ++index) {
        entry[2 + index] = index < length ? (uint8_t)name[index] : 0;
    }
}

/**
 * @brief Publish a new inode in the directory after its data and allocation
 * bits.
 *
 * @param[in,out] volume Mounted volume and its caches.
 * @param[in] directory Parent directory inode.
 * @param[in] name Final path component and byte length.
 * @param[in] plan Prepared directory slot and replacement zones.
 * @param[in] number Allocated inode number.
 * @param[in] directory_link Nonzero when adding a child directory.
 * @return MINIX_OK on success, or the filesystem error that stopped the
 *     operation.
 */
static enum minix_status publish_entry(struct minix_volume *volume,
                                       const struct minix_inode *directory,
                                       const struct minix_name *name, const struct entry_plan *plan,
                                       uint16_t number, uint16_t directory_link)
{
    struct minix_inode updated;
    uint16_t offset = (uint16_t)(plan->slot % MINIX_BLOCK_SIZE);
    uint16_t new_block = plan->changes.count != 0;
    uint16_t zone = new_block ? plan->changes.entries[plan->leaf].target : plan->zone;
    uint16_t index;
    enum minix_status status;

    if (new_block) {
        for (index = 0; index < MINIX_BLOCK_SIZE; ++index) {
            volume->buffer[index] = 0;
        }
    } else {
        status = minix_load_zone(volume, zone);
        if (status != MINIX_OK) {
            return status;
        }
    }
    store_entry(volume->buffer + offset, number, name->text, name->length);
    status = new_block ? save_zone(volume, zone) : flush_sector(volume, zone, offset);
    if (status != MINIX_OK || (plan->slot < directory->size && !directory_link)) {
        return status;
    }
    updated = *directory;
    if (plan->slot == directory->size) {
        status = publish_zones(volume, &updated, &plan->changes);
        if (status != MINIX_OK) {
            return status;
        }
        updated.size += DIR_ENTRY_BYTES;
    }
    updated.links += directory_link;
    return save_inode(volume, &updated, 0);
}

/**
 * @brief Check the writer callback and superblock state before a mutation.
 *
 * @param[in] volume Volume to inspect.
 * @return MINIX_OK, MINIX_READ_ONLY, or MINIX_UNCLEAN.
 */
static enum minix_status writable(struct minix_volume *volume)
{
    if (volume->write_sector == 0) {
        return MINIX_READ_ONLY;
    }
    if (volume->updating || (volume->state & STATE_ERRORS) ||
        (!(volume->state & STATE_CLEAN) && volume->orphans == 0)) {
        return MINIX_UNCLEAN;
    }
    return MINIX_OK;
}

/**
 * @brief Append data or publish a newly created file or symbolic link.
 *
 * @param[in,out] volume Mounted volume and its caches.
 * @param[in] directory Parent directory inode.
 * @param[in] name Final path component and byte length.
 * @param[in] mode Inode type and access bits for a new file.
 * @param[in] data Payload of count bytes, including the terminator for a link.
 * @param[in] count Payload length in bytes.
 * @param[out] number Resulting file inode number.
 * @return MINIX_OK on success, or the filesystem error that stopped the
 *     operation.
 */
static enum minix_status append_entry(struct minix_volume *volume, const struct minix_inode *directory,
                                      const struct minix_name *name, uint16_t mode, const uint8_t *data,
                                      uint16_t count, uint16_t *number)
{
    struct append_plan plan;
    enum minix_status status = writable(volume);

    if (status != MINIX_OK) {
        return status;
    }
    status = plan_append(volume, directory, name, mode, count, &plan);
    if (status != MINIX_OK) {
        return status;
    }
    *number = plan.file.number;
    if (!plan.created && count == 0) {
        return MINIX_OK;
    }
    status = begin_update(volume);
    if (status != MINIX_OK) {
        return status;
    }
    status = save_write(volume, &plan.file, &plan.write, data, count);
    if (status != MINIX_OK) {
        return status;
    }
    if ((mode & MODE_TYPE) == MODE_SYMLINK) {
        // The stored target is NUL-terminated. Its inode size counts text bytes.
        --plan.file.size;
    }
    if (plan.created) {
        status = change_bit(volume, INODE_MAP_BLOCK, plan.file.number, 1);
        if (status != MINIX_OK) {
            return status;
        }
    }
    status = save_inode(volume, &plan.file, plan.created);
    if (status == MINIX_OK && plan.created) {
        status = publish_entry(volume, directory, name, &plan.entry, plan.file.number, 0);
    }
    if (status == MINIX_OK) {
        status = release_zones(volume, &plan.write.changes);
    }
    if (status == MINIX_OK) {
        status = release_zones(volume, &plan.entry.changes);
    }
    return status == MINIX_OK ? finish_update(volume) : status;
}

enum minix_status minix_append(struct minix_volume *volume, const struct minix_inode *directory,
                                const char *name, const uint8_t *data, uint16_t count)
{
    struct minix_name component = {name, 0};
    uint16_t number;

    while (name[component.length] != 0) {
        if (name[component.length] == '/' || ++component.length > MINIX_NAME_MAX) {
            return MINIX_PATH;
        }
    }
    return append_entry(volume, directory, &component, MODE_REGULAR | 0644u, data, count, &number);
}

/**
 * @brief Free a detached zone tree, checking each allocation bit before
 * clearing it.
 *
 * @param[in,out] volume Mounted volume and its caches.
 * @param[in] zone Physical data zone number.
 * @param[in] depth Indirect levels above the data, zero for a leaf.
 * @return MINIX_OK on success, or the filesystem error that stopped the
 *     operation.
 */
static enum minix_status release_tree(struct minix_volume *volume, uint16_t zone, uint16_t depth)
{
    uint16_t children[ZONES_PER_BLOCK];
    uint16_t index;
    enum minix_status status;

    if (zone == 0) {
        return MINIX_OK;
    }
    if (zone < volume->first_data || zone >= volume->zone_count) {
        return MINIX_CORRUPT;
    }
    if (depth != 0) {
        status = minix_load_zone(volume, zone);
        if (status != MINIX_OK) {
            return status;
        }
        for (index = 0; index < ZONES_PER_BLOCK; ++index) {
            children[index] = word_at(volume->buffer + index * 2u);
        }
        for (index = 0; index < ZONES_PER_BLOCK; ++index) {
            status = release_tree(volume, children[index], depth - 1u);
            if (status != MINIX_OK) {
                return status;
            }
        }
    }
    status = check_bit(volume, volume->zone_map, zone - volume->first_data + 1u);
    return status == MINIX_OK ? mark_zone(volume, zone, 0) : status;
}

/**
 * @brief Reclaim all zone trees referenced by a detached inode.
 *
 * @param[in,out] volume Mounted volume and its caches.
 * @param[in] inode Decoded inode containing the zone pointers.
 * @return MINIX_OK on success, or the filesystem error that stopped the
 *     operation.
 */
static enum minix_status release_inode_zones(struct minix_volume *volume,
                                             const struct minix_inode *inode)
{
    uint16_t index;
    enum minix_status status = MINIX_OK;

    for (index = 0; status == MINIX_OK && index < 9; ++index) {
        status = release_tree(volume, inode->zones[index], index < DIRECT_ZONES ? 0 : index - 6u);
    }
    return status;
}

/**
 * @brief Publish the empty inode before releasing any of its former blocks.
 *
 * @param[in,out] volume Mounted volume and its caches.
 * @param[in,out] file File whose size and zone pointers are cleared.
 * @return MINIX_OK on success, or the filesystem error that stopped the
 *     operation.
 */
static enum minix_status truncate_file(struct minix_volume *volume, struct minix_inode *file)
{
    struct minix_inode empty = *file;
    uint16_t index;
    enum minix_status status;

    empty.size = 0;
    for (index = 0; index < 9; ++index) {
        empty.zones[index] = 0;
    }
    status = begin_update(volume);
    if (status == MINIX_OK) {
        status = save_inode(volume, &empty, 0);
    }
    if (status == MINIX_OK) {
        status = release_inode_zones(volume, file);
    }
    return status == MINIX_OK ? finish_update(volume) : status;
}

/**
 * @brief Writes a directory's dot entries before linking it into its parent.
 *
 * @param[in,out] volume Mounted filesystem and its scratch buffer.
 * @param[in] cwd Working inode for relative paths.
 * @param[in] path Directory to create.
 * @param[in] mode Access bits for the new directory.
 * @return MINIX_OK on success, or the first validation or write error.
 */
static enum minix_status create_directory(struct minix_volume *volume, uint16_t cwd,
                                           const char *path, uint16_t mode)
{
    struct minix_inode parent, child;
    struct minix_path_buffer buffer;
    struct entry_plan entry;
    uint32_t slot;
    uint16_t index, bit;
    enum minix_status status = writable(volume);

    if (status != MINIX_OK) {
        return status;
    }
    status = minix_resolve_path(volume, cwd, path, &parent, LOOKUP_PARENT, &buffer);
    if (status != MINIX_OK) {
        return status;
    }
    if (buffer.leaf.length == 0 || minix_dot_name(buffer.leaf.text, buffer.leaf.length)) {
        return MINIX_EXISTS;
    }
    status = minix_find_child(volume, &parent, buffer.leaf.text, buffer.leaf.length, &index, &slot);
    if (status != MINIX_MISSING) {
        return status == MINIX_OK ? MINIX_EXISTS : status;
    }
    if (parent.links >= LINK_MAX) {
        return MINIX_TOO_MANY_LINKS;
    }
    if (volume->max_size < 2u * DIR_ENTRY_BYTES) {
        return MINIX_LIMIT;
    }
    status = plan_entry(volume, &parent, slot, &entry);
    if (status == MINIX_OK) {
        status = plan_inode(volume, &child, MODE_DIRECTORY | (mode & 0777u), 2);
    }
    if (status == MINIX_OK) {
        status = free_bit(volume, volume->zone_map, 1, volume->zone_count - volume->first_data, &bit);
    }
    if (status != MINIX_OK) {
        return status;
    }
    child.size = 2u * DIR_ENTRY_BYTES;
    child.zones[0] = volume->first_data + bit - 1u;
    status = reserve_zones(volume, &entry.changes, &bit);
    if (status != MINIX_OK) {
        return status;
    }
    status = begin_update(volume);
    if (status != MINIX_OK) {
        return status;
    }
    for (index = 0; index < MINIX_BLOCK_SIZE; ++index) {
        volume->buffer[index] = 0;
    }
    store_entry(volume->buffer, child.number, ".", 1);
    store_entry(volume->buffer + DIR_ENTRY_BYTES, parent.number, "..", 2);
    status = save_zone(volume, child.zones[0]);
    if (status == MINIX_OK) {
        status = change_bit(volume, INODE_MAP_BLOCK, child.number, 1);
    }
    if (status == MINIX_OK) {
        status = save_inode(volume, &child, 1);
    }
    if (status == MINIX_OK) {
        status = publish_entry(volume, &parent, &buffer.leaf, &entry, child.number, 1);
    }
    if (status == MINIX_OK) {
        status = release_zones(volume, &entry.changes);
    }
    return status == MINIX_OK ? finish_update(volume) : status;
}

/**
 * @brief Add a directory entry for an allocated non-directory inode.
 *
 * @param[in,out] volume Mounted filesystem and its scratch buffer.
 * @param[in] cwd Starting directory for relative paths.
 * @param[in] source Existing path to resolve through symbolic links.
 * @param[in] destination New pathname.
 * @return MINIX_OK on success, or the first lookup, validation or write error.
 */
static enum minix_status create_link(struct minix_volume *volume, uint16_t cwd, const char *source,
                                     const char *destination) {
    struct minix_inode parent, target;
    struct minix_path_buffer buffer;
    struct entry_plan entry;
    uint32_t slot;
    uint16_t existing, bit = 0;
    enum minix_status status = minix_resolve_path(volume, cwd, source, &target, LOOKUP_FOLLOW, &buffer);

    if (status != MINIX_OK) {
        return status;
    }
    if ((target.mode & MODE_TYPE) == MODE_DIRECTORY) {
        return MINIX_PERMISSION;
    }
    if (target.links >= LINK_MAX) {
        return MINIX_TOO_MANY_LINKS;
    }
    status = minix_resolve_path(volume, cwd, destination, &parent, LOOKUP_PARENT, &buffer);
    if (status != MINIX_OK) {
        return status;
    }
    if (buffer.leaf.length == 0 || minix_dot_name(buffer.leaf.text, buffer.leaf.length)) {
        return MINIX_EXISTS;
    }
    status = minix_find_child(volume, &parent, buffer.leaf.text, buffer.leaf.length, &existing, &slot);
    if (status != MINIX_MISSING) {
        return status == MINIX_OK ? MINIX_EXISTS : status;
    }
    if (buffer.leaf.text[buffer.leaf.length] != 0) {
        return MINIX_NOT_DIRECTORY;
    }
    status = writable(volume);
    if (status == MINIX_OK) {
        status = plan_entry(volume, &parent, slot, &entry);
    }
    if (status == MINIX_OK) {
        status = reserve_zones(volume, &entry.changes, &bit);
    }
    if (status != MINIX_OK) {
        return status;
    }

    status = begin_update(volume);
    if (status == MINIX_OK) {
        // Persist the higher count before the directory publishes the new name.
        ++target.links;
        status = save_inode(volume, &target, 0);
    }
    if (status == MINIX_OK) {
        status = publish_entry(volume, &parent, &buffer.leaf, &entry, target.number, 0);
    }
    if (status == MINIX_OK) {
        status = release_zones(volume, &entry.changes);
    }
    return status == MINIX_OK ? finish_update(volume) : status;
}

/**
 * @brief Read the parent inode number after validating the dot records.
 *
 * @param[in,out] volume Mounted volume and its caches.
 * @param[in] child Directory whose first two records must be dot and dot-dot.
 * @param[out] parent Inode named by dot-dot on success.
 * @return MINIX_OK or a disk or format error.
 */
static enum minix_status directory_parent(struct minix_volume *volume,
                                          const struct minix_inode *child, uint16_t *parent) {
    struct vfs_dirent entry;
    uint32_t position = 0;
    enum minix_status status = minix_next(volume, child, &position, &entry);

    if (status != MINIX_OK) {
        return status == MINIX_END ? MINIX_CORRUPT : status;
    }
    if (entry.offset != 0 || entry.inode != child->number || entry.name[0] != '.' ||
        entry.name[1] != 0) {
        return MINIX_CORRUPT;
    }
    status = minix_next(volume, child, &position, &entry);
    if (status != MINIX_OK) {
        return status == MINIX_END ? MINIX_CORRUPT : status;
    }
    if (entry.offset != DIR_ENTRY_BYTES || entry.name[0] != '.' || entry.name[1] != '.' ||
        entry.name[2] != 0) {
        return MINIX_CORRUPT;
    }
    *parent = entry.inode;
    return MINIX_OK;
}

/**
 * @brief Verify the parent relationship and check for remaining children.
 *
 * @param[in,out] volume Mounted volume and its caches.
 * @param[in] child Directory proposed for removal.
 * @param[in] parent Expected dot-dot inode number.
 * @return MINIX_OK for a valid empty directory, or an error.
 */
static enum minix_status empty_directory(struct minix_volume *volume,
                                         const struct minix_inode *child, uint16_t parent) {
    struct vfs_dirent entry;
    uint32_t position = 2u * DIR_ENTRY_BYTES;
    uint16_t actual;
    enum minix_status status = directory_parent(volume, child, &actual);

    if (status != MINIX_OK || actual != parent) {
        return status == MINIX_OK ? MINIX_CORRUPT : status;
    }
    status = minix_next(volume, child, &position, &entry);
    if (status == MINIX_END) {
        return child->links == 2 ? MINIX_OK : MINIX_CORRUPT;
    }
    return status == MINIX_OK ? MINIX_NOT_EMPTY : status;
}

/**
 * @brief Replace one directory record after marking the volume dirty.
 *
 * @param[in,out] volume Mounted volume and its caches.
 * @param[in] zone Directory zone containing the record.
 * @param[in] slot Byte position within the directory.
 * @param[in] inode Number named by the record, or zero for an unused record.
 * @param[in] name Name bytes and their length.
 * @return MINIX_OK when the record is on disk, or an I/O error.
 */
static enum minix_status write_entry(struct minix_volume *volume, uint16_t zone, uint32_t slot,
                                     uint16_t inode, const struct minix_name *name) {
    uint16_t offset = (uint16_t)(slot % MINIX_BLOCK_SIZE);
    enum minix_status status = minix_load_zone(volume, zone);

    if (status != MINIX_OK) {
        return status;
    }
    store_entry(volume->buffer + offset, inode, name->text, name->length);
    return flush_sector(volume, zone, offset);
}

/**
 * @brief Clear one directory record during an update.
 *
 * @param[in,out] volume Mounted volume and its caches.
 * @param[in] zone Directory zone containing the record.
 * @param[in] slot Byte position within the directory.
 * @return MINIX_OK when the cleared record is on disk, or the I/O error.
 */
static enum minix_status clear_entry(struct minix_volume *volume, uint16_t zone, uint32_t slot) {
    const struct minix_name empty = {0};

    return write_entry(volume, zone, slot, 0, &empty);
}

/**
 * @brief Return a detached inode and its zone tree to the allocation maps.
 *
 * @param[in,out] volume Mounted volume during an update.
 * @param[in] inode Detached inode with its original zone pointers.
 * @return MINIX_OK on success, or the first write or validation error.
 */
static enum minix_status reclaim_inode(struct minix_volume *volume,
                                       const struct minix_inode *inode) {
    struct minix_inode empty = {.number = inode->number};
    uint16_t type = inode->mode & MODE_TYPE;
    enum minix_status status = save_inode(volume, &empty, 1);

    if (status == MINIX_OK &&
        (type == MODE_REGULAR || type == MODE_DIRECTORY || type == MODE_SYMLINK)) {
        status = release_inode_zones(volume, inode);
    }
    if (status == MINIX_OK) {
        status = change_bit(volume, INODE_MAP_BLOCK, inode->number, 0);
    }
    return status;
}

/**
 * @brief Removes a directory's parent entry before reclaiming its inode and
 * blocks.
 *
 * @param[in,out] volume Mounted filesystem and its scratch buffer.
 * @param[in] cwd Working inode for relative paths.
 * @param[in] path Directory to remove.
 * @param[in] in_use Checks for live references to the directory.
 * @param[in] context Storage passed to the reference check.
 * @return MINIX_OK on success, or the first validation or write error.
 */
static enum minix_status remove_directory(struct minix_volume *volume, uint16_t cwd,
                                           const char *path,
                                           int (*in_use)(const void *context, uint16_t inode),
                                           const void *context)
{
    struct minix_inode parent, child;
    struct minix_path_buffer buffer;
    uint32_t slot;
    uint16_t number, zone;
    enum minix_status status = writable(volume);

    if (status != MINIX_OK) {
        return status;
    }
    status = minix_resolve_path(volume, cwd, path, &parent, LOOKUP_PARENT, &buffer);
    if (status != MINIX_OK) {
        return status;
    }
    if (buffer.leaf.length == 0) {
        return MINIX_BUSY;
    }
    if (minix_dot_name(buffer.leaf.text, buffer.leaf.length)) {
        return MINIX_INVALID;
    }
    status = minix_find_child(volume, &parent, buffer.leaf.text, buffer.leaf.length, &number, &slot);
    if (status == MINIX_OK) {
        status = minix_load_inode(volume, number, &child);
    }
    if (status != MINIX_OK) {
        return status;
    }
    if ((child.mode & MODE_TYPE) != MODE_DIRECTORY) {
        return MINIX_NOT_DIRECTORY;
    }
    if (number == ROOT_INODE || number == parent.number || parent.links <= 2) {
        return MINIX_CORRUPT;
    }
    if (number == cwd || in_use(context, number)) {
        return MINIX_BUSY;
    }
    status = empty_directory(volume, &child, parent.number);
    if (status == MINIX_OK) {
        status = minix_file_zone(volume, &parent, slot / MINIX_BLOCK_SIZE, &zone);
    }
    if (status != MINIX_OK) {
        return status;
    }
    status = begin_update(volume);
    if (status == MINIX_OK) {
        status = clear_entry(volume, zone, slot);
    }
    if (status == MINIX_OK) {
        --parent.links;
        status = save_inode(volume, &parent, 0);
    }
    if (status == MINIX_OK) {
        status = reclaim_inode(volume, &child);
    }
    return status == MINIX_OK ? finish_update(volume) : status;
}

/**
 * @brief Find a volume-wide inode reference or an unused entry.
 *
 * @param[in,out] volume Mounted volume.
 * @param[in] number Allocated inode number, or zero to find a free entry.
 * @return Matching entry, or null when none exists.
 */
static struct minix_reference *find_reference(struct minix_volume *volume, uint16_t number) {
    uint16_t slot;

    for (slot = 0; slot < MINIX_OPEN_LIMIT; ++slot) {
        if (volume->references[slot].number == number) {
            return &volume->references[slot];
        }
    }
    return 0;
}

/**
 * @brief Drop a detached name's link count while preserving any open descriptions.
 *
 * @param[in,out] volume Mounted volume during an update.
 * @param[in,out] file Inode whose name was removed.
 * @return MINIX_OK or an inode or bitmap write error.
 */
static enum minix_status drop_file_link(struct minix_volume *volume, struct minix_inode *file) {
    struct minix_reference *reference = find_reference(volume, file->number);
    enum minix_status status;

    if (--file->links == 0 && reference == 0) {
        return reclaim_inode(volume, file);
    }
    status = save_inode(volume, file, 0);
    if (status == MINIX_OK && file->links == 0) {
        reference->unlinked = 1;
        ++volume->orphans;
    }
    return status;
}

/**
 * @brief Remove a file name while retaining any open descriptions of its inode.
 *
 * @param[in,out] volume Mounted volume and its caches.
 * @param[in] cwd Working directory inode, or zero for the volume root.
 * @param[in] path Null-terminated pathname to unlink.
 * @return MINIX_OK on success, or the first validation or write error.
 */
static enum minix_status remove_file(struct minix_volume *volume, uint16_t cwd, const char *path) {
    struct minix_inode parent, file;
    struct minix_path_buffer buffer;
    uint32_t slot;
    uint16_t number, zone;
    enum minix_status status = minix_resolve_path(volume, cwd, path, &parent, LOOKUP_PARENT, &buffer);
    if (status != MINIX_OK) {
        return status;
    }
    if (buffer.leaf.length == 0 || minix_dot_name(buffer.leaf.text, buffer.leaf.length)) {
        return MINIX_NOT_FILE;
    }
    status = minix_find_child(volume, &parent, buffer.leaf.text, buffer.leaf.length, &number, &slot);
    if (status == MINIX_OK) {
        status = minix_load_inode(volume, number, &file);
    }
    if (status != MINIX_OK) {
        return status;
    }
    if ((file.mode & MODE_TYPE) == MODE_DIRECTORY) {
        return MINIX_NOT_FILE;
    }
    if (buffer.leaf.text[buffer.leaf.length] == '/') {
        return MINIX_NOT_DIRECTORY;
    }
    status = writable(volume);
    if (status == MINIX_OK) {
        status = minix_file_zone(volume, &parent, slot / MINIX_BLOCK_SIZE, &zone);
    }
    if (status == MINIX_OK) {
        status = begin_update(volume);
    }
    if (status == MINIX_OK) {
        status = clear_entry(volume, zone, slot);
    }
    if (status != MINIX_OK) {
        return status;
    }

    status = drop_file_link(volume, &file);
    return status == MINIX_OK ? finish_update(volume) : status;
}

/**
 * @brief Directory record and inode resolved for one side of a rename.
 */
struct rename_entry {
    struct minix_inode parent; ///< Directory holding the name.
    struct minix_inode inode;  ///< Named inode, with number zero for an unused name.
    uint32_t slot;             ///< Byte offset of the record or insertion point.
    uint16_t zone;             ///< Physical zone for an occupied record.
};

/**
 * @brief Find a rename operand or the slot available for a new name.
 *
 * @param[in,out] volume Mounted volume and its caches.
 * @param[in] cwd Starting directory for relative paths.
 * @param[in] path NUL-terminated pathname.
 * @param[out] entry Resolved parent, inode and record location.
 * @param[out] buffer Workspace holding the final component.
 * @return MINIX_OK or the first lookup or validation error.
 */
static enum minix_status lookup_rename_entry(struct minix_volume *volume, uint16_t cwd,
                                             const char *path, struct rename_entry *entry,
                                             struct minix_path_buffer *buffer) {
    uint16_t number;
    enum minix_status status =
        minix_resolve_path(volume, cwd, path, &entry->parent, LOOKUP_PARENT, buffer);

    if (status != MINIX_OK) {
        return status;
    }
    if (buffer->leaf.length == 0) {
        return MINIX_BUSY;
    }
    if (minix_dot_name(buffer->leaf.text, buffer->leaf.length)) {
        return MINIX_INVALID;
    }
    status = minix_find_child(volume, &entry->parent, buffer->leaf.text, buffer->leaf.length,
                              &number, &entry->slot);
    if (status == MINIX_MISSING) {
        entry->inode.number = 0;
        return MINIX_OK;
    }
    if (status == MINIX_OK) {
        status = minix_load_inode(volume, number, &entry->inode);
    }
    if (status != MINIX_OK) {
        return status;
    }
    if (number == ROOT_INODE || number == entry->parent.number) {
        return MINIX_CORRUPT;
    }
    if (buffer->leaf.text[buffer->leaf.length] != 0 &&
        (entry->inode.mode & MODE_TYPE) != MODE_DIRECTORY) {
        return MINIX_NOT_DIRECTORY;
    }
    return minix_file_zone(volume, &entry->parent, entry->slot / MINIX_BLOCK_SIZE, &entry->zone);
}

/**
 * @brief Check that the destination directory is outside the moved subtree.
 *
 * @param[in,out] volume Mounted volume and its caches.
 * @param[in] moving Inode number of the directory being moved.
 * @param[in] destination Parent directory of the new name.
 * @return MINIX_OK, MINIX_INVALID if the move would form a cycle, or a disk error.
 */
static enum minix_status check_move_parent(struct minix_volume *volume, uint16_t moving,
                                           const struct minix_inode *destination) {
    struct minix_inode parent = *destination;
    uint16_t remaining = volume->inode_count;
    uint16_t next;
    enum minix_status status;

    while (parent.number != ROOT_INODE) {
        if (parent.number == moving) {
            return MINIX_INVALID;
        }
        if (remaining-- == 0 || (parent.mode & MODE_TYPE) != MODE_DIRECTORY) {
            return MINIX_CORRUPT;
        }
        status = directory_parent(volume, &parent, &next);
        if (status == MINIX_OK) {
            status = minix_load_inode(volume, next, &parent);
        }
        if (status != MINIX_OK) {
            return status;
        }
    }
    return MINIX_OK;
}

/**
 * @brief Validate directory relationships and prepare a cross-directory move.
 *
 * @param[in,out] volume Mounted volume and its caches.
 * @param[in] source Directory to move and its current parent.
 * @param[in] target Destination parent and optional directory to replace.
 * @param[out] dot_zone Zone holding the moved directory's dot-dot record.
 * @return MINIX_OK or a relationship, link-limit, or transfer error.
 */
static enum minix_status plan_directory_move(struct minix_volume *volume,
                                             const struct rename_entry *source,
                                             const struct rename_entry *target,
                                             uint16_t *dot_zone) {
    uint16_t current;
    enum minix_status status = directory_parent(volume, &source->inode, &current);

    if (status != MINIX_OK) {
        return status;
    }
    if (current != source->parent.number || source->parent.links <= 2) {
        return MINIX_CORRUPT;
    }
    if (source->parent.number == target->parent.number) {
        return MINIX_OK;
    }
    status = check_move_parent(volume, source->inode.number, &target->parent);
    if (status != MINIX_OK) {
        return status;
    }
    if (target->inode.number == 0 && target->parent.links >= LINK_MAX) {
        return MINIX_TOO_MANY_LINKS;
    }
    return minix_file_zone(volume, &source->inode, 0, dot_zone);
}

/**
 * @brief Move a name and retire any inode it replaces.
 *
 * @param[in,out] volume Mounted volume and its caches.
 * @param[in] cwd Starting directory for relative pathnames.
 * @param[in] old_path NUL-terminated source pathname.
 * @param[in] new_path NUL-terminated destination pathname.
 * @param[in] in_use Callback for directory references.
 * @param[in] context Opaque argument for the reference callback.
 * @return MINIX_OK or the first validation or write error.
 */
static enum minix_status rename_inode(struct minix_volume *volume, uint16_t cwd,
                                      const char *old_path, const char *new_path,
                                      int (*in_use)(const void *context, uint16_t inode),
                                      const void *context) {
    const struct minix_name dot_dot = {"..", 2};
    struct minix_path_buffer buffer;
    struct rename_entry source, target;
    struct entry_plan entry;
    int directory, cross, replacing;
    uint16_t dot_zone = 0, bit = 0;
    enum minix_status status = lookup_rename_entry(volume, cwd, old_path, &source, &buffer);

    if (status != MINIX_OK || source.inode.number == 0) {
        return status == MINIX_OK ? MINIX_MISSING : status;
    }
    status = lookup_rename_entry(volume, cwd, new_path, &target, &buffer);
    if (status != MINIX_OK || source.inode.number == target.inode.number) {
        return status;
    }
    directory = (source.inode.mode & MODE_TYPE) == MODE_DIRECTORY;
    cross = source.parent.number != target.parent.number;
    replacing = target.inode.number != 0;
    if (!directory && buffer.leaf.text[buffer.leaf.length] != 0) {
        return MINIX_NOT_DIRECTORY;
    }
    if (replacing && directory != ((target.inode.mode & MODE_TYPE) == MODE_DIRECTORY)) {
        return directory ? MINIX_NOT_DIRECTORY : MINIX_NOT_FILE;
    }
    if (directory && replacing) {
        if (target.parent.links <= 2) {
            return MINIX_CORRUPT;
        }
        if (target.inode.number == cwd || in_use(context, target.inode.number)) {
            return MINIX_BUSY;
        }
        status = empty_directory(volume, &target.inode, target.parent.number);
        if (status != MINIX_OK) {
            return status;
        }
    }

    status = writable(volume);
    if (status == MINIX_OK && directory) {
        status = plan_directory_move(volume, &source, &target, &dot_zone);
    }
    if (status == MINIX_OK && cross && !replacing) {
        status = plan_entry(volume, &target.parent, target.slot, &entry);
        if (status == MINIX_OK) {
            status = reserve_zones(volume, &entry.changes, &bit);
        }
    }
    if (status != MINIX_OK) {
        return status;
    }

    status = begin_update(volume);
    if (status != MINIX_OK) {
        return status;
    }
    if (!cross && !replacing) {
        status = write_entry(volume, source.zone, source.slot, source.inode.number, &buffer.leaf);
        return status == MINIX_OK ? finish_update(volume) : status;
    }

    // Make the new name durable before clearing the old record.
    status = replacing
                 ? write_entry(volume, target.zone, target.slot, source.inode.number, &buffer.leaf)
                 : publish_entry(volume, &target.parent, &buffer.leaf, &entry, source.inode.number,
                                 directory);
    if (status == MINIX_OK && directory && cross) {
        status = write_entry(volume, dot_zone, DIR_ENTRY_BYTES, target.parent.number, &dot_dot);
    }
    if (status == MINIX_OK) {
        status = clear_entry(volume, source.zone, source.slot);
    }
    if (status == MINIX_OK && directory) {
        --source.parent.links;
        status = save_inode(volume, &source.parent, 0);
    }
    if (status == MINIX_OK && !replacing) {
        status = release_zones(volume, &entry.changes);
    }
    if (status == MINIX_OK && replacing) {
        status = directory ? reclaim_inode(volume, &target.inode)
                           : drop_file_link(volume, &target.inode);
    }
    return status == MINIX_OK ? finish_update(volume) : status;
}

/**
 * @brief Translate a driver result for a VFS caller.
 *
 * @param[in] status Driver status to translate.
 * @return Corresponding VFS status.
 */
static enum vfs_status vfs_status_from_minix(enum minix_status status)
{
    switch (status) {
    case MINIX_OK:
        return VFS_OK;
    case MINIX_END:
        return VFS_END;
    case MINIX_PATH:
        return VFS_BAD_PATH;
    case MINIX_MISSING:
        return VFS_NOT_FOUND;
    case MINIX_NOT_DIRECTORY:
        return VFS_NOT_DIRECTORY;
    case MINIX_NOT_FILE:
        return VFS_NOT_FILE;
    case MINIX_IO:
    case MINIX_UNCLEAN:
        return VFS_IO;
    case MINIX_READ_ONLY:
        return VFS_READ_ONLY;
    case MINIX_NO_SPACE:
        return VFS_NO_SPACE;
    case MINIX_LIMIT:
        return VFS_FILE_LIMIT;
    case MINIX_EXISTS:
        return VFS_EXISTS;
    case MINIX_INVALID:
        return VFS_INVALID;
    case MINIX_BUSY:
        return VFS_BUSY;
    case MINIX_NOT_EMPTY:
        return VFS_NOT_EMPTY;
    case MINIX_TOO_MANY_LINKS:
        return VFS_TOO_MANY_LINKS;
    case MINIX_PERMISSION:
        return VFS_PERMISSION;
    case MINIX_LINK_LOOP:
        return VFS_LINK_LOOP;
    default:
        return VFS_CORRUPT;
    }
}

/**
 * @brief Find room to store an open description before changing any disk data.
 *
 * @param[in,out] volume Mounted volume.
 * @param[in] number Linked inode number, or zero for a file to create.
 * @return Reference entry to fill on success, or null if the limit is reached.
 */
static struct minix_reference *open_reference(struct minix_volume *volume, uint16_t number) {
    struct minix_reference *reference = find_reference(volume, number);

    if (reference == 0) {
        reference = find_reference(volume, 0);
    }
    return reference != 0 && reference->count != UINT16_MAX ? reference : 0;
}

/**
 * @brief Resolve a path and apply the creation, type and truncation flags.
 *
 * @param[in,out] context Mounted MINIX volume supplied by the VFS.
 * @param[in] cwd Working directory inode, or zero for the root.
 * @param[in] path Null-terminated pathname.
 * @param[in] flags VFS open flags.
 * @param[in] mode Access bits for a new inode.
 * @param[out] number Resolved inode number.
 * @return VFS_OK on success, or the translated filesystem error.
 */
static enum vfs_status open_minix_file(void *context, uint16_t cwd, const char *path, uint16_t flags,
                                      uint16_t mode, uint16_t *number)
{
    struct minix_volume *volume = context;
    struct minix_inode inode;
    struct minix_reference *reference;
    struct minix_path_buffer buffer;
    int exclusive = (flags & (VFS_CREATE | VFS_EXCLUSIVE)) == (VFS_CREATE | VFS_EXCLUSIVE);
    enum minix_status status;

    if (flags & (VFS_ACCESS | VFS_CREATE | VFS_TRUNCATE)) {
        status = writable(volume);
        if (status != MINIX_OK) {
            return vfs_status_from_minix(status);
        }
    }
    status =
        minix_resolve_path(volume, cwd, path, &inode, exclusive ? LOOKUP_FINAL : LOOKUP_FOLLOW, &buffer);
    if (status == MINIX_MISSING && (flags & VFS_CREATE) && buffer.leaf.text != 0) {
        if (buffer.leaf.text[buffer.leaf.length] != 0) {
            return VFS_NOT_DIRECTORY;
        }
        reference = open_reference(volume, 0);
        if (reference == 0) {
            return VFS_TABLE_FULL;
        }
        status =
            append_entry(volume, &inode, &buffer.leaf, MODE_REGULAR | (mode & 0777u), 0, 0, number);
        if (status == MINIX_OK) {
            reference->number = *number;
            reference->count = 1;
        }
        return vfs_status_from_minix(status);
    }
    if (status != MINIX_OK) {
        return vfs_status_from_minix(status);
    }
    if (exclusive) {
        return VFS_EXISTS;
    }
    if ((inode.mode & MODE_TYPE) == MODE_DIRECTORY) {
        if (flags & (VFS_ACCESS | VFS_CREATE | VFS_TRUNCATE | VFS_REGULAR)) {
            return VFS_NOT_FILE;
        }
    } else if (flags & VFS_DIRECTORY) {
        return VFS_NOT_DIRECTORY;
    } else if ((inode.mode & MODE_TYPE) != MODE_REGULAR) {
        return VFS_NOT_FILE;
    }
    reference = open_reference(volume, inode.number);
    if (reference == 0) {
        return VFS_TABLE_FULL;
    }
    if (flags & VFS_TRUNCATE) {
        status = truncate_file(volume, &inode);
        if (status != MINIX_OK) {
            return vfs_status_from_minix(status);
        }
    } else {
        volume->open_inode = inode;
    }
    *number = inode.number;
    reference->number = inode.number;
    ++reference->count;
    return VFS_OK;
}

/**
 * @brief Cache one inode per mount to avoid repeated metadata reads during
 * streaming.
 *
 * @param[in,out] volume Mounted volume and its caches.
 * @param[in] number Allocated inode number.
 * @return MINIX_OK on success, or the filesystem error that stopped the
 *     operation.
 */
static enum minix_status cache_inode(struct minix_volume *volume, uint16_t number)
{
    struct minix_inode *inode = &volume->open_inode;
    enum minix_status status = MINIX_OK;

    if (inode->number != number) {
        status = load_inode_record(volume, number, inode);
        if (status == MINIX_OK && inode->links == 0) {
            const struct minix_reference *reference = find_reference(volume, number);

            if (reference == 0 || !reference->unlinked) {
                status = MINIX_CORRUPT;
            }
        }
        if (status != MINIX_OK) {
            inode->number = 0;
        }
    }
    return status;
}

/**
 * @brief Read a contiguous span through the open-inode cache.
 *
 * @param[in,out] context Mounted MINIX volume supplied by the VFS.
 * @param[in] number Allocated inode number.
 * @param[in] position Byte offset in the file.
 * @param[out] data Borrowed bytes valid until the volume buffer is reused.
 * @param[out] count Length of the span in bytes.
 * @return VFS_OK, VFS_END at EOF, or a translated error.
 */
static enum vfs_status read_open_file(void *context, uint16_t number, uint32_t position,
                                    const uint8_t **data, uint16_t *count)
{
    struct minix_volume *volume = context;
    enum minix_status status = cache_inode(volume, number);

    if (status == MINIX_OK) {
        status = minix_read(volume, &volume->open_inode, position, data, count);
    }
    return vfs_status_from_minix(status);
}

/**
 * @brief Look up the size of an open inode.
 *
 * @param[in,out] context Mounted MINIX volume supplied by the VFS.
 * @param[in] number Allocated inode number.
 * @param[out] size File length in bytes.
 * @return VFS_OK on success, or the translated filesystem error.
 */
static enum vfs_status size_open_file(void *context, uint16_t number, uint32_t *size)
{
    struct minix_volume *volume = context;
    enum minix_status status = cache_inode(volume, number);

    if (status == MINIX_OK) {
        *size = volume->open_inode.size;
    }
    return vfs_status_from_minix(status);
}

/**
 * @brief Advance the file position only after validating an entire directory
 * entry.
 *
 * @param[in,out] context Mounted MINIX volume supplied by the VFS.
 * @param[in] number Allocated inode number.
 * @param[in,out] position Directory byte offset, advanced on success.
 * @param[out] entry Decoded entry.
 * @return VFS_OK, VFS_END after the final entry, or a translated error.
 */
static enum vfs_status next_open_file(void *context, uint16_t number, uint32_t *position,
                                     struct vfs_dirent *entry)
{
    struct minix_volume *volume = context;
    uint32_t next = *position;
    enum minix_status status = cache_inode(volume, number);

    if (status == MINIX_OK) {
        status = minix_next(volume, &volume->open_inode, &next, entry);
    }
    if (status == MINIX_OK || status == MINIX_END) {
        *position = next;
    }
    return vfs_status_from_minix(status);
}

/**
 * @brief Walk through parent inodes and assemble the directory path backwards.
 *
 * @param[in,out] context Mounted MINIX volume supplied by the VFS.
 * @param[in] cwd Working directory inode, or zero for the root.
 * @param[out] path Destination for the null-terminated absolute path.
 * @param[in] size Capacity of path in bytes.
 * @return VFS_OK on success, or the translated filesystem error.
 */
static enum vfs_status current_path(void *context, uint16_t cwd, char *path, uint16_t size)
{
    struct minix_volume *volume = context;
    struct minix_inode parent;
    struct vfs_dirent entry;
    char *start;
    uint16_t number, length;
    uint32_t position;
    enum minix_status status;

    if (size < 2) {
        return VFS_SHORT_BUFFER;
    }
    start = path + size - 1u;
    *start = 0;
    if (cwd == 0 || cwd == ROOT_INODE) {
        *--start = '/';
    } else {
        status = minix_load_inode(volume, cwd, &parent);
        if (status != MINIX_OK) {
            return vfs_status_from_minix(status);
        }
        do {
            status = minix_find_child(volume, &parent, "..", 2, &number, 0);
            if (status == MINIX_OK) {
                status = minix_load_inode(volume, number, &parent);
            }
            if (status != MINIX_OK) {
                return vfs_status_from_minix(status);
            }
            position = 0;
            do {
                status = minix_next(volume, &parent, &position, &entry);
                if (status != MINIX_OK) {
                    return status == MINIX_END ? VFS_NOT_FOUND : vfs_status_from_minix(status);
                }
            } while (entry.inode != cwd ||
                     (entry.name[0] == '.' && (entry.name[1] == 0 ||
                      (entry.name[1] == '.' && entry.name[2] == 0))));
            for (length = 0; entry.name[length] != 0; ++length) {
            }
            if ((uint16_t)(start - path) <= length) {
                return VFS_SHORT_BUFFER;
            }
            while (length != 0) {
                *--start = entry.name[--length];
            }
            *--start = '/';
            cwd = number;
        } while (cwd != ROOT_INODE);
    }
    while ((*path++ = *start++) != 0) {
    }
    return VFS_OK;
}

/**
 * @brief Replace the affected zones and advance the open file position after
 * commit.
 *
 * @param[in,out] context Mounted MINIX volume supplied by the VFS.
 * @param[in] number Allocated inode number.
 * @param[in,out] position Byte offset, advanced on success.
 * @param[in] append Nonzero to start at end of file.
 * @param[in] data Payload of count bytes.
 * @param[in] count Payload length in bytes.
 * @return VFS_OK on success, or the translated filesystem error.
 */
static enum vfs_status write_open_file(void *context, uint16_t number, uint32_t *position,
                                      uint16_t append, const uint8_t *data, uint16_t count)
{
    struct minix_volume *volume = context;
    struct minix_inode file;
    struct write_plan plan;
    uint32_t start;
    uint16_t bit = 0;
    enum minix_status status = writable(volume);

    if (status != MINIX_OK) {
        return vfs_status_from_minix(status);
    }
    status = cache_inode(volume, number);
    if (status != MINIX_OK) {
        return vfs_status_from_minix(status);
    }
    file = volume->open_inode;
    start = append ? file.size : *position;
    status = plan_write(volume, &file, start, count, &plan);
    if (status == MINIX_OK) {
        status = reserve_zones(volume, &plan.changes, &bit);
    }
    if (status != MINIX_OK) {
        return vfs_status_from_minix(status);
    }
    status = begin_update(volume);
    if (status == MINIX_OK) {
        status = save_write(volume, &file, &plan, data, count);
    }
    if (status == MINIX_OK) {
        status = save_inode(volume, &file, 0);
    }
    if (status == MINIX_OK) {
        status = release_zones(volume, &plan.changes);
    }
    if (status == MINIX_OK) {
        status = finish_update(volume);
    }
    if (status == MINIX_OK) {
        *position = start + count;
        volume->open_inode = file;
    }
    return vfs_status_from_minix(status);
}

/**
 * @brief Create a directory relative to the working directory.
 *
 * @param[in,out] context Mounted MINIX volume supplied by the VFS.
 * @param[in] cwd Working directory inode, or zero for the root.
 * @param[in] path Null-terminated pathname.
 * @param[in] mode Access bits for a new inode.
 * @return VFS_OK on success, or the translated filesystem error.
 */
static enum vfs_status make_directory(void *context, uint16_t cwd, const char *path, uint16_t mode)
{
    return vfs_status_from_minix(create_directory(context, cwd, path, mode));
}

/**
 * @brief Remove an empty directory through the VFS interface.
 *
 * @param[in,out] volume Mounted volume and its caches.
 * @param[in] cwd Working directory inode, or zero for the root.
 * @param[in] path Null-terminated pathname.
 * @param[in] in_use Callback that checks external inode references.
 * @param[in] context Context passed to the callback.
 * @return VFS_OK on success, or the translated filesystem error.
 */
static enum vfs_status delete_directory(void *volume, uint16_t cwd, const char *path,
                                        int (*in_use)(const void *context, uint16_t inode),
                                        const void *context)
{
    return vfs_status_from_minix(remove_directory(volume, cwd, path, in_use, context));
}

/**
 * @brief Copies the metadata shared with other filesystem drivers.
 *
 * @param[in] inode Decoded inode containing the zone pointers.
 * @param[out] metadata Destination for the decoded VFS attributes.
 */
static void inode_metadata(const struct minix_inode *inode, struct vfs_metadata *metadata)
{
    uint16_t type = inode->mode & MODE_TYPE;

    *metadata = (struct vfs_metadata){
        .size = inode->size,
        .modified = inode->modified,
        .inode = inode->number,
        .mode = inode->mode,
        .links = inode->links,
        .uid = inode->uid,
        .gid = inode->gid,
        .device = type == MODE_CHARACTER || type == MODE_BLOCK ? inode->zones[0] : 0,
    };
}

/**
 * @brief Copy attributes from the inode named by a path.
 *
 * @param[in,out] context Mounted MINIX volume supplied by the VFS.
 * @param[in] cwd Working directory inode, or zero for the root.
 * @param[in] path NUL-terminated pathname.
 * @param[out] metadata Destination for the decoded VFS attributes.
 * @param[in] follow Nonzero to follow the final symbolic link.
 * @return VFS_OK on success, or the translated filesystem error.
 */
static enum vfs_status path_metadata(void *context, uint16_t cwd, const char *path,
                                     struct vfs_metadata *metadata, int follow) {
    struct minix_inode inode;
    enum minix_status status =
        minix_lookup_path(context, cwd, path, &inode, follow ? LOOKUP_FOLLOW : LOOKUP_FINAL);

    if (status == MINIX_OK) {
        inode_metadata(&inode, metadata);
    }
    return vfs_status_from_minix(status);
}

/**
 * @brief Copy attributes for an open inode number.
 *
 * @param[in,out] context Mounted MINIX volume supplied by the VFS.
 * @param[in] number Allocated inode number.
 * @param[out] metadata Destination for the decoded VFS attributes.
 * @return VFS_OK on success, or the translated filesystem error.
 */
static enum vfs_status open_metadata(void *context, uint16_t number, struct vfs_metadata *metadata)
{
    struct minix_volume *volume = context;
    enum minix_status status = cache_inode(volume, number);

    if (status == MINIX_OK) {
        inode_metadata(&volume->open_inode, metadata);
    }
    return vfs_status_from_minix(status);
}

/**
 * @brief Close one description and reclaim an inode whose last name is gone.
 *
 * @param[in,out] context Mounted MINIX volume.
 * @param[in] number Inode held by the description.
 * @return VFS_OK on success, or the error that left the volume dirty.
 */
static enum vfs_status close_open_file(void *context, uint16_t number) {
    struct minix_volume *volume = context;
    struct minix_reference *reference = find_reference(volume, number);
    struct minix_inode detached;
    enum minix_status status;

    if (reference == 0) {
        return VFS_CORRUPT;
    }
    if (--reference->count != 0) {
        return VFS_OK;
    }
    if (!reference->unlinked) {
        reference->number = 0;
        return VFS_OK;
    }
    *reference = (struct minix_reference){0};
    status = writable(volume);
    if (status == MINIX_OK) {
        status = load_inode_record(volume, number, &detached);
        if (status == MINIX_OK && detached.links != 0) {
            status = MINIX_CORRUPT;
        }
    }
    if (status == MINIX_OK) {
        status = begin_update(volume);
    }
    if (status == MINIX_OK) {
        status = reclaim_inode(volume, &detached);
    }
    if (status == MINIX_OK) {
        --volume->orphans;
        status = finish_update(volume);
    } else {
        // The descriptor is gone. Leave the unfinished deletion for a disk check.
        volume->updating = 1;
    }
    return vfs_status_from_minix(status);
}

/**
 * @brief Remove one non-directory name through the VFS interface.
 *
 * @param[in,out] context Mounted MINIX volume.
 * @param[in] cwd Working directory inode, or zero for the volume root.
 * @param[in] path Null-terminated file pathname.
 * @return VFS_OK on success, or the translated filesystem error.
 */
static enum vfs_status delete_file(void *context, uint16_t cwd, const char *path) {
    return vfs_status_from_minix(remove_file(context, cwd, path));
}

/**
 * @brief Create a hard link through the VFS interface.
 *
 * @param[in,out] context Mounted MINIX volume.
 * @param[in] cwd Starting directory for relative paths.
 * @param[in] source Path to resolve.
 * @param[in] destination Path to create.
 * @return VFS_OK on success, or the translated filesystem error.
 */
static enum vfs_status add_link(void *context, uint16_t cwd, const char *source,
                                const char *destination) {
    return vfs_status_from_minix(create_link(context, cwd, source, destination));
}

/**
 * @brief Store a symbolic link's target before publishing its name.
 *
 * @param[in,out] context Mounted MINIX volume.
 * @param[in] cwd Working directory inode, or zero for the root.
 * @param[in] target NUL-terminated pathname to store.
 * @param[in] path NUL-terminated name for the new link.
 * @return VFS_OK on success, or a lookup or creation error.
 */
static enum vfs_status add_symbolic_link(void *context, uint16_t cwd, const char *target,
                                         const char *path) {
    struct minix_path_buffer buffer;
    struct minix_inode parent;
    uint16_t length = 0, number;
    enum minix_status status;

    if (*target == 0) {
        return VFS_NOT_FOUND;
    }
    while (target[length] != 0) {
        if (++length == MINIX_BLOCK_SIZE) {
            return VFS_BAD_PATH;
        }
    }
    status = minix_resolve_path(context, cwd, path, &parent, LOOKUP_PARENT, &buffer);
    if (status != MINIX_OK) {
        return vfs_status_from_minix(status);
    }
    if (buffer.leaf.length == 0 || minix_dot_name(buffer.leaf.text, buffer.leaf.length)) {
        return VFS_EXISTS;
    }
    if (buffer.leaf.text[buffer.leaf.length] != 0) {
        return VFS_NOT_DIRECTORY;
    }
    status = append_entry(context, &parent, &buffer.leaf, MODE_SYMLINK | 0777u,
                          (const uint8_t *)target, length + 1u, &number);
    return vfs_status_from_minix(status);
}

/**
 * @brief Borrow the final link's stored target from the volume buffer.
 *
 * @param[in,out] context Mounted MINIX volume.
 * @param[in] cwd Working directory inode, or zero for the root.
 * @param[in] path NUL-terminated symbolic link pathname.
 * @param[out] target Borrowed target valid until the next driver call.
 * @param[out] length Target length in bytes before its terminator.
 * @return VFS_OK on success, or a lookup or read error.
 */
static enum vfs_status read_symbolic_link(void *context, uint16_t cwd, const char *path,
                                          const uint8_t **target, uint16_t *length) {
    struct minix_volume *volume = context;
    struct minix_inode inode;
    enum minix_status status = minix_lookup_path(volume, cwd, path, &inode, LOOKUP_FINAL);

    if (status == MINIX_OK) {
        if ((inode.mode & MODE_TYPE) != MODE_SYMLINK) {
            return VFS_INVALID;
        }
        status = minix_load_link_text(volume, &inode, length);
    }
    if (status == MINIX_OK) {
        *target = volume->buffer;
    }
    return vfs_status_from_minix(status);
}

/**
 * @brief Move or replace a name through the mounted MINIX volume.
 *
 * @param[in,out] context Mounted MINIX volume.
 * @param[in] cwd Starting directory for relative pathnames.
 * @param[in] source NUL-terminated source pathname.
 * @param[in] destination NUL-terminated destination pathname.
 * @param[in] in_use Callback for checking open or working directories.
 * @param[in] check Opaque argument for the reference callback.
 * @return VFS_OK or a translated filesystem error.
 */
static enum vfs_status move_name(void *context, uint16_t cwd, const char *source,
                                 const char *destination,
                                 int (*in_use)(const void *context, uint16_t inode),
                                 const void *check) {
    return vfs_status_from_minix(rename_inode(context, cwd, source, destination, in_use, check));
}

const struct vfs_driver minix_vfs_driver = {
    .open = open_minix_file,
    .read = read_open_file,
    .size = size_open_file,
    .write = write_open_file,
    .next = next_open_file,
    .getcwd = current_path,
    .mkdir = make_directory,
    .rmdir = delete_directory,
    .path_info = path_metadata,
    .inode_info = open_metadata,
    .unlink = delete_file,
    .close = close_open_file,
    .link = add_link,
    .symlink = add_symbolic_link,
    .readlink = read_symbolic_link,
    .rename = move_name,
};
