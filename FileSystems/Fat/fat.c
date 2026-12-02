/**
 * @file fat.c
 * @brief Read FAT geometry, follow cluster chains and traverse directories.
 */
#include "fat_internal.h"

/** @brief Cursor through the fixed root or one subdirectory cluster chain. */
struct fat_cursor {
    uint32_t sector;
    uint32_t cluster;
    uint32_t clusters_left;
    uint16_t remaining;
    uint16_t offset;
    uint8_t sector_in_cluster;
};

/** @brief Decode the little-endian word at bytes. */
static uint16_t le16(const uint8_t *bytes) {
    return (uint16_t)bytes[0] | (uint16_t)bytes[1] << 8;
}

/** @brief Decode the little-endian double word at bytes. */
static uint32_t le32(const uint8_t *bytes) {
    return (uint32_t)le16(bytes) | (uint32_t)le16(bytes + 2) << 16;
}

/** @brief Scale a long count down using only single-bit 80286 shifts. */
static uint32_t shift_right(uint32_t value, uint8_t bits) {
    while (bits--)
        value >>= 1;
    return value;
}

/** @brief Read one volume-relative sector after checking the declared range. */
enum fat_status fat_read_sector(struct fat_volume *volume, uint32_t sector, uint8_t *bytes) {
    if (sector >= volume->sectors)
        return FAT_CORRUPT;
    return volume->read(volume->context, volume->first + sector, bytes) ? FAT_IO : FAT_OK;
}

/**
 * @brief Find and bound the selected primary partition within the device.
 *
 * @param[in,out] volume Volume initialized to the entire device extent.
 * @param[in] slot Primary MBR slot from 1 to 4.
 * @return FAT_OK, an unsupported partition type, or a format or media error.
 */
static enum fat_status mount_partition(struct fat_volume *volume, uint8_t slot) {
    const uint8_t *entry;
    uint32_t start, length;
    enum fat_status status = fat_read_sector(volume, 0, volume->bytes);

    if (status != FAT_OK)
        return status;
    if (le16(volume->bytes + 510) != 0xaa55u)
        return FAT_CORRUPT;
    entry = volume->bytes + 446 + (slot - 1u) * 16u;
    switch (entry[4]) {
        case 0x01:
        case 0x04:
        case 0x06:
        case 0x0b:
        case 0x0c:
        case 0x0e:
            break;
        default:
            return FAT_UNSUPPORTED;
    }
    start = le32(entry + 8);
    length = le32(entry + 12);
    if (!start || start >= volume->sectors || !length || length > volume->sectors - start)
        return FAT_CORRUPT;
    for (uint8_t index = 1; index <= 4; ++index) {
        uint32_t other, count;
        if (index == slot)
            continue;
        entry = volume->bytes + 446 + (index - 1u) * 16u;
        if (!entry[4])
            continue;
        other = le32(entry + 8);
        count = le32(entry + 12);
        if (count && other < start + length && (other >= start || count > start - other))
            volume->overlapping = 1;
    }
    volume->first = start;
    volume->sectors = length;
    return FAT_OK;
}

/**
 * @brief Check that a cluster number is within the declared data region.
 *
 * @param[in] volume Mounted geometry.
 * @param[in] cluster Cluster number to check.
 * @return Nonzero if the number indexes a data cluster.
 */
static int data_cluster(const struct fat_volume *volume, uint32_t cluster) {
    return cluster >= 2u && cluster - 2u < volume->clusters;
}

/**
 * @brief Validate the BPB and locate the active FAT and data areas.
 *
 * @param[in,out] volume Partition extent and volume geometry. Its sector buffer holds the BPB.
 * @return FAT_OK, FAT_CORRUPT for inconsistent geometry, or FAT_UNSUPPORTED for unknown formats.
 */
static enum fat_status read_geometry(struct fat_volume *volume) {
    const uint8_t *bpb = volume->bytes;
    uint32_t total = le16(bpb + 19);
    uint32_t last_table, fixed_root, required;
    uint16_t cluster_sectors = bpb[13], flags;

