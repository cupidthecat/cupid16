/**
 * @file book.c
 * @brief Keep a small index and store each clip in its own document block.
 */
#include "book.h"

#include <document_store.h>
#include <errno.h>
#include <stddef.h>
#include <string.h>

#define INDEX_ID 1u ///< Document block reserved for the list.
#define INDEX_HEADER_BYTES offsetof(struct clip_index, entries)

static const char magic[] = {'C', '1', '6', 'C'};
_Static_assert(INDEX_HEADER_BYTES == 6 && sizeof(struct clip_entry) == 40,
               "Unexpected clip collection layout");

/**
 * @brief Check one bounded, printable list name.
 * @param[in] name Name within a buffer of at least CLIP_NAME_MAX + 1 bytes, or a shorter string.
 * @return Length, or zero for an invalid name.
 */
static unsigned name_length(const char *name) {
    unsigned i = 0;
    while (i <= CLIP_NAME_MAX && name[i]) {
        if ((uint8_t)name[i] < 32 || (uint8_t)name[i] > 126)
            return 0;
        ++i;
    }
    return i <= CLIP_NAME_MAX ? i : 0;
}

int clip_book_accepts(uint16_t format, uint16_t bytes, const void *data) {
    if (!bytes || bytes > CLIPBOARD_BYTES)
        return 0;
    if (format == CLIPBOARD_BITMAP)
        return clipboard_bitmap_valid(data, bytes);
    if (format != CLIPBOARD_TEXT)
        return 0;
    const uint8_t *text = data;
    for (unsigned i = 0; i < bytes; ++i) {
        unsigned ch = text[i];
        if (ch != '\n' && ch != '\t' && (ch < 32 || ch > 126))
            return 0;
    }
    return 1;
}

/**
 * @brief Copy a complete stored block without retaining a memory pin or cache entry.
 * @param[in] store Open collection store.
 * @param[in] id Block to load.
 * @param[out] data Destination buffer.
 * @param[in] capacity Destination capacity in bytes.
 * @return Copied byte count or -1 with errno set.
 */
static int read_block(struct document_store *store, unsigned id, void *data, unsigned capacity) {
    struct resource_view view;
    if (document_store_lock(store, id, &view) < 0)
        return -1;
    int result = -1;
    if (view.bytes > capacity)
        errno = EIO;
    else if (resource_copy(&view, 0, data, view.bytes) == 0)
        result = view.bytes;
    int reason = errno;
    document_store_unlock(store, id);
    document_store_evict(store, id);
    if (result < 0)
        errno = reason;
    return result;
}

/**
 * @brief Check the list against the document's block table without reading any payloads.
 * @param[in] book Collection containing the decoded index.
 * @param[in] bytes Actual number of bytes returned for the index block.
 * @return Nonzero if the list and document block table agree.
 */
static int valid_index(const struct clip_book *book, int bytes) {
    const struct clip_index *index = &book->index;
    if (bytes < (int)INDEX_HEADER_BYTES || memcmp(index->magic, magic, sizeof magic) ||
        index->count > CLIP_COUNT_MAX ||
        (unsigned)bytes != INDEX_HEADER_BYTES + index->count * sizeof(struct clip_entry))
        return 0;
    uint16_t lengths[CLIP_COUNT_MAX] = {0};
    struct document_block block;
    for (unsigned i = 1; i <= index->count; ++i) {
        if (document_store_entry(book->store, i, &block) != 1 || block.id < 2 ||
            block.id >= 2 + CLIP_COUNT_MAX)
            return 0;
        lengths[block.id - 2u] = block.bytes;
    }
    if (document_store_entry(book->store, index->count + 1u, &block) != 0)
        return 0;
    for (unsigned i = 0; i < index->count; ++i) {
        const struct clip_entry *entry = &index->entries[i];
        if (entry->id < 2 || entry->id >= 2 + CLIP_COUNT_MAX || !entry->bytes ||
            entry->bytes > CLIPBOARD_BYTES || lengths[entry->id - 2u] != entry->bytes ||
            (entry->format != CLIPBOARD_TEXT && entry->format != CLIPBOARD_BITMAP) ||
            !name_length(entry->name) || entry->reserved)
            return 0;
        lengths[entry->id - 2u] = 0;
    }
    return 1;
}

