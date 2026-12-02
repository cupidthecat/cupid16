/**
 * @file write.c
 * @brief Publish a new FAT file after its data and allocation chain.
 */
#include "fat_internal.h"

/** @brief Cluster numbers represented by one bounded allocation bitmap. */
#define WINDOW_CLUSTERS 512u
#define RECORD_BYTES 32u
#define RECORDS_PER_SECTOR (FAT_SECTOR_BYTES / RECORD_BYTES)
/** @brief Up to 21 records and a terminator from any aligned starting offset. */
#define PUBLICATION_SECTORS ((FAT_NAME_RECORDS + 2u * RECORDS_PER_SECTOR - 1u) / RECORDS_PER_SECTOR)

/** @brief State of an export. All sector changes run under the caller's drive lock. */
struct export_file {
    struct fat_volume *volume;
    fat_writer write;
    struct fat_slot slot;
    uint32_t first;
    uint32_t last;
    uint32_t allocated;
    uint32_t growth[2];
    uint32_t old_tail;
    unsigned growth_count;
    unsigned name_units;
    unsigned records;
    uint16_t name[FAT_LONG_NAME_UNITS];
    uint8_t record[RECORD_BYTES];
};

/** @brief One sector being edited in a particular FAT copy. Sector zero means empty. */
struct fat_edit {
    struct export_file *file;
    uint32_t base;
    uint32_t sector;
    int dirty;
};

/** @brief Free cluster numbers selected in one contiguous range of the FAT. */
struct allocation_window {
    uint32_t base;
    uint16_t first;
    uint16_t end;
    uint8_t selected[WINDOW_CLUSTERS / 8u];
};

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

/** @brief Uppercase the ASCII bytes used in a packed alias. */
static uint8_t uppercase(uint8_t byte) {
    return byte >= 'a' && byte <= 'z' ? byte - ('a' - 'A') : byte;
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
        packed[i++] = uppercase(current);
    }
    return i != 0;
}

/** @brief Form an ASCII DOS alias with a numbered suffix and the original extension. */
static void numbered_alias(const char *leaf, uint8_t *packed, unsigned serial) {
    const char *dot = leaf, *end = leaf;
    char digits[5];
    unsigned count = 0, base = 0;
    for (; *end; ++end) {
        if (*end == '.')
            dot = end;
    }
    do {
        digits[count++] = '0' + serial % 10u;
        serial /= 10u;
    } while (serial);
    for (unsigned i = 0; i < 11u; ++i)
        packed[i] = ' ';
    for (const char *p = leaf; p != (dot == leaf ? end : dot) && base < 7u - count; ++p) {
        if (short_character((uint8_t)*p))
            packed[base++] = uppercase((uint8_t)*p);
    }
    if (!base)
        packed[base++] = '_';
    packed[base++] = '~';
    while (count)
        packed[base++] = digits[--count];
    if (dot != leaf) {
        unsigned extension = 8;
        while (++dot != end && extension < 11u) {
            if (short_character((uint8_t)*dot))
                packed[extension++] = uppercase((uint8_t)*dot);
        }
    }
}