    if (le16(bpb + 510) != 0xaa55u)
        return FAT_CORRUPT;
    if (le16(bpb + 11) != FAT_SECTOR_BYTES)
        return FAT_UNSUPPORTED;
    volume->table = le16(bpb + 14);
    volume->copies = bpb[16];
    volume->root_entries = le16(bpb + 17);
    if (!total)
        total = le32(bpb + 32);
    volume->table_sectors = le16(bpb + 22);
    if (!volume->table_sectors)
        volume->table_sectors = le32(bpb + 36);
    if (!cluster_sectors || (cluster_sectors & (cluster_sectors - 1u)) != 0 || !volume->table ||
        !volume->table_sectors || !volume->copies || total > volume->sectors ||
        volume->table >= total || (bpb[21] != 0xf0 && bpb[21] < 0xf8))
        return FAT_CORRUPT;

    volume->shift = 0;
    while ((cluster_sectors >>= 1) != 0)
        ++volume->shift;
    last_table = volume->table;
    for (unsigned i = 0; i < volume->copies; ++i) {
        if (volume->table_sectors >= total - last_table)
            return FAT_CORRUPT;
        last_table += volume->table_sectors;
    }
    fixed_root = ((uint32_t)volume->root_entries + 15u) >> 4;
    if (fixed_root >= total - last_table)
        return FAT_CORRUPT;
    volume->root = last_table;
    volume->data = last_table + fixed_root;
    volume->clusters = shift_right(total - volume->data, volume->shift);
    if (!volume->clusters || volume->clusters > 0x0fffffeeu)
        return FAT_CORRUPT;
    volume->format = volume->clusters < 4085u ? FAT12 : volume->clusters < 65525ul ? FAT16 : FAT32;
    volume->root_cluster = 0;
    if (volume->format == FAT32) {
        if (fixed_root || le16(bpb + 19) || le16(bpb + 22))
            return FAT_CORRUPT;
        if (le16(bpb + 42))
            return FAT_UNSUPPORTED;
        flags = le16(bpb + 40);
        if (flags & 0x80u) {
            unsigned active = flags & 0x0fu;
            if (active >= volume->copies)
                return FAT_CORRUPT;
            while (active--)
                volume->table += volume->table_sectors;
        }
        volume->root_cluster = le32(bpb + 44);
        if (!data_cluster(volume, volume->root_cluster))
            return FAT_CORRUPT;
    } else if (!fixed_root || !le16(bpb + 22)) {
        return FAT_CORRUPT;
    }
    required = fat_link_offset(volume, volume->clusters + 1u) + (volume->format == FAT32 ? 4u : 2u);
    if ((required + FAT_SECTOR_BYTES - 1u) >> 9 > volume->table_sectors)
        return FAT_CORRUPT;
    volume->sectors = total;
    return FAT_OK;
}

/**
 * @brief Validate the reserved entries at the beginning of the active FAT.
 *
 * @param[in] volume Mounted geometry and the first active FAT sector in fat_bytes.
 * @param[in] media Media descriptor from the boot sector.
 * @return Nonzero if the reserved entries agree with the format and media.
 */
static int valid_table_header(const struct fat_volume *volume, uint8_t media) {
    const uint8_t *bytes = volume->fat_bytes;
    if (volume->format == FAT32)
        return (le32(bytes) & 0x0ffffffful) == (0x0fffff00ul | media) &&
               (le32(bytes + 4) & 0x03fffffful) == 0x03fffffful;
    if (bytes[0] != media)
        return 0;
    if (volume->format == FAT16)
        return bytes[1] == 0xffu && (le16(bytes + 2) & 0x3fffu) == 0x3fffu;
    return (bytes[1] & 0x0fu) == 0x0fu && (le16(bytes + 1) >> 4) >= 0xff8u;
}

