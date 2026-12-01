#include "minix.h"

#define SECTOR_BYTES 512u
#define INODE_BYTES 32u
#define DIR_ENTRY_BYTES 32u
#define INODES_PER_BLOCK (MINIX_BLOCK_SIZE / INODE_BYTES)
#define BITS_PER_BLOCK (MINIX_BLOCK_SIZE * 8u)
#define DIRECT_ZONES 7u
#define ZONES_PER_BLOCK (MINIX_BLOCK_SIZE / 2u)
#define INODE_MAP_BLOCK 2u
#define ROOT_INODE 1u
#define MODE_TYPE 0170000u
#define MODE_DIRECTORY 0040000u
#define MODE_REGULAR 0100000u
#define MAX_FILE_SIZE ((7ul + 512ul + 512ul * 512ul) * MINIX_BLOCK_SIZE)

static uint16_t word_at(const uint8_t *bytes)
{
    return bytes[0] | ((uint16_t)bytes[1] << 8);
}

static uint32_t long_at(const uint8_t *bytes)
{
    return word_at(bytes) | ((uint32_t)word_at(bytes + 2) << 16);
}

/** Invalidate the cached block before issuing the first sector read. */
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
                              minix_sector_reader read_sector)
{
    const uint8_t *super = volume->buffer;
    uint16_t imap;
    uint16_t zmap;
    uint16_t inode_blocks;
    enum minix_status status;

    volume->device_blocks = sectors / 2u;
    volume->read_sector = read_sector;
    volume->cached = UINT16_MAX;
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

static enum minix_status check_bit(struct minix_volume *volume, uint16_t map,
                                  uint16_t index)
{
    enum minix_status status = load_block(volume, map + index / BITS_PER_BLOCK);

    if (status != MINIX_OK) {
        return status;
    }
    return volume->buffer[(index % BITS_PER_BLOCK) / 8u] & (1u << (index % 8u))
        ? MINIX_OK : MINIX_CORRUPT;
}

static enum minix_status load_inode(struct minix_volume *volume, uint16_t number,
                                   struct minix_inode *inode)
{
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
    --number;
    status = load_block(volume, volume->inode_table + number / INODES_PER_BLOCK);
    if (status != MINIX_OK) {
        return status;
    }
    bytes = volume->buffer + (number % INODES_PER_BLOCK) * INODE_BYTES;
    inode->mode = word_at(bytes);
    inode->size = long_at(bytes + 4);
    for (index = 0; index < 9; ++index) {
        inode->zones[index] = word_at(bytes + 14 + index * 2u);
    }
    return bytes[13] != 0 && inode->size <= volume->max_size ? MINIX_OK : MINIX_CORRUPT;
}

static enum minix_status load_zone(struct minix_volume *volume, uint16_t zone)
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
    status = load_zone(volume, table);
    if (status == MINIX_OK) {
        *zone = word_at(volume->buffer + index * 2u);
    }
    return status;
}

/**
 * Resolve a file block through direct or indirect zone pointers.
 * @param zone Receives zero for a sparse hole.
 */
static enum minix_status file_zone(struct minix_volume *volume,
                                   const struct minix_inode *inode,
                                   uint32_t index, uint16_t *zone)
{
    enum minix_status status;
    uint16_t table;

    if (index < DIRECT_ZONES) {
        *zone = inode->zones[(uint16_t)index];
        return MINIX_OK;
    }
    index -= DIRECT_ZONES;
    if (index < ZONES_PER_BLOCK) {
        return indirect(volume, inode->zones[7], (uint16_t)index, zone);
    }
    index -= ZONES_PER_BLOCK;
    status = indirect(volume, inode->zones[8], (uint16_t)(index / ZONES_PER_BLOCK), &table);
    return status == MINIX_OK
        ? indirect(volume, table, (uint16_t)(index % ZONES_PER_BLOCK), zone) : status;
}

/** A chunk ends at the block boundary or the end of the file. */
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
    status = file_zone(volume, inode, position / MINIX_BLOCK_SIZE, &zone);
    if (status != MINIX_OK) {
        return status;
    }
    if (zone != 0) {
        status = load_zone(volume, zone);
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
                             struct minix_dirent *entry)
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
    return check_bit(volume, INODE_MAP_BLOCK, entry->inode);
}

static enum minix_status child(struct minix_volume *volume, struct minix_inode *inode,
                               const char *name, uint16_t length)
{
    struct minix_dirent entry;
    uint32_t position = 0;
    uint16_t index;
    enum minix_status status;

    while ((status = minix_next(volume, inode, &position, &entry)) == MINIX_OK) {
        for (index = 0; index < length && name[index] == entry.name[index]; ++index) {
        }
        if (index == length && entry.name[index] == 0) {
            return load_inode(volume, entry.inode, inode);
        }
    }
    return status == MINIX_END ? MINIX_MISSING : status;
}

enum minix_status minix_lookup(struct minix_volume *volume, const char *path,
                               struct minix_inode *inode)
{
    const char *name;
    uint16_t length;
    enum minix_status status;

    if (*path != '/') {
        return MINIX_PATH;
    }
    status = load_inode(volume, ROOT_INODE, inode);
    if (status != MINIX_OK) {
        return status;
    }
    if ((inode->mode & MODE_TYPE) != MODE_DIRECTORY) {
        return MINIX_CORRUPT;
    }
    while (*path == '/') {
        do {
            ++path;
        } while (*path == '/');
        if (*path == 0) {
            return (inode->mode & MODE_TYPE) == MODE_DIRECTORY ? MINIX_OK : MINIX_NOT_DIRECTORY;
        }
        name = path;
        length = 0;
        while (*path != 0 && *path != '/') {
            if (++length > MINIX_NAME_MAX) {
                return MINIX_PATH;
            }
            ++path;
        }
        status = child(volume, inode, name, length);
        if (status != MINIX_OK) {
            return status;
        }
    }
    return MINIX_OK;
}