/** @brief Choose a short alias unused by either name of a live directory entry. */
static enum fat_status find_long_slots(struct export_file *file, const struct fat_entry *parent,
                                       const char *leaf) {
    struct fat_entry entry;
    char alias[FAT_SHORT_NAME_BYTES], oem[FAT_OEM_NAME_BYTES];
    for (uint16_t serial = 1; serial; ++serial) {
        numbered_alias(leaf, file->record, serial);
        fat_decode_short_name(file->record, alias, oem);
        enum fat_status status = fat_lookup_at(file->volume, parent->cluster, alias, &entry);
        if (status == FAT_OK)
            continue;
        if (status != FAT_NOT_FOUND)
            return status;
        status = fat_find_slot(file->volume, parent, file->record, file->records, &file->slot);
        if (status != FAT_EXISTS)
            return status;
    }
    return FAT_FULL;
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
    file->records = 1;
    if (!pack_name(slash + 1, file->record)) {
        file->name_units = fat_encode_long_name(slash + 1, file->name);
        if (!file->name_units)
            return FAT_BAD_PATH;
        file->records += (file->name_units + FAT_NAME_RECORD_UNITS - 1u) / FAT_NAME_RECORD_UNITS;
    }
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
    if (status != FAT_OK)
        return status;
    if (!parent.directory)
        return FAT_NOT_DIRECTORY;
    if (file->name_units)
        status = find_long_slots(file, &parent, slash + 1);
    else
        status = fat_find_slot(file->volume, &parent, file->record, 1, &file->slot);
    if (status == FAT_OK && file->slot.tail) {
        unsigned slots = RECORDS_PER_SECTOR << file->volume->shift;
        file->growth_count = (file->records - file->slot.existing + slots - 1u) / slots;
        status = fat_link_value(file->volume, file->slot.tail, &file->old_tail);
    }
    return status;
}

/**
 * @brief Check the used FAT bytes against all mirrors before relying on free entries.
 *
 * @param[in,out] volume Mounted geometry and sector buffers.
 * @return FAT_OK, FAT_NEEDS_CHECK for disagreement or an unclean FAT, or a media error.
 */
static enum fat_status check_tables(struct fat_volume *volume) {
    uint32_t offset,
        used = fat_link_offset(volume, volume->clusters + 1u) + (volume->format == FAT32 ? 4u : 2u);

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
        if (!offset && volume->format == FAT32 && (volume->fat_bytes[7] & 0x0cu) != 0x0cu)
            return FAT_NEEDS_CHECK;
        for (copy = 1; copy < volume->copies; ++copy) {
            mirror += volume->table_sectors;
            status = fat_read_sector(volume, mirror, volume->bytes);
            if (status != FAT_OK)
                return status;
            for (unsigned i = 0; i < count; ++i) {
                uint8_t mask = volume->format == FAT32 && (i & 3u) == 3u ? 0x0f : 0xff;
                if ((volume->bytes[i] ^ volume->fat_bytes[i]) & mask)
                    return FAT_NEEDS_CHECK;
            }
        }
        used -= count;
    }
    return FAT_OK;
}

/**
 * @brief Bound allocation to data clusters below the reserved link markers.
 *
 * @param[in] volume Mounted geometry.
 * @return Highest cluster number the writer may allocate.
 */
static uint32_t last_writable_cluster(const struct fat_volume *volume) {
    static const uint32_t last[] = {0xfefu, 0xffefu, 0x0fffffeful};
    uint32_t last_data = last[volume->format];
    uint32_t limit = volume->clusters + 1u;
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
    uint32_t limit = last_writable_cluster(volume);
    unsigned growth = 0;

    if (required + file->growth_count > limit - 1u)
        return FAT_FULL;
    for (uint32_t cluster = 2; cluster <= limit && (growth < file->growth_count || required);
         ++cluster) {
        uint32_t value;
        enum fat_status status = fat_link_value(volume, cluster, &value);
        if (status != FAT_OK)
            return status;
        if (value)
            continue;
        if (growth < file->growth_count) {
            file->growth[growth++] = cluster;
        } else {
            if (!file->first)
                file->first = cluster;
            file->last = cluster;
            --required;
        }
    }
    return growth < file->growth_count || required ? FAT_FULL : FAT_OK;
}

/**
 * @brief Find the next selected cluster offset, or the exclusive window limit.
 * @param[in] window Current cluster bitmap.
 * @param[in] offset First position to check.
 * @return A selected offset or window->end.
 */
static uint16_t next_selected(const struct allocation_window *window, uint16_t offset) {
    while (offset < window->end && !(window->selected[offset >> 3] & (1u << (offset & 7u))))
        ++offset;
    return offset;
}