enum fat_status fat_mount(struct fat_volume *volume, fat_reader read, void *context,
                          uint32_t sectors, uint8_t partition) {
    enum fat_status status;
    if (!sectors || partition > 4)
        return FAT_UNSUPPORTED;
    volume->read = read;
    volume->context = context;
    volume->first = 0;
    volume->sectors = sectors;
    volume->overlapping = 0;
    volume->cached_table = 0;
    if (partition) {
        status = mount_partition(volume, partition);
        if (status != FAT_OK)
            return status;
    }
    status = fat_read_sector(volume, 0, volume->bytes);
    if (status == FAT_OK)
        status = read_geometry(volume);
    if (status != FAT_OK)
        return status;

    status = fat_read_sector(volume, volume->table, volume->fat_bytes);
    if (status != FAT_OK)
        return status;
    if (!valid_table_header(volume, volume->bytes[21]))
        return FAT_CORRUPT;
    volume->cached_table = volume->table;
    return FAT_OK;
}

/** @brief Read one byte from the active FAT, including across a sector boundary. */
static enum fat_status table_byte(struct fat_volume *volume, uint32_t offset, uint8_t *value) {
    uint32_t sector = volume->table + (offset >> 9);
    if (sector != volume->cached_table) {
        enum fat_status status;
        volume->cached_table = 0;
        status = fat_read_sector(volume, sector, volume->fat_bytes);
        if (status != FAT_OK)
            return status;
        volume->cached_table = sector;
    }
    *value = volume->fat_bytes[(uint16_t)offset & (FAT_SECTOR_BYTES - 1u)];
    return FAT_OK;
}

uint32_t fat_link_offset(const struct fat_volume *volume, uint32_t cluster) {
    if (volume->format == FAT32)
        return cluster << 2;
    return cluster + (volume->format == FAT16 ? cluster : cluster >> 1);
}

enum fat_status fat_link_value(struct fat_volume *volume, uint32_t cluster, uint32_t *value) {
    uint32_t offset;
    uint8_t bytes[4];
    unsigned width = volume->format == FAT32 ? 4u : 2u;
    enum fat_status status;

    if (!data_cluster(volume, cluster))
        return FAT_CORRUPT;
    offset = fat_link_offset(volume, cluster);
    for (unsigned i = 0; i < width; ++i) {
        status = table_byte(volume, offset + i, &bytes[i]);
        if (status != FAT_OK)
            return status;
    }
    if (volume->format == FAT32) {
        *value = le32(bytes) & 0x0ffffffful;
    } else {
        uint16_t link = le16(bytes);
        if (volume->format == FAT12)
            link = (cluster & 1u) ? link >> 4 : link & 0xfffu;
        *value = link;
    }
    return FAT_OK;
}

/**
 * @brief Follow an allocated link and reject reserved or unallocated values.
 *
 * @param[in,out] volume Mounted geometry and FAT cache.
 * @param[in] cluster Current cluster number.
 * @param[out] next Following data cluster, or zero at the end of the chain.
 * @return FAT_OK, FAT_CORRUPT for an invalid link, or a media error.
 */
static enum fat_status next_cluster(struct fat_volume *volume, uint32_t cluster, uint32_t *next) {
    static const uint32_t end[] = {0xff8u, 0xfff8u, 0x0ffffff8ul};
    uint32_t link;
    enum fat_status status;
    if (cluster >= end[volume->format] - 8u)
        return FAT_CORRUPT;
    status = fat_link_value(volume, cluster, &link);
    if (status != FAT_OK)
        return status;
    if (link >= end[volume->format])
        link = 0;
    else if (link >= end[volume->format] - 8u || !data_cluster(volume, link))
        return FAT_CORRUPT;
    *next = link;
    return FAT_OK;
}

