/**
 * @file minix_disk.c
 * @brief Read MINIX disk records and commit replacement zones.
 */

#include "minix_disk.h"

/**
 * @brief Sector size expected by the MINIX device callbacks, in bytes.
 */
#define SECTOR_BYTES 512u

/**
 * @brief Size of a V1 disk inode, in bytes.
 */
#define INODE_BYTES 32u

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
 * @brief File blocks reachable through the direct and two indirect levels.
 */
#define MAX_FILE_BLOCKS                                                                            \
    (DIRECT_ZONES + ZONES_PER_BLOCK + (uint32_t)ZONES_PER_BLOCK * ZONES_PER_BLOCK)

/**
 * @brief Maximum byte length addressable by the supported zone layout.
 */
#define MAX_FILE_SIZE (MAX_FILE_BLOCKS * MINIX_BLOCK_SIZE)

/**
 * @brief Sentinel for a replacement pointer stored directly in the inode.
 */
#define INODE_PARENT UINT16_MAX

uint16_t minix_word_at(const uint8_t *bytes) {
    return bytes[0] | ((uint16_t)bytes[1] << 8);
}

/**
 * @brief Decode a little-endian 32-bit field.
 *
 * @param[in] bytes First byte of the little-endian field.
 * @return Unsigned value of the four bytes.
 */
static uint32_t long_at(const uint8_t *bytes) {
    return minix_word_at(bytes) | ((uint32_t)minix_word_at(bytes + 2) << 16);
}

/**
 * @brief Invalidate the cached block before issuing the first sector read.
 *
 * @param[in,out] volume Mounted volume and its caches.
 * @param[in] block Physical block number.
 * @return MINIX_OK when cached, MINIX_CORRUPT for an invalid block, or
 *     MINIX_IO on read failure.
 */
static enum minix_status load_block(struct minix_volume *volume, uint16_t block) {
    if (block >= volume->device_blocks) {
        return MINIX_CORRUPT;
    }
    if (block != volume->cached) {
        volume->cached = UINT16_MAX;
        if (!volume->read_sector(volume->device, block * 2u, volume->buffer) ||
            !volume->read_sector(volume->device, block * 2u + 1u, volume->buffer + SECTOR_BYTES)) {
            return MINIX_IO;
        }
        volume->cached = block;
    }
    return MINIX_OK;
}