/** @brief Write payload to free clusters. The FAT and directory are still unchanged. */
static enum fat_status store_data(struct export_file *file, uint32_t size, fat_source source,
                                  void *context) {
    struct fat_volume *volume = file->volume;
    for (uint32_t cluster = file->first; size && cluster <= file->last; ++cluster) {
        uint32_t link;
        enum fat_status status = fat_link_value(volume, cluster, &link);
        if (status != FAT_OK)
            return status;
        if (link)
            continue;
        uint32_t sector = fat_cluster_sector(volume, cluster);
        uint16_t i;
        for (i = 0; i < (1u << volume->shift) && size; ++i) {
            uint16_t count = size < FAT_SECTOR_BYTES ? (uint16_t)size : FAT_SECTOR_BYTES;
            uint16_t j;
            volume->cached_data = UINT32_MAX;
            status = source(context, volume->bytes, count);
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
    return size ? FAT_CORRUPT : FAT_OK;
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
    if (file->volume->format == FAT32)
        store_word(file->record + 20, (uint16_t)(file->first >> 16));
    store_word(file->record + 26, (uint16_t)file->first);
    store_word(file->record + 28, (uint16_t)size);
    store_word(file->record + 30, (uint16_t)(size >> 16));
}

/** @brief Zero the new, unreachable directory sectors and assign the remaining slots. */
static enum fat_status prepare_growth(struct export_file *file) {
    struct fat_volume *volume = file->volume;
    unsigned slot = file->slot.existing;
    for (unsigned i = 0; i < FAT_SECTOR_BYTES; ++i)
        volume->bytes[i] = 0;
    for (unsigned i = 0; i < file->growth_count; ++i) {
        uint32_t sector = fat_cluster_sector(volume, file->growth[i]);
        uint32_t end = sector + (1u << volume->shift);
        for (; sector < end; ++sector) {
            enum fat_status status = save_sector(file, sector, volume->bytes);
            if (status != FAT_OK)
                return status;
            for (uint16_t offset = 0; slot < file->records && offset < FAT_SECTOR_BYTES;
                 offset += RECORD_BYTES)
                file->slot.records[slot++] = (struct fat_location){sector, offset};
        }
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
 * @brief Encode a link while preserving bits outside its allocation field.
 *
 * @param[in,out] edit Sector edit state for one FAT copy.
 * @param[in] cluster Cluster whose link is being changed.
 * @param[in] value New link, free value or end marker.
 * @return FAT_OK or an error reading or writing an edited sector.
 */
static enum fat_status change_link(struct fat_edit *edit, uint32_t cluster, uint32_t value) {
    const struct fat_volume *volume = edit->file->volume;
    uint32_t offset = fat_link_offset(volume, cluster);
    uint16_t low = (uint16_t)value;
    uint8_t mask1 = 0xff, mask2 = 0xff;
    enum fat_status status;

    if (volume->format == FAT12) {
        if (cluster & 1u) {
            mask1 = 0xf0;
            low <<= 4;
        } else {
            mask2 = 0x0f;
        }
    }
    status = change_byte(edit, offset, mask1, (uint8_t)low);
    if (status == FAT_OK)
        status = change_byte(edit, offset + 1u, mask2, (uint8_t)(low >> 8));
    if (volume->format == FAT32) {
        if (status == FAT_OK)
            status = change_byte(edit, offset + 2u, 0xff, (uint8_t)(value >> 16));
        if (status == FAT_OK)
            status = change_byte(edit, offset + 3u, 0x0f, (uint8_t)(value >> 24));
    }
    return status;
}

/** @brief Chain a selected window into its successor, or free the selected positions. */
static enum fat_status change_window(struct fat_edit *edit, const struct allocation_window *window,
                                     uint32_t successor) {
    uint16_t offset = window->first;
    while (offset < window->end) {
        uint16_t next = next_selected(window, offset + 1u);
        uint32_t link = successor && next < window->end ? window->base + next : successor;
        enum fat_status status = change_link(edit, window->base + offset, link);
        if (status != FAT_OK)
            return status;
        offset = next;
    }
    return FAT_OK;
}

/** @brief Identify one kind of mirrored FAT update. */
enum fat_edit_kind {
    EDIT_CLEAN,  ///< Set or clear the clean shutdown flag.
    EDIT_WINDOW, ///< Install or reclaim a part of the file chain.
    EDIT_LINK,   ///< Update a single data or directory link.
};

/**
 * @brief Apply an update to every FAT copy and invalidate the reader's cache.
 *
 * @param[in,out] file Export state with the selected clusters and write callback.
 * @param[in] kind Update to perform in each copy.
 * @param[in] cluster Cluster for a single link update.
 * @param[in] window Selected cluster range for a chain update.
 * @param[in] value Clean flag, successor or new link, according to kind.
 * @return FAT_OK or the first edit or write error.
 */
static enum fat_status edit_tables(struct export_file *file, enum fat_edit_kind kind,
                                   uint32_t cluster, const struct allocation_window *window,
                                   uint32_t value) {
    struct fat_volume *volume = file->volume;
    uint32_t base = volume->table;
    unsigned copy;

    volume->cached_table = 0;
    if (kind == EDIT_CLEAN && volume->format == FAT12)
        return FAT_OK;
    for (copy = 0; copy < volume->copies; ++copy) {
        struct fat_edit edit = {file, base, 0, 0};
        enum fat_status status;
        if (kind == EDIT_CLEAN) {
            uint8_t bit = volume->format == FAT32 ? 0x08 : 0x80;
            status = change_byte(&edit, volume->format == FAT32 ? 7u : 3u, bit, value ? bit : 0);
        } else if (kind == EDIT_WINDOW) {
            status = change_window(&edit, window, value);
        } else {
            status = change_link(&edit, cluster, value);
        }
        if (status == FAT_OK)
            status = flush_edit(&edit);
        if (status != FAT_OK)
            return status;
        base += volume->table_sectors;
    }
    return FAT_OK;
}

/** @brief End marker for the given allocation field. */
static uint32_t end_marker(const struct fat_volume *volume) {
    static const uint32_t marker[] = {0xfffu, 0xffffu, 0x0ffffffful};
    return marker[volume->format];
}

/** @brief Link the planned free clusters from the last window back to the first. */
static enum fat_status allocate_file(struct export_file *file) {
    struct fat_volume *volume = file->volume;
    uint32_t end = file->last;
    while (end) {
        struct allocation_window window = {0};
        enum fat_status status;
        window.base = end & ~(uint32_t)(WINDOW_CLUSTERS - 1u);
        window.end = end - window.base + 1u;
        window.first = file->first > window.base ? (uint16_t)(file->first - window.base) : 0;
        for (uint16_t offset = window.first; offset < window.end; ++offset) {
            uint32_t link;
            status = fat_link_value(volume, window.base + offset, &link);
            if (status != FAT_OK)
                return status;
            if (!link)
                window.selected[offset >> 3] |= (uint8_t)(1u << (offset & 7u));
        }
        window.first = next_selected(&window, window.first);
        if (window.first < window.end) {
            uint32_t next = file->allocated ? file->allocated : end_marker(volume);
            status = edit_tables(file, EDIT_WINDOW, 0, &window, next);
            if (status != FAT_OK)
                return edit_tables(file, EDIT_WINDOW, 0, &window, 0) == FAT_OK ? status
                                                                               : FAT_NEEDS_CHECK;
            file->allocated = window.base + window.first;
        }
        if (window.base <= file->first)
            break;
        end = window.base - 1u;
    }
    return FAT_OK;
}

/** @brief Decode a little-endian word from a boot or free-space information sector. */
static uint16_t read_word(const uint8_t *bytes) {
    return (uint16_t)bytes[0] | (uint16_t)bytes[1] << 8;
}

/** @brief Mark the optional FAT32 free-count and allocation hints unknown. */
static enum fat_status clear_hints(struct export_file *file, uint16_t sector) {
    uint8_t *bytes = file->volume->bytes;
    enum fat_status status = fat_read_sector(file->volume, sector, bytes);
    if (status != FAT_OK || read_word(bytes) != 0x5252u || read_word(bytes + 2) != 0x4161u ||
        read_word(bytes + 484) != 0x7272u || read_word(bytes + 486) != 0x6141u ||
        read_word(bytes + 508) != 0 || read_word(bytes + 510) != 0xaa55u)
        return status;
    uint16_t offset = 488u;
    while (offset < 496u && bytes[offset] == 0xffu)
        ++offset;
    if (offset == 496u)
        return FAT_OK;
    while (offset < 496u)
        bytes[offset++] = 0xffu;
    return save_sector(file, sector, bytes);
}

/** @brief Invalidate any valid free-space hints before the FAT allocation changes. */
static enum fat_status clear_free_space_hints(struct export_file *file) {
    struct fat_volume *volume = file->volume;
    if (volume->format != FAT32 || (!file->first && !file->growth_count))
        return FAT_OK;
    enum fat_status status = fat_read_sector(volume, 0, volume->bytes);
    if (status != FAT_OK)
        return status;
    uint16_t reserved = read_word(volume->bytes + 14), info = read_word(volume->bytes + 48);
    uint16_t backup = read_word(volume->bytes + 50);
    if (!info || info >= reserved)
        return FAT_OK;
    status = clear_hints(file, info);
    if (status == FAT_OK && backup && backup < reserved - info)
        status = clear_hints(file, backup + info);
    return status;
}

/** @brief Original bytes of one sector involved in publishing a directory entry. */
struct directory_sector {
    uint32_t number;
    uint8_t original[FAT_SECTOR_BYTES];
};

/** @brief Restore staged sectors in directory order so the old terminator takes effect first. */
static enum fat_status restore_directory(struct export_file *file,
                                         const struct directory_sector *sectors, unsigned first,
                                         unsigned count, enum fat_status error) {
    for (unsigned i = first; i < count; ++i) {
        if (save_sector(file, sectors[i].number, sectors[i].original) != FAT_OK)
            return FAT_NEEDS_CHECK;
    }
    return error;
}

/** @brief Stage the terminator and long records backward, then publish the short entry. */
static enum fat_status publish_entry(struct export_file *file) {
    struct fat_volume *volume = file->volume;
    const struct fat_slot *slot = &file->slot;
    struct directory_sector sectors[PUBLICATION_SECTORS];
    struct fat_location entry = slot->records[file->records - 1u];
    unsigned count = 0;
    enum fat_status status;

    for (unsigned i = 0; i < file->records + (slot->end.sector != 0); ++i) {
        uint32_t sector = i < file->records ? slot->records[i].sector : slot->end.sector;
        if (count && sectors[count - 1u].number == sector)
            continue;
        if (!sector || count == PUBLICATION_SECTORS)
            return FAT_CORRUPT;
        sectors[count].number = sector;
        status = fat_read_sector(volume, sector, sectors[count].original);
        if (status != FAT_OK)
            return status;
        ++count;
    }

    for (unsigned group = count; group;) {
        const struct directory_sector *sector = &sectors[--group];
        for (unsigned i = 0; i < FAT_SECTOR_BYTES; ++i)
            volume->bytes[i] = sector->original[i];
        if (slot->end.sector == sector->number)
            volume->bytes[slot->end.offset] = 0;
        if (slot->moves_end && entry.sector == sector->number)
            volume->bytes[entry.offset] = 0;
        for (unsigned i = 0; i + 1u < file->records; ++i) {
            if (slot->records[i].sector == sector->number)
                fat_write_name_record(volume->bytes + slot->records[i].offset, file->name,
                                      file->name_units, file->records - 1u - i, file->record);
        }
        if (!same_bytes(volume->bytes, sector->original, FAT_SECTOR_BYTES)) {
            status = save_sector(file, sector->number, volume->bytes);
            if (status != FAT_OK)
                return restore_directory(file, sectors, group, count, status);
        }
    }

    status = fat_read_sector(volume, entry.sector, volume->bytes);
    if (status == FAT_OK) {
        for (unsigned i = 0; i < RECORD_BYTES; ++i)
            volume->bytes[entry.offset + i] = file->record[i];
        status = save_sector(file, entry.sector, volume->bytes);
        if (status == FAT_OK)
            return FAT_OK;
        volume->cached_table = 0;
        if (fat_read_sector(volume, entry.sector, volume->fat_bytes) == FAT_OK &&
            same_bytes(volume->fat_bytes, volume->bytes, FAT_SECTOR_BYTES))
            return FAT_OK;
    }
    return restore_directory(file, sectors, 0, count, status);
}

/** @brief Restore an unpublished chain and the clean flag after a recoverable failure. */
static enum fat_status recover_chain(struct export_file *file, enum fat_status error) {
    for (unsigned i = 0; i < file->growth_count; ++i) {
        if (edit_tables(file, EDIT_LINK, file->growth[i], 0, 0) != FAT_OK)
            return FAT_NEEDS_CHECK;
    }
    uint32_t cluster = file->allocated;
    while (cluster) {
        uint32_t next;
        if (fat_link_value(file->volume, cluster, &next) != FAT_OK)
            return FAT_NEEDS_CHECK;
        if (next == end_marker(file->volume))
            next = 0;
        else if (next <= cluster || next > file->last)
            return FAT_NEEDS_CHECK;
        if (edit_tables(file, EDIT_LINK, cluster, 0, 0) != FAT_OK)
            return FAT_NEEDS_CHECK;
        cluster = next;
    }
    return edit_tables(file, EDIT_CLEAN, 0, 0, 1) == FAT_OK ? error : FAT_NEEDS_CHECK;
}

/** @brief Link the prepared data to the directory, retaining data after uncertain writes. */
static enum fat_status commit_file(struct export_file *file) {
    enum fat_status status = edit_tables(file, EDIT_CLEAN, 0, 0, 0);

    if (status != FAT_OK)
        return edit_tables(file, EDIT_CLEAN, 0, 0, 1) == FAT_OK ? status : FAT_NEEDS_CHECK;
    uint32_t following = end_marker(file->volume);
    for (unsigned i = file->growth_count; i && status == FAT_OK;) {
        uint32_t cluster = file->growth[--i];
        status = edit_tables(file, EDIT_LINK, cluster, 0, following);
        following = cluster;
    }
    if (status == FAT_OK)
        status = allocate_file(file);
    if (status == FAT_NEEDS_CHECK)
        return status;
    if (status != FAT_OK)
        return recover_chain(file, status);
    if (file->growth_count)
        status = edit_tables(file, EDIT_LINK, file->slot.tail, 0, file->growth[0]);
    if (status == FAT_OK)
        status = publish_entry(file);
    if (status == FAT_NEEDS_CHECK)
        return status;
    if (status != FAT_OK) {
        if (file->growth_count &&
            edit_tables(file, EDIT_LINK, file->slot.tail, 0, file->old_tail) != FAT_OK)
            return FAT_NEEDS_CHECK;
        return recover_chain(file, status);
    }
    if (edit_tables(file, EDIT_CLEAN, 0, 0, 1) != FAT_OK) {
        edit_tables(file, EDIT_CLEAN, 0, 0, 0);
        return FAT_NEEDS_CHECK;
    }
    return FAT_OK;
}

enum fat_status fat_create(struct fat_volume *volume, fat_writer write, char *path, uint32_t size,
                           struct fat_stamp stamp, fat_source source, void *context) {
    struct export_file file = {0};
    enum fat_status status;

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
    if (status == FAT_OK)
        status = clear_free_space_hints(&file);
    if (status != FAT_OK)
        return status;

    finish_record(&file, size, stamp);
    if (file.growth_count)
        status = prepare_growth(&file);
    return status == FAT_OK ? commit_file(&file) : status;
}