/**
 * @brief Count a chain and reject cycles or chains longer than the caller permits.
 *
 * @param[in,out] volume Mounted geometry and FAT cache.
 * @param[in] cluster First data cluster, or zero for an empty file.
 * @param[in] limit Maximum number of links to accept.
 * @param[out] length Number of data clusters before the end marker on success.
 * @return FAT_OK, FAT_CORRUPT for a broken chain, or a media error.
 */
static enum fat_status chain_length(struct fat_volume *volume, uint32_t cluster, uint32_t limit,
                                    uint32_t *length) {
    uint32_t count = 0, checkpoint = cluster, period = 1, check_at = 1;
    while (cluster) {
        enum fat_status status;
        if (count == limit)
            return FAT_CORRUPT;
        ++count;
        status = next_cluster(volume, cluster, &cluster);
        if (status != FAT_OK)
            return status;
        if (cluster && cluster == checkpoint)
            return FAT_CORRUPT;
        // Move the cycle checkpoint at exponentially growing intervals.
        if (count == check_at) {
            checkpoint = cluster;
            period <<= 1;
            check_at += period;
        }
    }
    *length = count;
    return FAT_OK;
}

uint32_t fat_clusters_for(const struct fat_volume *volume, uint32_t size) {
    return size ? shift_right(size - 1u, 9u + volume->shift) + 1u : 0;
}

/** @brief Convert a validated data cluster to its first relative sector. */
uint32_t fat_cluster_sector(const struct fat_volume *volume, uint32_t cluster) {
    uint32_t offset = cluster - 2u;
    uint8_t bits = volume->shift;
    while (bits--)
        offset <<= 1;
    return volume->data + offset;
}

/** @brief Fold ASCII case without changing bytes from the OEM character set. */
static uint8_t fold(uint8_t c) {
    return c >= 'a' && c <= 'z' ? c - ('a' - 'A') : c;
}

/** @brief Step to another directory sector or return the end of its chain. */
static enum fat_status advance_dir(struct fat_volume *volume, struct fat_cursor *cursor) {
    if (!cursor->cluster || ++cursor->sector_in_cluster < (1u << volume->shift)) {
        ++cursor->sector;
    } else {
        enum fat_status status = next_cluster(volume, cursor->cluster, &cursor->cluster);
        if (status != FAT_OK)
            return status;
        if (--cursor->clusters_left == 0)
            return cursor->cluster ? FAT_CORRUPT : FAT_END;
        if (!cursor->cluster)
            return FAT_CORRUPT;
        cursor->sector = fat_cluster_sector(volume, cursor->cluster);
        cursor->sector_in_cluster = 0;
    }
    cursor->offset = 0;
    return FAT_OK;
}

/**
 * @brief Borrow the next raw directory record, including deleted and end markers.
 *
 * The record lives in the directory buffer until the next sector read.
 */
static enum fat_status raw_entry(struct fat_volume *volume, struct fat_cursor *cursor,
                                 const uint8_t **record) {
    enum fat_status status;

    if (!cursor->cluster && !cursor->remaining)
        return FAT_END;
    if (cursor->offset == FAT_SECTOR_BYTES) {
        status = advance_dir(volume, cursor);
        if (status != FAT_OK)
            return status;
    }
    if (!cursor->offset) {
        status = fat_read_sector(volume, cursor->sector, volume->bytes);
        if (status != FAT_OK)
            return status;
    }
    *record = volume->bytes + cursor->offset;
    cursor->offset += 32;
    if (!cursor->cluster)
        --cursor->remaining;
    return FAT_OK;
}

/**
 * @brief Read the next live entry, with a long name when its records validate.
 *
 * @param[in,out] volume Mounted geometry and sector buffers.
 * @param[in,out] cursor Directory position advanced past the returned record.
 * @param[out] entry Decoded entry on success.
 * @return FAT_OK, FAT_END or a media or metadata error.
 */