enum minix_status minix_mount(struct minix_volume *volume, uint16_t sectors, void *device,
                              minix_sector_reader read_sector, minix_sector_writer write_sector) {
    const uint8_t *super = volume->buffer;
    uint16_t imap;
    uint16_t zmap;
    uint16_t inode_blocks;
    uint16_t slot;
    enum minix_status status;

    volume->device_blocks = sectors / 2u;
    volume->clock = 0;
    volume->device = device;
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
    if (minix_word_at(super + 16) != 0x138fu || minix_word_at(super + 10) != 0) {
        return MINIX_FORMAT;
    }

    volume->inode_count = minix_word_at(super);
    volume->zone_count = minix_word_at(super + 2);
    imap = minix_word_at(super + 4);
    zmap = minix_word_at(super + 6);
    volume->first_data = minix_word_at(super + 8);
    volume->max_size = long_at(super + 12);
    volume->state = minix_word_at(super + 18);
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

enum minix_status minix_check_bit(struct minix_volume *volume, uint16_t map, uint16_t index) {
    uint16_t block = map + index / BITS_PER_BLOCK;
    uint16_t sector = map * 2u + index / BITS_PER_SECTOR;

    if (block >= volume->device_blocks) {
        return MINIX_CORRUPT;
    }
    if (sector != volume->cached_bitmap_sector) {
        volume->cached_bitmap_sector = UINT16_MAX;
        if (!volume->read_sector(volume->device, sector, volume->bitmap)) {
            return MINIX_IO;
        }
        volume->cached_bitmap_sector = sector;
    }
    return volume->bitmap[(index % BITS_PER_SECTOR) / 8u] & (1u << (index % 8u)) ? MINIX_OK
                                                                                 : MINIX_CORRUPT;
}

enum minix_status minix_load_inode_record(struct minix_volume *volume, uint16_t number,
                                          struct minix_inode *inode) {
    const uint8_t *bytes;
    uint16_t index;
    enum minix_status status;

    if (number == 0 || number > volume->inode_count) {
        return MINIX_CORRUPT;
    }
    status = minix_check_bit(volume, INODE_MAP_BLOCK, number);
    if (status != MINIX_OK) {
        return status;
    }
    inode->number = number--;
    status = load_block(volume, volume->inode_table + number / INODES_PER_BLOCK);
    if (status != MINIX_OK) {
        return status;
    }
    bytes = volume->buffer + (number % INODES_PER_BLOCK) * INODE_BYTES;
    inode->mode = minix_word_at(bytes);
    inode->uid = minix_word_at(bytes + 2);
    inode->size = long_at(bytes + 4);
    inode->modified = long_at(bytes + 8);
    inode->gid = bytes[12];
    inode->links = bytes[13];
    for (index = 0; index < 9; ++index) {
        inode->zones[index] = minix_word_at(bytes + 14 + index * 2u);
    }
    return inode->size <= volume->max_size ? MINIX_OK : MINIX_CORRUPT;
}

enum minix_status minix_load_inode(struct minix_volume *volume, uint16_t number,
                                   struct minix_inode *inode) {
    enum minix_status status = minix_load_inode_record(volume, number, inode);

    return status == MINIX_OK && inode->links == 0 ? MINIX_CORRUPT : status;
}

enum minix_status minix_load_zone(struct minix_volume *volume, uint16_t zone) {
    enum minix_status status;

    if (zone < volume->first_data || zone >= volume->zone_count) {
        return MINIX_CORRUPT;
    }
    if (zone == volume->cached) {
        return MINIX_OK;
    }
    status = minix_check_bit(volume, volume->zone_map, zone - volume->first_data + 1u);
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
static enum minix_status minix_indirect(struct minix_volume *volume, uint16_t table, uint16_t index,
                                        uint16_t *zone) {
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
        *zone = minix_word_at(volume->buffer + index * 2u);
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
static uint16_t zone_path(uint32_t index, uint16_t slots[3]) {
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

enum minix_status minix_file_zone(struct minix_volume *volume, const struct minix_inode *inode,
                                  uint32_t index, uint16_t *zone) {
    uint16_t slots[3];
    uint16_t depth = zone_path(index, slots);
    uint16_t level;
    enum minix_status status;

    if (depth == 0) {
        return MINIX_CORRUPT;
    }
    *zone = inode->zones[slots[0]];
    for (level = 1; level < depth; ++level) {
        status = minix_indirect(volume, *zone, slots[level], zone);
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
static enum minix_status read_chunk(struct minix_volume *volume, const struct minix_inode *inode,
                                    uint32_t position, const uint8_t **data, uint16_t *count) {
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
                             uint32_t position, const uint8_t **data, uint16_t *count) {
    if ((inode->mode & MODE_TYPE) != MODE_REGULAR) {
        return MINIX_NOT_FILE;
    }
    return read_chunk(volume, inode, position, data, count);
}

enum minix_status minix_next(struct minix_volume *volume, const struct minix_inode *directory,
                             uint32_t *position, struct vfs_dirent *entry) {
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
        entry->inode = minix_word_at(bytes);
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
    return minix_check_bit(volume, INODE_MAP_BLOCK, entry->inode);
}

void minix_store_word(uint8_t *bytes, uint16_t value) {
    bytes[0] = (uint8_t)value;
    bytes[1] = (uint8_t)(value >> 8);
}

/**
 * @brief Encode a 32-bit field in disk byte order.
 *
 * @param[out] bytes Destination for four bytes.
 * @param[in] value Value to encode.
 */
static void store_long(uint8_t *bytes, uint32_t value) {
    minix_store_word(bytes, (uint16_t)value);
    minix_store_word(bytes + 2, (uint16_t)(value >> 16));
}

enum minix_status minix_flush_sector(struct minix_volume *volume, uint16_t block, uint16_t offset) {
    uint16_t in_block = offset / SECTOR_BYTES;
    uint16_t sector = block * 2u + in_block;

    if (sector == volume->cached_bitmap_sector) {
        volume->cached_bitmap_sector = UINT16_MAX;
    }
    if (!volume->write_sector(volume->device, sector, volume->buffer + in_block * SECTOR_BYTES)) {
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
static enum minix_status set_state(struct minix_volume *volume, uint16_t state) {
    enum minix_status status = load_block(volume, 1);

    volume->state = state & ~STATE_CLEAN;
    if (status == MINIX_OK) {
        minix_store_word(volume->buffer + 18, state);
        status = minix_flush_sector(volume, 1, 18);
    }
    if (status == MINIX_OK) {
        volume->state = state;
    }
    return status;
}

enum minix_status minix_begin_update(struct minix_volume *volume) {
    volume->open_inode.number = 0;
    volume->updating = 1;
    if (!volume->clock || volume->clock(&volume->update_time) != 0)
        volume->update_time = -1;
    if (volume->state & STATE_CLEAN) {
        return set_state(volume, volume->state & ~STATE_CLEAN);
    }
    return MINIX_OK;
}

enum minix_status minix_finish_update(struct minix_volume *volume) {
    enum minix_status status = MINIX_OK;

    if (volume->orphans == 0) {
        status = set_state(volume, volume->state | STATE_CLEAN);
    }
    if (status == MINIX_OK) {
        volume->updating = 0;
    }
    return status;
}

enum minix_status minix_free_bit(struct minix_volume *volume, uint16_t map, uint16_t first,
                                 uint16_t last, uint16_t *found) {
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

enum minix_status minix_change_bit(struct minix_volume *volume, uint16_t map, uint16_t index,
                                   uint16_t used) {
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
    return minix_flush_sector(volume, block, offset);
}

enum minix_status minix_mark_zone(struct minix_volume *volume, uint16_t zone, uint16_t used) {
    return minix_change_bit(volume, volume->zone_map, zone - volume->first_data + 1u, used);
}

enum minix_status minix_save_zone(struct minix_volume *volume, uint16_t zone) {
    enum minix_status status;

    volume->cached = UINT16_MAX;
    status = minix_flush_sector(volume, zone, 0);
    if (status == MINIX_OK) {
        status = minix_flush_sector(volume, zone, SECTOR_BYTES);
    }
    return status == MINIX_OK ? minix_mark_zone(volume, zone, 1) : status;
}

enum minix_status minix_save_inode(struct minix_volume *volume, const struct minix_inode *inode,
                                   uint16_t created) {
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
    minix_store_word(bytes, inode->mode);
    bytes[13] = inode->links;
    store_long(bytes + 4, inode->size);
    store_long(bytes + 8, inode->modified);
    for (index = 0; index < 9; ++index) {
        minix_store_word(bytes + 14 + index * 2u, inode->zones[index]);
    }
    return minix_flush_sector(volume, block, offset);
}

enum minix_status minix_write_data(struct minix_volume *volume, uint16_t target, uint16_t source,
                                   uint16_t valid, uint16_t offset, const uint8_t *data,
                                   uint16_t count) {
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
    return minix_save_zone(volume, target);
}

enum minix_status minix_plan_zone(struct minix_volume *volume, const struct minix_inode *inode,
                                  uint32_t block, struct zone_changes *changes, uint16_t *leaf) {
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
            status = minix_indirect(volume, changes->entries[parent].source, entry->slot,
                                    &entry->source);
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

enum minix_status minix_reserve_zones(struct minix_volume *volume, struct zone_changes *changes,
                                      uint16_t *bit) {
    uint16_t index;
    enum minix_status status;

    for (index = 0; index < changes->count; ++index) {
        status = minix_free_bit(volume, volume->zone_map, *bit + 1u,
                                volume->zone_count - volume->first_data, bit);
        if (status != MINIX_OK) {
            return status;
        }
        changes->entries[index].target = volume->first_data + *bit - 1u;
    }
    return MINIX_OK;
}

enum minix_status minix_publish_zones(struct minix_volume *volume, struct minix_inode *inode,
                                      const struct zone_changes *changes) {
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
                    minix_store_word(volume->buffer + link->slot * 2u, link->target);
                }
            }
            status = minix_save_zone(volume, entry->target);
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

enum minix_status minix_release_zones(struct minix_volume *volume,
                                      const struct zone_changes *changes) {
    uint16_t index;
    enum minix_status status;

    for (index = 0; index < changes->count; ++index) {
        if (changes->entries[index].source != 0) {
            status = minix_mark_zone(volume, changes->entries[index].source, 0);
            if (status != MINIX_OK) {
                return status;
            }
        }
    }
    return MINIX_OK;
}