int clip_book_open(struct clip_book *book, const char *path) {
    book->path = path;
    memset(&book->index, 0, sizeof book->index);
    book->store = document_store_open(path);
    if (book->store) {
        int bytes = read_block(book->store, INDEX_ID, &book->index, sizeof book->index);
        if (valid_index(book, bytes))
            return 0;
        clip_book_close(book);
        errno = EIO;
        return -1;
    }
    if (errno != ENOENT || !(book->store = document_store_create(path)))
        return -1;
    memcpy(book->index.magic, magic, sizeof magic);
    return 0;
}

void clip_book_close(struct clip_book *book) {
    if (book->store)
        document_store_close(book->store);
    book->store = 0;
    book->index.count = 0;
}

int clip_book_read(struct clip_book *book, unsigned row, void *data) {
    if (row >= book->index.count) {
        errno = EINVAL;
        return -1;
    }
    const struct clip_entry *entry = &book->index.entries[row];
    int bytes = read_block(book->store, entry->id, data, CLIPBOARD_BYTES);
    if (bytes == (int)entry->bytes && clip_book_accepts(entry->format, entry->bytes, data))
        return 0;
    errno = EIO;
    return -1;
}

/**
 * @brief Save the updated index, or discard pending changes and reload the published version.
 * @param[in,out] book Collection with edits staged.
 * @param[in] staged Whether staging the corresponding payload change succeeded.
 * @return Zero on success or -1 with the original write error.
 */
static int publish(struct clip_book *book, int staged) {
    unsigned bytes = INDEX_HEADER_BYTES + book->index.count * sizeof(struct clip_entry);
    if (staged && document_store_put(book->store, INDEX_ID, &book->index, bytes) == 0 &&
        document_store_save(book->store, 0, 0) == 0)
        return 0;
    int reason = errno;
    clip_book_close(book);
    clip_book_open(book, book->path);
    errno = reason;
    return -1;
}

int clip_book_add(struct clip_book *book, const char *name, const struct clipboard_item *item,
                  const void *data) {
    unsigned length = name_length(name);
    if (!book->store || !length || !clip_book_accepts(item->format, item->bytes, data)) {
        errno = EINVAL;
        return -1;
    }
    if (book->index.count == CLIP_COUNT_MAX) {
        errno = ENOSPC;
        return -1;
    }
    uint8_t used[CLIP_COUNT_MAX] = {0};
    for (unsigned i = 0; i < book->index.count; ++i)
        used[book->index.entries[i].id - 2u] = 1;
    unsigned slot = 0;
    while (used[slot])
        ++slot;
    struct clip_entry *entry = &book->index.entries[book->index.count++];
    *entry = (struct clip_entry){slot + 2u, item->format, item->bytes, {0}, 0};
    memcpy(entry->name, name, length);
    return publish(book, document_store_put(book->store, entry->id, data, entry->bytes) == 0);
}

int clip_book_rename(struct clip_book *book, unsigned row, const char *name) {
    unsigned length = name_length(name);
    if (row >= book->index.count || !length) {
        errno = EINVAL;
        return -1;
    }
    struct clip_entry *entry = &book->index.entries[row];
    memset(entry->name, 0, sizeof entry->name);
    memcpy(entry->name, name, length);
    return publish(book, 1);
}

int clip_book_delete(struct clip_book *book, unsigned row) {
    if (row >= book->index.count) {
        errno = EINVAL;
        return -1;
    }
    unsigned id = book->index.entries[row].id;
    --book->index.count;
    for (unsigned i = row; i < book->index.count; ++i)
        book->index.entries[i] = book->index.entries[i + 1u];
    return publish(book, document_store_remove(book->store, id) == 0);
}