static enum fat_status next_entry(struct fat_volume *volume, struct fat_cursor *cursor,
                                  struct fat_entry *entry) {
    const uint8_t *raw;
    struct fat_long_name long_name;
    enum fat_status status;

    long_name.count = 0;
    while ((status = raw_entry(volume, cursor, &raw)) == FAT_OK) {
        if (!raw[0])
            return FAT_END;
        if (raw[0] != 0xe5 && raw[11] == 0x0f) {
            fat_collect_name(&long_name, raw);
            continue;
        }
        if (raw[0] == 0xe5 || (raw[11] & 0x08)) {
            long_name.count = 0;
            continue;
        }

        entry->size = le32(raw + 28);
        entry->cluster = le16(raw + 26);
        if (volume->format == FAT32)
            entry->cluster |= (uint32_t)le16(raw + 20) << 16;
        entry->directory = (raw[11] & 0x10) != 0;
        fat_decode_short_name(raw, entry->name);
        fat_decode_long_name(&long_name, raw, entry->long_name);
        return FAT_OK;
    }
    return status;
}

/**
 * @brief Initialize an iterator after validating any cluster-backed directory chain.
 *
 * @param[in,out] volume Mounted geometry and FAT cache.
 * @param[in] entry Directory to open.
 * @param[out] cursor Initialized iterator on success.
 * @return FAT_OK, FAT_NOT_DIRECTORY, or a format or media error.
 */
static enum fat_status open_dir(struct fat_volume *volume, const struct fat_entry *entry,
                                struct fat_cursor *cursor) {
    enum fat_status status;
    if (!entry->directory)
        return FAT_NOT_DIRECTORY;
    cursor->cluster = entry->cluster;
    cursor->offset = 0;
    cursor->sector_in_cluster = 0;
    cursor->remaining = volume->root_entries;
    if (!entry->cluster) {
        if (volume->format == FAT32)
            return FAT_CORRUPT;
        cursor->sector = volume->root;
        return FAT_OK;
    }
    status = chain_length(volume, entry->cluster, volume->clusters, &cursor->clusters_left);
    if (status == FAT_OK)
        cursor->sector = fat_cluster_sector(volume, entry->cluster);
    return status;
}

/** @brief Compare two packed names without applying display-case flags. */
static int packed_name_matches(const uint8_t *raw, const uint8_t *name) {
    unsigned i;
    for (i = 0; i < 11u && fold(raw[i]) == name[i]; ++i) {
    }
    return i == 11u;
}

enum fat_status fat_find_slot(struct fat_volume *volume, const struct fat_entry *directory,
                              const uint8_t name[11], struct fat_slot *slot) {
    struct fat_cursor cursor;
    const uint8_t *raw;
    uint32_t tail = 0;
    enum fat_status status = open_dir(volume, directory, &cursor);

    if (status != FAT_OK)
        return status;
    *slot = (struct fat_slot){0};
    for (;;) {
        struct fat_location here;
        status = raw_entry(volume, &cursor, &raw);
        if (status != FAT_OK)
            break;
        tail = cursor.cluster;
        here = (struct fat_location){cursor.sector, cursor.offset - 32u};
        if (!raw[0]) {
            if (slot->entry.sector)
                return FAT_OK;
            slot->entry = here;
            status = raw_entry(volume, &cursor, &raw);
            if (status == FAT_OK)
                slot->end = (struct fat_location){cursor.sector, cursor.offset - 32u};
            return status == FAT_END ? FAT_OK : status;
        }
        if (raw[0] == 0xe5) {
            if (!slot->entry.sector)
                slot->entry = here;
        } else if (!(raw[11] & 0x08) && packed_name_matches(raw, name)) {
            return FAT_EXISTS;
        }
    }
    if (status != FAT_END)
        return status;
    if (!slot->entry.sector) {
        if (!tail)
            return FAT_FULL;
        slot->tail = tail;
    }
    return FAT_OK;
}

/** @brief Match one component against a decoded name, folding ASCII case. */
static int name_matches(const char *name, const char *start, const char *end) {
    while (start != end && *name && fold((uint8_t)*name) == fold((uint8_t)*start)) {
        ++start;
        ++name;
    }
    return start == end && !*name;
}

