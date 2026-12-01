/**
 * @file fat.c
 * @brief Read FAT12/16 geometry, cluster chains and short-name directories.
 */
#include "fat_internal.h"

/** @brief Cursor through the fixed root or one subdirectory cluster chain. */
struct fat_cursor {
    uint32_t sector;
    uint16_t cluster;
    uint16_t clusters_left;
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

/** @brief Find and bound the selected primary partition within the device. */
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

enum fat_status fat_mount(struct fat_volume *volume, fat_reader read, void *context,
                          uint32_t sectors, uint8_t partition) {
    const uint8_t *bpb = volume->bytes;
    uint32_t clusters, total, required;
    uint16_t cluster_sectors;
    uint8_t media;
    enum fat_status status;

    if (!sectors || partition > 4)
        return FAT_UNSUPPORTED;
    volume->read = read;
    volume->context = context;
    volume->first = 0;
    volume->sectors = sectors;
    volume->overlapping = 0;
    if (partition) {
        status = mount_partition(volume, partition);
        if (status != FAT_OK)
            return status;
    }
    status = fat_read_sector(volume, 0, volume->bytes);
    if (status != FAT_OK)
        return status;
    if (le16(bpb + 510) != 0xaa55u)
        return FAT_CORRUPT;
    if (le16(bpb + 11) != FAT_SECTOR_BYTES)
        return FAT_UNSUPPORTED;
    cluster_sectors = bpb[13];
    volume->table = le16(bpb + 14);
    volume->copies = bpb[16];
    volume->root_entries = le16(bpb + 17);
    total = le16(bpb + 19);
    if (!total)
        total = le32(bpb + 32);
    media = bpb[21];
    volume->table_sectors = le16(bpb + 22);
    if (!volume->table_sectors || !volume->root_entries)
        return FAT_UNSUPPORTED;
    if (!cluster_sectors || (cluster_sectors & (cluster_sectors - 1u)) != 0 || !volume->table ||
        !volume->copies || total > volume->sectors || (media != 0xf0 && media < 0xf8))
        return FAT_CORRUPT;

    volume->shift = 0;
    while ((cluster_sectors >>= 1) != 0)
        ++volume->shift;
    volume->root = volume->table + (uint32_t)volume->copies * volume->table_sectors;
    volume->data = volume->root + (((uint32_t)volume->root_entries + 15u) >> 4);
    if (volume->data >= total)
        return FAT_CORRUPT;
    clusters = shift_right(total - volume->data, volume->shift);
    if (!clusters || clusters >= 65525ul)
        return FAT_UNSUPPORTED;
    volume->clusters = (uint16_t)clusters;
    volume->fat16 = clusters >= 4085ul;
    required = clusters + 2u;
    required += volume->fat16 ? required : (required + 1u) >> 1;
    if (required > (uint32_t)volume->table_sectors << 9)
        return FAT_CORRUPT;

    volume->sectors = total;
    status = fat_read_sector(volume, volume->table, volume->fat_bytes);
    if (status != FAT_OK)
        return status;
    if (volume->fat_bytes[0] != media || (volume->fat_bytes[1] & 0x0fu) != 0x0fu ||
        (volume->fat16
             ? volume->fat_bytes[1] != 0xff || (le16(volume->fat_bytes + 2) & 0x3fffu) != 0x3fffu
             : (le16(volume->fat_bytes + 1) >> 4) < 0xff8u))
        return FAT_CORRUPT;
    volume->cached_table = volume->table;
    return FAT_OK;
}

/** @brief Check that a link names a data cluster within the declared volume. */
static int data_cluster(const struct fat_volume *volume, uint16_t cluster) {
    return cluster >= 2 && cluster - 2u < volume->clusters;
}

/** @brief Read one byte from the first FAT, including across a sector boundary. */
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

uint32_t fat_link_offset(const struct fat_volume *volume, uint16_t cluster) {
    return (uint32_t)cluster + (volume->fat16 ? cluster : cluster >> 1);
}

enum fat_status fat_link_value(struct fat_volume *volume, uint16_t cluster, uint16_t *value) {
    uint32_t offset;
    uint16_t link;
    uint8_t lo, hi;
    enum fat_status status;

