/**
 * @file write.c
 * @brief Publish a new FAT12 or FAT16 file after its data and allocation chain.
 */
#include "fat_internal.h"

/** @brief Largest cluster index plus one for FAT12 and FAT16. */
#define FAT_CLUSTER_SLOTS 65526ul

/** @brief State of an export. All sector changes run under the caller's drive lock. */
struct export_file {
    struct fat_volume *volume;
    fat_writer write;
    struct fat_slot slot;
    uint16_t first;
    uint16_t growth;
    uint32_t old_tail;
    uint8_t record[32];
};

/** @brief One sector being edited in a particular FAT copy. Sector zero means empty. */
struct fat_edit {
    struct export_file *file;
    uint32_t base;
    uint32_t sector;
    int dirty;
};

/** @brief Selected file clusters for the single export in this application. */
static uint8_t allocation[(FAT_CLUSTER_SLOTS + 7u) / 8u];

/** @brief Transfer a prepared volume-relative sector within the mounted extent. */
static enum fat_status save_sector(struct export_file *file, uint32_t sector,
                                   const uint8_t *bytes) {
    struct fat_volume *volume = file->volume;
    volume->cached_data = UINT32_MAX;
    if (sector >= volume->sectors)
        return FAT_CORRUPT;
    return file->write(volume->context, volume->first + sector, bytes) ? FAT_IO : FAT_OK;
}

/** @brief Compare two ranges of the given length. */
static int same_bytes(const uint8_t *a, const uint8_t *b, uint16_t count) {
    while (count && *a == *b) {
        ++a;
        ++b;
        --count;
    }
    return !count;
}

/** @brief Preserve valid printable DOS short-name characters and fold ASCII case. */
static int short_character(uint8_t byte) {
    const char *invalid = "\"*+,./:;<=>?[\\]|";
    if (byte <= ' ' || byte >= 0x7f)
        return 0;
    while (*invalid) {
        if (byte == (uint8_t)*invalid++)
            return 0;
    }
    return 1;
}

/** @brief Pack an ASCII short name without accepting a truncated alias. */
static int pack_name(const char *name, uint8_t *packed) {
    unsigned end = 8, i = 0;
    for (i = 0; i < 11; ++i)
        packed[i] = ' ';
    i = 0;
    while (*name) {
        uint8_t current = (uint8_t)*name++;
        if (current == '.') {
            if (end != 8 || !i || !*name)
                return 0;
            i = 8;
            end = 11;
            continue;
        }
        if (i == end || !short_character(current))
            return 0;
        packed[i++] = current >= 'a' && current <= 'z' ? current - ('a' - 'A') : current;
    }
    return i != 0;
}

/**
 * @brief Resolve the parent directory and select the final publication location.
 *
 * @param[in,out] file Export state to receive the short name and insertion slot.
 * @param[in,out] path Mutable destination restored before returning.
 * @return FAT_OK, FAT_EXISTS for a short or long name match, or a path or traversal error.
 */
static enum fat_status find_destination(struct export_file *file, char *path) {
    struct fat_entry parent;
    char *slash = path;
    char *cursor;
    enum fat_status status;

    if (*path != '/')
        return FAT_BAD_PATH;
    for (cursor = path + 1; *cursor; ++cursor) {
        if (*cursor == '/')
            slash = cursor;
    }
    if (!pack_name(slash + 1, file->record))
        return FAT_BAD_PATH;
    status = fat_lookup(file->volume, path, &parent);
    if (status != FAT_NOT_FOUND)
        return status == FAT_OK ? FAT_EXISTS : status;
    if (slash == path) {
        status = fat_lookup(file->volume, "/", &parent);
    } else {
        *slash = 0;
        status = fat_lookup(file->volume, path, &parent);
        *slash = '/';
    }
    if (status == FAT_OK)
        status = fat_find_slot(file->volume, &parent, file->record, &file->slot);
    if (status == FAT_OK && file->slot.tail)
        status = fat_link_value(file->volume, file->slot.tail, &file->old_tail);
    return status;
}

