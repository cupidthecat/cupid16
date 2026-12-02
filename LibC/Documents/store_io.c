/**
 * @file store_io.c
 * @brief Validate and publish C16D snapshots using bounded transfers.
 */
#include "../../Include/crc32.h"
#include "store_internal.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

/**
 * @brief Read a little-endian word from serialized bytes.
 *
 * @param[in] data Two readable bytes.
 * @return Decoded value.
 */
static uint16_t word(const uint8_t *data) {
    return data[0] | ((uint16_t)data[1] << 8);
}

/**
 * @brief Read a little-endian double word from serialized bytes.
 *
 * @param[in] data Four readable bytes.
 * @return Decoded value.
 */
static uint32_t longword(const uint8_t *data) {
    return word(data) | ((uint32_t)word(data + 2) << 16);
}

/**
 * @brief Write a little-endian word.
 *
 * @param[out] data Two writable bytes.
 * @param[in] value Word to serialize.
 */
static void set_word(uint8_t *data, uint16_t value) {
    data[0] = value;
    data[1] = value >> 8;
}

/**
 * @brief Write a little-endian double word.
 *
 * @param[out] data Four writable bytes.
 * @param[in] value Double word to serialize.
 */
static void set_longword(uint8_t *data, uint32_t value) {
    set_word(data, value);
    set_word(data + 2, value >> 16);
}

/**
 * @brief Serialize an index record for the replacement file.
 *
 * @param[in] entry The working version of a block.
 * @param[in] offset Byte offset of the block in the replacement.
 * @param[out] record Destination with STORE_RECORD_BYTES available.
 * @return Byte offset for the next block.
 */
static uint32_t encode_entry(const struct store_entry *entry, uint32_t offset, uint8_t *record) {
    uint16_t bytes = entry->range.bytes & ~STORE_STAGED;
    set_word(record, entry->id);
    set_word(record + 2, bytes);
    set_longword(record + 4, offset);
    set_longword(record + 8, entry->range.checksum);
    return offset + bytes;
}

int store_read_index(struct document_store *store, off_t length) {
    uint8_t header[STORE_HEADER_BYTES], record[STORE_RECORD_BYTES];
    if (length < (off_t)sizeof header) {
        errno = EINVAL;
        return -1;
    }
    if (document_read_exact(store->source, header, sizeof header) < 0)
        return -1;

    uint16_t count = word(header + 6), previous = 0;
    uint32_t offset = sizeof header + (uint32_t)count * sizeof record;
    uint32_t crc = UINT32_MAX;
    if (memcmp(header, "C16D", 4) || word(header + 4) != 1 || longword(header + 12) ||
        count > DOCUMENT_BLOCK_LIMIT || offset > (uint32_t)length)
        goto invalid;
    for (unsigned i = 0; i < count; ++i) {
        if (document_read_exact(store->source, record, sizeof record) < 0)
            return -1;
        uint16_t id = word(record), bytes = word(record + 2);
        if (id <= previous || !bytes || bytes > DOCUMENT_BLOCK_BYTES ||
            longword(record + 4) != offset || bytes > (uint32_t)length - offset)
            goto invalid;
        store->entries[i] = (struct store_entry){{offset, longword(record + 8), bytes}, id};
        crc = crc32_update(crc, record, sizeof record);
        previous = id;
        offset += bytes;
    }
    if (offset != (uint32_t)length || (crc ^ UINT32_MAX) != longword(header + 8))
        goto invalid;
    store->count = count;
    return 0;

invalid:
    errno = EINVAL;
    return -1;
}

int store_clear_stage(struct document_store *store) {
    if (store->stage < 0)
        return 0;
    char path[CUPID16_PATH_MAX + 1u];
    unsigned prefix = document_leaf_offset(store->path);
    memcpy(path, store->path, prefix);
    memcpy(path + prefix, store->stage_leaf, sizeof store->stage_leaf);
    int error = unlink(path) < 0 ? errno : 0;
    if (close(store->stage) < 0 && !error)
        error = errno;
    store->stage = -1;
    store->stage_end = 0;
    if (error) {
        errno = error;
        return -1;
    }
    return 0;
}

int store_stage(struct document_store *store, const void *data, uint16_t bytes,
                struct resource_range *range) {
    if (store->stage < 0) {
        char path[CUPID16_PATH_MAX + 1u];
        store->stage = document_temporary(store->path, 's', 0600, path);
        if (store->stage < 0)
            return -1;
        memcpy(store->stage_leaf, path + document_leaf_offset(path), sizeof store->stage_leaf);
    }
    if (store->stage_end > INT32_MAX - (off_t)bytes) {
        errno = EFBIG;
        return -1;
    }
    if (lseek(store->stage, store->stage_end, SEEK_SET) < 0 ||
        document_write_all(store->stage, data, bytes) < 0)
        return -1;
    uint32_t crc = crc32_update(UINT32_MAX, data, bytes) ^ UINT32_MAX;
    *range = (struct resource_range){store->stage_end, crc, bytes | STORE_STAGED};
    store->stage_end += bytes;
    return 0;
}

int store_bind_block(const struct document_store *store, const struct store_entry *entry) {
    struct resource_range range = entry->range;
    int descriptor = range.bytes & STORE_STAGED ? store->stage : store->source;
    range.bytes &= ~STORE_STAGED;
    return __resource_bind(descriptor, &range);
}