    if (!data_cluster(volume, cluster))
        return FAT_CORRUPT;
    offset = fat_link_offset(volume, cluster);
    status = table_byte(volume, offset, &lo);
    if (status == FAT_OK)
        status = table_byte(volume, offset + 1u, &hi);
    if (status != FAT_OK)
        return status;
    link = (uint16_t)lo | (uint16_t)hi << 8;
    if (!volume->fat16)
        link = (cluster & 1u) ? link >> 4 : link & 0xfffu;
    *value = link;
    return FAT_OK;
}

/** @brief Follow an allocated link. Return cluster zero for the end marker. */
static enum fat_status next_cluster(struct fat_volume *volume, uint16_t cluster, uint16_t *next) {
    uint16_t link;
    enum fat_status status = fat_link_value(volume, cluster, &link);
    if (status != FAT_OK)
        return status;
    if (link >= (volume->fat16 ? 0xfff8u : 0xff8u))
        link = 0;
    else if (!data_cluster(volume, link))
        return FAT_CORRUPT;
    *next = link;
    return FAT_OK;
}

/** @brief Prove the chain ends, within the number of clusters on the volume. */
static enum fat_status chain_length(struct fat_volume *volume, uint16_t cluster, uint16_t limit,
                                    uint16_t *length) {
    uint16_t count = 0;
    while (cluster) {
        enum fat_status status;
        if (count == limit)
            return FAT_CORRUPT;
        ++count;
        status = next_cluster(volume, cluster, &cluster);
        if (status != FAT_OK)
            return status;
    }
    *length = count;
    return FAT_OK;
}

uint32_t fat_clusters_for(const struct fat_volume *volume, uint32_t size) {
    return size ? shift_right(size - 1u, 9u + volume->shift) + 1u : 0;
}

/** @brief Convert a validated data cluster to its first relative sector. */
uint32_t fat_cluster_sector(const struct fat_volume *volume, uint16_t cluster) {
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

/** @brief Decode a short name and its optional lowercase display flags. */
static void decode_name(char *name, const uint8_t *raw) {
    uint16_t cursor, part;
    for (part = 0; part < 2; ++part) {
        uint16_t limit = part ? 11u : 8u;
        cursor = part ? 8u : 0;
        if (part && raw[cursor] != ' ')
            *name++ = '.';
        while (cursor < limit && raw[cursor] != ' ') {
            uint8_t c = raw[cursor];
            if (!cursor && c == 5)
                c = 0xe5;
            if ((raw[12] & (part ? 0x10 : 0x08)) && c >= 'A' && c <= 'Z')
                c += 'a' - 'A';
            *name++ = (char)c;
            ++cursor;
        }
    }
    *name = 0;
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

/** @brief Find the next live short-name record and decode it. */
static enum fat_status next_entry(struct fat_volume *volume, struct fat_cursor *cursor,
                                  struct fat_entry *entry) {
    const uint8_t *raw;
    enum fat_status status;

    while ((status = raw_entry(volume, cursor, &raw)) == FAT_OK) {
        if (!raw[0])
            return FAT_END;
        if (raw[0] == 0xe5 || (raw[11] & 0x08))
            continue;

        entry->size = le32(raw + 28);
        entry->cluster = le16(raw + 26);
        entry->directory = (raw[11] & 0x10) != 0;
        decode_name(entry->name, raw);
        return FAT_OK;
    }
    return status;
}

/** @brief Initialize an iterator after validating any subdirectory chain. */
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
    uint16_t tail = 0;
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

/** @brief Match one path component against a decoded short name. */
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
    entry->cluster = 0;
    entry->size = 0;
    entry->directory = 1;
    entry->name[0] = '/';
    entry->name[1] = 0;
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
            if ((uint8_t)*path <= ' ' || (uint8_t)*path >= 0x7f || path - start == 12)
                return FAT_BAD_PATH;
            ++path;
        }
        if (path == start + 1 && *start == '.')
            continue;
        if (!entry->cluster && path == start + 2 && start[0] == '.' && start[1] == '.')
            continue;

        status = open_dir(volume, entry, &cursor);
        if (status != FAT_OK)
            return status;
        do {
            status = next_entry(volume, &cursor, entry);
        } while (status == FAT_OK && !name_matches(entry->name, start, path));
        if (status != FAT_OK)
            return status == FAT_END ? FAT_NOT_FOUND : status;
        if (entry->directory && !entry->cluster && !dot_entry(entry))
            return FAT_CORRUPT;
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
    uint16_t cluster = file->cluster, length;
    enum fat_status status;

    if (file->directory)
        return FAT_NOT_FILE;
    required = fat_clusters_for(volume, bytes);
    if (required > volume->clusters)
        return FAT_CORRUPT;
    status = chain_length(volume, cluster, (uint16_t)required, &length);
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