/**
 * @brief Check the used FAT bytes against all mirrors before relying on free entries.
 *
 * @param[in,out] volume Mounted FAT12 or FAT16 geometry and sector buffers.
 * @return FAT_OK, FAT_NEEDS_CHECK for disagreement or an unclean FAT16, or a media error.
 */
static enum fat_status check_tables(struct fat_volume *volume) {
    uint32_t offset, used = fat_link_offset(volume, volume->clusters + 1u) + 2u;

    volume->cached_table = 0;
    for (offset = 0; used; ++offset) {
        uint32_t mirror = volume->table + offset;
        uint16_t count = used > FAT_SECTOR_BYTES ? FAT_SECTOR_BYTES : (uint16_t)used;
        uint8_t copy;
        enum fat_status status = fat_read_sector(volume, mirror, volume->fat_bytes);
        if (status != FAT_OK)
            return status;
        if (!offset && volume->format == FAT16 && (volume->fat_bytes[3] & 0xc0u) != 0xc0u)
            return FAT_NEEDS_CHECK;
        for (copy = 1; copy < volume->copies; ++copy) {
            mirror += volume->table_sectors;
            status = fat_read_sector(volume, mirror, volume->bytes);
            if (status != FAT_OK)
                return status;
            if (!same_bytes(volume->bytes, volume->fat_bytes, count))
                return FAT_NEEDS_CHECK;
        }
        used -= count;
    }
    return FAT_OK;
}

/**
 * @brief Bound allocation to data clusters below the reserved link markers.
 *
 * @param[in] volume Mounted FAT12 or FAT16 geometry.
 * @return Highest cluster number the writer may allocate.
 */
static uint16_t last_writable_cluster(const struct fat_volume *volume) {
    uint16_t last_data = volume->format == FAT16 ? 0xffefu : 0xfefu;
    uint16_t limit = volume->clusters + 1u;
    return limit < last_data ? limit : last_data;
}

/**
 * @brief Select free clusters for the payload and any directory growth.
 *
 * @param[in,out] file Export state with the publication slot chosen.
 * @param[in] required Payload length measured in clusters.
 * @return FAT_OK, FAT_FULL when too few clusters are free, or a media error.
 */
static enum fat_status reserve_clusters(struct export_file *file, uint32_t required) {
    struct fat_volume *volume = file->volume;
    uint16_t limit = last_writable_cluster(volume);
    uint16_t cluster;
    int grow = file->slot.tail != 0;
    unsigned i;

    if (required + (unsigned)grow > limit - 1u)
        return FAT_FULL;
    for (i = 0; i < ((unsigned)limit >> 3) + 1u; ++i)
        allocation[i] = 0;
    for (cluster = 2; cluster <= limit && (grow || required); ++cluster) {
        uint32_t value;
        enum fat_status status = fat_link_value(volume, cluster, &value);
        if (status != FAT_OK)
            return status;
        if (value)
            continue;
        if (grow) {
            file->growth = cluster;
            grow = 0;
        } else {
            if (!file->first)
                file->first = cluster;
            allocation[cluster >> 3] |= (uint8_t)(1u << (cluster & 7u));
            --required;
        }
    }
    return grow || required ? FAT_FULL : FAT_OK;
}

/**
 * @brief Return the next cluster selected for this export.
 *
 * @param[in] volume Mounted FAT12 or FAT16 geometry.
 * @param[in] cluster Current cluster in the reserved payload.
 * @return Next selected cluster, or zero at the end of the file.
 */
static uint16_t following(const struct fat_volume *volume, uint16_t cluster) {
    uint16_t limit = last_writable_cluster(volume);
    do {
        ++cluster;
    } while (cluster <= limit && !(allocation[cluster >> 3] & (1u << (cluster & 7u))));
    return cluster <= limit ? cluster : 0;
}