/**
 * @brief Write the header and checksummed replacement index in sorted ID order.
 *
 * @param[in] store Working snapshot.
 * @param[in] fd Empty replacement file.
 * @return Zero on success or -1 with errno set.
 */
static int write_index(const struct document_store *store, int fd) {
    uint8_t index[STORE_HEADER_BYTES + DOCUMENT_BLOCK_LIMIT * STORE_RECORD_BYTES];
    memcpy(index, "C16D", 4);
    set_word(index + 4, 1);
    set_word(index + 6, store->count);
    set_longword(index + 12, 0);
    uint16_t bytes = store->count * STORE_RECORD_BYTES;
    uint8_t *record = index + STORE_HEADER_BYTES;
    uint32_t offset = STORE_HEADER_BYTES + bytes;
    for (unsigned i = 0; i < store->count; ++i) {
        offset = encode_entry(&store->entries[i], offset, record);
        record += STORE_RECORD_BYTES;
    }
    uint32_t crc = crc32_update(UINT32_MAX, index + STORE_HEADER_BYTES, bytes);
    set_longword(index + 8, crc ^ UINT32_MAX);
    return document_write_all(fd, index, STORE_HEADER_BYTES + bytes);
}

/**
 * @brief Copy a pinned block through a fixed 512-byte near buffer.
 *
 * @param[in] fd Replacement file at the block's new offset.
 * @param[in] view Pinned resource view for the entire block.
 * @param[in] position Absolute position of the first byte in the replacement.
 * @return Zero on success or -1 with errno set.
 */
static int copy_view(int fd, const struct resource_view *view, uint32_t position) {
    uint8_t buffer[512];
    uint16_t offset = 0;
    while (offset < view->bytes) {
        unsigned bytes = view->bytes - offset;
        unsigned limit = sizeof buffer - ((position + offset) % sizeof buffer);
        if (bytes > limit)
            bytes = limit;
        if (resource_copy(view, offset, buffer, bytes) < 0 ||
            document_write_all(fd, buffer, bytes) < 0)
            return -1;
        offset += bytes;
    }
    return 0;
}

/**
 * @brief Reload a block with checksum verification and stream it to the replacement.
 *
 * @param[in] store Working snapshot.
 * @param[in] entry Block to copy.
 * @param[in] fd Replacement file at the block's new offset.
 * @param[in] position Absolute position of the first byte in the replacement.
 * @return Zero on success or -1 with errno set.
 */
static int write_block(const struct document_store *store, const struct store_entry *entry, int fd,
                       uint32_t position) {
    int handle = store_bind_block(store, entry);
    if (handle < 0)
        return -1;
    struct resource_view view;
    int result = resource_lock(handle, &view);
    if (result == 0) {
        result = copy_view(fd, &view, position);
        int error = errno;
        if (resource_unlock(handle) < 0 && !result)
            result = -1;
        else if (result < 0)
            errno = error;
    }
    int error = errno;
    if (resource_close(handle) < 0 && !result)
        return -1;
    if (result < 0)
        errno = error;
    return result;
}

/**
 * @brief Stream the working snapshot and offer cancellation before publication.
 *
 * @param[in] store Working snapshot.
 * @param[in] fd Empty replacement file.
 * @param[in] progress Optional progress callback.
 * @param[in] context Callback argument.
 * @return Zero on success or -1 with errno set.
 */
static int write_snapshot(const struct document_store *store, int fd, document_progress progress,
                          void *context) {
    if (write_index(store, fd) < 0)
        return -1;
    uint32_t position = STORE_HEADER_BYTES + store->count * STORE_RECORD_BYTES;
    for (unsigned i = 0;; ++i) {
        if (progress && progress(context, i, store->count)) {
            errno = EINTR;
            return -1;
        }
        if (i == store->count)
            return 0;
        const struct store_entry *entry = &store->entries[i];
        if (write_block(store, entry, fd, position) < 0)
            return -1;
        position += entry->range.bytes & ~STORE_STAGED;
    }
}

int store_publish(struct document_store *store, document_progress progress, void *context) {
    char temporary[CUPID16_PATH_MAX + 1u];
    int replacement = document_temporary(store->path, 'c', store->mode, temporary);
    if (replacement < 0)
        return -1;
    int result = write_snapshot(store, replacement, progress, context);
    if (result == 0) {
        sync();
        result = store->source < 0 ? rename_noreplace(temporary, store->path)
                                   : rename_if_current(temporary, store->path, store->source);
    }
    if (result < 0) {
        int error = errno;
        close(replacement);
        unlink(temporary);
        errno = error;
        return -1;
    }

    if (store->source >= 0)
        close(store->source);
    store->source = replacement;
    uint32_t offset = STORE_HEADER_BYTES + (uint32_t)store->count * STORE_RECORD_BYTES;
    for (unsigned i = 0; i < store->count; ++i) {
        struct resource_range *range = &store->entries[i].range;
        range->offset = offset;
        range->bytes &= ~STORE_STAGED;
        offset += range->bytes;
    }
    (void)store_clear_stage(store);
    store->changed = 0;
    return 0;
}