/** @brief Check whether a decoded entry is the current or parent directory. */
static int dot_entry(const struct fat_entry *entry) {
    return entry->name[0] == '.' && (!entry->name[1] || (entry->name[1] == '.' && !entry->name[2]));
}

enum fat_status fat_lookup(struct fat_volume *volume, const char *path, struct fat_entry *entry) {
    if (*path != '/')
        return FAT_BAD_PATH;
    entry->cluster = volume->root_cluster;
    entry->size = 0;
    entry->directory = 1;
    entry->name[0] = '/';
    entry->name[1] = 0;
    entry->long_name[0] = 0;
    while (*path == '/') {
        struct fat_cursor cursor;
        const char *start;
        enum fat_status status;

        if (!entry->directory)
            return FAT_NOT_DIRECTORY;
        do {
            ++path;
        } while (*path == '/');
        if (!*path)
            return FAT_OK;
        start = path;
        while (*path && *path != '/') {
            if ((uint8_t)*path < ' ' || path - start == FAT_LONG_NAME_BYTES - 1u)
                return FAT_BAD_PATH;
            ++path;
        }
        if (path == start + 1 && *start == '.')
            continue;
        if (entry->cluster == volume->root_cluster && path == start + 2 && start[0] == '.' &&
            start[1] == '.')
            continue;

        status = open_dir(volume, entry, &cursor);
        if (status != FAT_OK)
            return status;
        do {
            status = next_entry(volume, &cursor, entry);
        } while (status == FAT_OK && !name_matches(entry->name, start, path) &&
                 !name_matches(entry->long_name, start, path));
        if (status != FAT_OK)
            return status == FAT_END ? FAT_NOT_FOUND : status;
        if (entry->directory && !entry->cluster) {
            if (!dot_entry(entry))
                return FAT_CORRUPT;
            entry->cluster = volume->root_cluster;
        }
    }
    return FAT_OK;
}

enum fat_status fat_list(struct fat_volume *volume, const struct fat_entry *directory,
                         fat_visitor visit, void *context) {
    struct fat_cursor cursor;
    struct fat_entry entry;
    enum fat_status status = open_dir(volume, directory, &cursor);

    if (status != FAT_OK)
        return status;
    while ((status = next_entry(volume, &cursor, &entry)) == FAT_OK) {
        if (!dot_entry(&entry)) {
            status = visit(context, &entry);
            if (status != FAT_OK)
                return status;
        }
    }
    return status == FAT_END ? FAT_OK : status;
}

enum fat_status fat_copy(struct fat_volume *volume, const struct fat_entry *file, fat_sink sink,
                         void *context) {
    uint32_t bytes = file->size, required;
    uint32_t cluster = file->cluster, length;
    enum fat_status status;

    if (file->directory)
        return FAT_NOT_FILE;
    required = fat_clusters_for(volume, bytes);
    if (required > volume->clusters)
        return FAT_CORRUPT;
    status = chain_length(volume, cluster, required, &length);
    if (status != FAT_OK)
        return status;
    if (length != required)
        return FAT_CORRUPT;

    while (bytes) {
        uint32_t sector = fat_cluster_sector(volume, cluster);
        uint16_t within;
        for (within = 0; within < (1u << volume->shift) && bytes; ++within) {
            uint16_t count = bytes < FAT_SECTOR_BYTES ? (uint16_t)bytes : FAT_SECTOR_BYTES;
            status = fat_read_sector(volume, sector + within, volume->bytes);
            if (status != FAT_OK)
                return status;
            status = sink(context, volume->bytes, count);
            if (status != FAT_OK)
                return status;
            bytes -= count;
        }
        if (bytes) {
            status = next_cluster(volume, cluster, &cluster);
            if (status != FAT_OK)
                return status;
            if (!cluster)
                return FAT_CORRUPT;
        }
    }
    return FAT_OK;
}