/** @brief Write payload to free clusters. The FAT and directory are still unchanged. */
static enum fat_status store_data(struct export_file *file, uint32_t size, fat_source source,
                                  void *context) {
    struct fat_volume *volume = file->volume;
    uint16_t cluster;
    for (cluster = file->first; cluster; cluster = following(volume, cluster)) {
        uint32_t sector = fat_cluster_sector(volume, cluster);
        uint16_t i;
        for (i = 0; i < (1u << volume->shift) && size; ++i) {
            uint16_t count = size < FAT_SECTOR_BYTES ? (uint16_t)size : FAT_SECTOR_BYTES;
            uint16_t j;
            enum fat_status status = source(context, volume->bytes, count);
            if (status != FAT_OK)
                return status;
            for (j = count; j < FAT_SECTOR_BYTES; ++j)
                volume->bytes[j] = 0;
            status = save_sector(file, sector + i, volume->bytes);
            if (status != FAT_OK)
                return status;
            size -= count;
        }
    }
    return FAT_OK;
}

/** @brief Store a two-byte little-endian field in a directory record. */
static void store_word(uint8_t *bytes, uint16_t value) {
    bytes[0] = (uint8_t)value;
    bytes[1] = (uint8_t)(value >> 8);
}

/** @brief Finish the entry for a new archived file. */
static void finish_record(struct export_file *file, uint32_t size, struct fat_stamp stamp) {
    file->record[11] = 0x20;
    store_word(file->record + 14, stamp.time);
    store_word(file->record + 16, stamp.date);
    store_word(file->record + 18, stamp.date);
    store_word(file->record + 22, stamp.time);
    store_word(file->record + 24, stamp.date);
    store_word(file->record + 26, file->first);
    store_word(file->record + 28, (uint16_t)size);
    store_word(file->record + 30, (uint16_t)(size >> 16));
}

/** @brief Prepare a new, unreachable directory cluster before linking it. */
static enum fat_status prepare_growth(struct export_file *file) {
    struct fat_volume *volume = file->volume;
    uint32_t sector = fat_cluster_sector(volume, file->growth);
    uint16_t i, j;
    for (i = 0; i < (1u << volume->shift); ++i) {
        enum fat_status status;
        for (j = 0; j < FAT_SECTOR_BYTES; ++j)
            volume->bytes[j] = (i == 0 && j < sizeof file->record) ? file->record[j] : 0;
        status = save_sector(file, sector + i, volume->bytes);
        if (status != FAT_OK)
            return status;
    }
    return FAT_OK;
}

/** @brief Write a changed FAT sector before moving to another one. */
static enum fat_status flush_edit(struct fat_edit *edit) {
    if (!edit->dirty)
        return FAT_OK;
    return save_sector(edit->file, edit->sector, edit->file->volume->fat_bytes);
}

/** @brief Edit one byte or FAT12 nibble and keep adjacent links intact. */
static enum fat_status change_byte(struct fat_edit *edit, uint32_t offset, uint8_t mask,
                                   uint8_t value) {
    struct fat_volume *volume = edit->file->volume;
    uint32_t sector = edit->base + (offset >> 9);
    uint8_t *byte = volume->fat_bytes + ((uint16_t)offset & (FAT_SECTOR_BYTES - 1u));
    uint8_t next;

    if (sector != edit->sector) {
        enum fat_status status = flush_edit(edit);
        if (status != FAT_OK)
            return status;
        status = fat_read_sector(volume, sector, volume->fat_bytes);
        if (status != FAT_OK)
            return status;
        edit->sector = sector;
        edit->dirty = 0;
    }
    next = (*byte & (uint8_t)~mask) | (value & mask);
    if (*byte != next) {
        *byte = next;
        edit->dirty = 1;
    }
    return FAT_OK;
}

