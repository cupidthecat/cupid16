/**
 * @file book.h
 * @brief Named clipboard items and their on-disk collection.
 */
#ifndef CUPID16_CLIPBOOK_BOOK_H
#define CUPID16_CLIPBOOK_BOOK_H

#include <sys/clipboard.h>

#define CLIP_NAME_MAX 32u  ///< Printable characters in a clip name.
#define CLIP_COUNT_MAX 32u ///< Items in one collection.

/** @brief List entry that can be read without loading its payload. */
struct clip_entry {
    uint16_t id;                   ///< Document block containing the payload.
    uint16_t format;               ///< Clipboard format.
    uint16_t bytes;                ///< Length of the payload block.
    char name[CLIP_NAME_MAX + 1u]; ///< User-assigned name.
    uint8_t reserved;              ///< Zero in this version of the collection.
};

/** @brief The list stored in the first document block. */
struct clip_index {
    char magic[4];                             ///< Collection identifier and version.
    uint16_t count;                            ///< Number of active list entries.
    struct clip_entry entries[CLIP_COUNT_MAX]; ///< Items in list order.
};

/** @brief Open collection containing the list and access to independent payload blocks. */
struct clip_book {
    const char *path;             ///< Borrowed collection pathname.
    struct document_store *store; ///< Owned store, with no pinned blocks between calls.
    struct clip_index index;      ///< Last saved list.
};

/**
 * @brief Open a collection, or start a new one if its path is unused.
 * @param[out] book Collection state. Its store is null on failure.
 * @param[in] path NUL-terminated path that must outlive the collection.
 * @return Zero on success or -1 with errno set.
 */
int clip_book_open(struct clip_book *book, const char *path);

/**
 * @brief Close an open collection and release its resources.
 * @param[in,out] book Collection state.
 */
void clip_book_close(struct clip_book *book);

/**
 * @brief Load and validate only the requested item, releasing its block after the copy.
 * @param[in,out] book Open collection.
 * @param[in] row Zero-based list position.
 * @param[out] data Caller buffer with room for CLIPBOARD_BYTES bytes.
 * @return Zero on success or -1 with errno set.
 */
int clip_book_read(struct clip_book *book, unsigned row, void *data);

/**
 * @brief Validate text or bitmap bytes before saving, previewing or publishing them.
 * @param[in] format Offered clipboard format.
 * @param[in] bytes Actual length of data.
 * @param[in] data Payload to validate.
 * @return Nonzero when supported and well formed.
 */
int clip_book_accepts(uint16_t format, uint16_t bytes, const void *data);

/**
 * @brief Append a named item and publish the updated collection in one save.
 * @param[in,out] book Open collection.
 * @param[in] name Printable ASCII name of one to CLIP_NAME_MAX characters.
 * @param[in] item Clipboard format and payload length.
 * @param[in] data Payload of item->bytes bytes.
 * @return Zero on success or -1 with errno set. Failure reloads the published list.
 */
int clip_book_add(struct clip_book *book, const char *name, const struct clipboard_item *item,
                  const void *data);

/**
 * @brief Change only the name of a stored item.
 * @param[in,out] book Open collection.
 * @param[in] row Zero-based list position.
 * @param[in] name Printable ASCII name of one to CLIP_NAME_MAX characters.
 * @return Zero on success or -1 with errno set. Failure reloads the published list.
 */
int clip_book_rename(struct clip_book *book, unsigned row, const char *name);

/**
 * @brief Remove an item and its payload in one save.
 * @param[in,out] book Open collection.
 * @param[in] row Zero-based list position.
 * @return Zero on success or -1 with errno set. Failure reloads the published list.
 */
int clip_book_delete(struct clip_book *book, unsigned row);

#endif