/**
 * @brief Encode a FAT12 or FAT16 link, preserving any neighboring FAT12 nibble.
 *
 * @param[in,out] edit Sector edit state for one FAT copy.
 * @param[in] cluster Cluster whose link is being changed.
 * @param[in] value New link, free value or end marker.
 * @return FAT_OK or an error reading or writing an edited sector.
 */
static enum fat_status change_link(struct fat_edit *edit, uint16_t cluster, uint16_t value) {
    const struct fat_volume *volume = edit->file->volume;
    uint32_t offset = fat_link_offset(volume, cluster);
    uint8_t mask1 = 0xff, mask2 = 0xff;
    enum fat_status status;

    if (volume->format == FAT12) {
        if (cluster & 1u) {
            mask1 = 0xf0;
            value <<= 4;
        } else {
            mask2 = 0x0f;
        }
    }
    status = change_byte(edit, offset, mask1, (uint8_t)value);
    if (status == FAT_OK)
        status = change_byte(edit, offset + 1u, mask2, (uint8_t)(value >> 8));
    return status;
}

/** @brief Write or reclaim the selected chain in one FAT copy. */
static enum fat_status change_chain(struct fat_edit *edit, uint16_t marker, int allocate) {
    struct export_file *file = edit->file;
    uint16_t cluster = file->first;
    enum fat_status status = FAT_OK;
    if (file->growth)
        status = change_link(edit, file->growth, allocate ? marker : 0);
    while (status == FAT_OK && cluster) {
        uint16_t next = following(file->volume, cluster);
        status = change_link(edit, cluster, allocate ? (next ? next : marker) : 0);
        cluster = next;
    }
    return status;
}

/** @brief Identify one kind of mirrored FAT update. */
enum fat_edit_kind {
    EDIT_CLEAN, ///< Set or clear the FAT16 clean shutdown flag.
    EDIT_CHAIN, ///< Install or reclaim the new chain.
    EDIT_TAIL,  ///< Publish a new directory cluster or restore the old tail.
};

/**
 * @brief Apply an update to every FAT copy and invalidate the reader's cache.
 *
 * @param[in,out] file Export state with the selected clusters and write callback.
 * @param[in] kind Update to perform in each copy.
 * @param[in] value Clean flag, allocation flag or tail link, according to kind.
 * @return FAT_OK or the first edit or write error.
 */
static enum fat_status edit_tables(struct export_file *file, enum fat_edit_kind kind,
                                   uint16_t value) {
    struct fat_volume *volume = file->volume;
    uint16_t marker = volume->format == FAT16 ? 0xffffu : 0xfffu;
    uint32_t base = volume->table;
    unsigned copy;

    volume->cached_table = 0;
    if (kind == EDIT_CLEAN && volume->format == FAT12)
        return FAT_OK;
    for (copy = 0; copy < volume->copies; ++copy) {
        struct fat_edit edit = {file, base, 0, 0};
        enum fat_status status;
        if (kind == EDIT_CLEAN)
            status = change_byte(&edit, 3, 0x80, value ? 0x80 : 0);
        else if (kind == EDIT_CHAIN)
            status = change_chain(&edit, marker, value != 0);
        else
            status = change_link(&edit, file->slot.tail, value);
        if (status == FAT_OK)
            status = flush_edit(&edit);
        if (status != FAT_OK)
            return status;
        base += volume->table_sectors;
    }
    return FAT_OK;
}

/** @brief Preserve a terminator across a sector boundary before publishing the entry. */
static enum fat_status maintain_end(struct export_file *file) {
    struct fat_location next = file->slot.end;
    enum fat_status status;
    uint8_t *bytes = file->volume->bytes;

    if (!next.sector || next.sector == file->slot.entry.sector)
        return FAT_OK;
    status = fat_read_sector(file->volume, next.sector, bytes);
    if (status != FAT_OK || !bytes[next.offset])
        return status;
    bytes[next.offset] = 0;
    return save_sector(file, next.sector, bytes);
}

/** @brief Publish in an existing directory sector and resolve reported write errors. */
static enum fat_status publish_entry(struct export_file *file) {
    struct fat_volume *volume = file->volume;
    struct fat_location entry = file->slot.entry, end = file->slot.end;
    uint8_t before[FAT_SECTOR_BYTES];
    uint16_t i;
    enum fat_status status = fat_read_sector(volume, entry.sector, before);

    if (status != FAT_OK)
        return status;
    for (i = 0; i < FAT_SECTOR_BYTES; ++i)
        volume->bytes[i] = before[i];
    for (i = 0; i < sizeof file->record; ++i)
        volume->bytes[entry.offset + i] = file->record[i];
    if (entry.sector == end.sector)
        volume->bytes[end.offset] = 0;
    status = save_sector(file, entry.sector, volume->bytes);
    if (status == FAT_OK)
        return status;

    // Free the new chain only when the old directory sector is still intact.
    if (fat_read_sector(volume, entry.sector, volume->fat_bytes) != FAT_OK)
        return FAT_NEEDS_CHECK;
    if (same_bytes(volume->fat_bytes, volume->bytes, FAT_SECTOR_BYTES))
        return FAT_OK;
    return same_bytes(volume->fat_bytes, before, FAT_SECTOR_BYTES) ? status : FAT_NEEDS_CHECK;
}

/** @brief Restore an unpublished chain and the clean flag after a recoverable failure. */
static enum fat_status recover_chain(struct export_file *file, enum fat_status error) {
    if (edit_tables(file, EDIT_CHAIN, 0) == FAT_OK && edit_tables(file, EDIT_CLEAN, 1) == FAT_OK)
        return error;
    return FAT_NEEDS_CHECK;
}

/** @brief Link the prepared data to the directory, retaining data after uncertain writes. */
static enum fat_status commit_file(struct export_file *file) {
    enum fat_status status = edit_tables(file, EDIT_CLEAN, 0);

    if (status != FAT_OK)
        return edit_tables(file, EDIT_CLEAN, 1) == FAT_OK ? status : FAT_NEEDS_CHECK;
    status = edit_tables(file, EDIT_CHAIN, 1);
    if (status != FAT_OK)
        return recover_chain(file, status);
    if (file->growth) {
        status = edit_tables(file, EDIT_TAIL, file->growth);
        if (status != FAT_OK && edit_tables(file, EDIT_TAIL, file->old_tail) != FAT_OK)
            return FAT_NEEDS_CHECK;
    } else {
        status = publish_entry(file);
    }
    if (status == FAT_NEEDS_CHECK)
        return status;
    if (status != FAT_OK)
        return recover_chain(file, status);
    if (edit_tables(file, EDIT_CLEAN, 1) != FAT_OK) {
        edit_tables(file, EDIT_CLEAN, 0);
        return FAT_NEEDS_CHECK;
    }
    return FAT_OK;
}

enum fat_status fat_create(struct fat_volume *volume, fat_writer write, char *path, uint32_t size,
                           struct fat_stamp stamp, fat_source source, void *context) {
    struct export_file file = {0};
    enum fat_status status;

    if (volume->format == FAT32)
        return FAT_READ_ONLY;
    if (volume->overlapping)
        return FAT_NEEDS_CHECK;
    file.volume = volume;
    file.write = write;
    status = find_destination(&file, path);
    if (status == FAT_OK)
        status = check_tables(volume);
    if (status == FAT_OK)
        status = reserve_clusters(&file, fat_clusters_for(volume, size));
    if (status == FAT_OK)
        status = store_data(&file, size, source, context);
    if (status != FAT_OK)
        return status;

    finish_record(&file, size, stamp);
    status = file.growth ? prepare_growth(&file) : maintain_end(&file);
    return status == FAT_OK ? commit_file(&file) : status;
}
