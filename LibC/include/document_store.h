/**
 * @file document_store.h
 * @brief File-backed storage for native documents larger than one segment.
 */
#ifndef CUPID16_DOCUMENT_STORE_H
#define CUPID16_DOCUMENT_STORE_H

#include <sys/resource.h>

#define DOCUMENT_BLOCK_LIMIT 128u  ///< Maximum live block IDs per document.
#define DOCUMENT_BLOCK_BYTES 4096u ///< Maximum byte length of one block.
#define DOCUMENT_CACHE_LIMIT 3u    ///< Resource handles retained per open document.

/** @brief Process-owned index and working state of an open document. */
struct document_store;

/** @brief Index entry returned without pinning or reading its data. */
struct document_block {
    uint16_t id;    ///< Stable nonzero block identifier chosen by the application.
    uint16_t bytes; ///< Byte length from 1 through DOCUMENT_BLOCK_BYTES.
    uint8_t dirty;  ///< Nonzero if this version has yet to be saved.
};

/**
 * @brief Report completed save work and optionally cancel before publication.
 *
 * @param[in] context Caller argument from document_store_save.
 * @param[in] written Number of blocks already written to the replacement file.
 * @param[in] total Number of blocks in the replacement file.
 * @return Nonzero to cancel with EINTR, or zero to continue.
 * @note The callback must return normally and must not reenter this store.
 */
typedef int (*document_progress)(void *context, uint16_t written, uint16_t total);

/**
 * @brief Open a regular C16D file and validate its complete index.
 *
 * Payloads are checked when first locked. Edits use a separate sibling file.
 *
 * @param[in] path NUL-terminated pathname with a regular file at its final component.
 * @return An owned store, or null with errno set.
 */
struct document_store *document_store_open(const char *path);

/**
 * @brief Start a new empty store at an unused pathname.
 *
 * The document name appears at the first successful save.
 *
 * @param[in] path NUL-terminated destination pathname.
 * @return An owned store, or null with errno set.
 */
struct document_store *document_store_create(const char *path);

/**
 * @brief Release a store and discard pending edits.
 *
 * @param[in,out] store Owned open store.
 * @return Zero on success or -1 with errno set. If the store has a pinned
 *     view or a save in progress, EBUSY leaves the store open. A filesystem
 *     error during cleanup can leave a temporary file after the store closes.
 */
int document_store_close(struct document_store *store);

/**
 * @brief Return the current store index entry at an ordinal position.
 *
 * @param[in] store Open store.
 * @param[in] index Zero-based position in ascending ID order.
 * @param[out] block Receives the ID, length and dirty state on success.
 * @return One for an entry, zero at the end, or -1 with errno set.
 */
int document_store_entry(const struct document_store *store, uint16_t index,
                         struct document_block *block);

/**
 * @brief Check whether the working index has unsaved changes.
 *
 * @param[in] store Open store.
 * @return Nonzero if the store needs saving.
 */
int document_store_dirty(const struct document_store *store);

/**
 * @brief Pin the current version of a block and obtain its read-only view.
 *
 * The view can be used with resource_copy through its matching unlock.
 * Locking an already pinned ID or exhausting the store's pins returns EBUSY.
 * A checksum failure returns EIO for the requested ID.
 *
 * @param[in,out] store Open store.
 * @param[in] id Nonzero ID in the working index.
 * @param[out] view Receives the borrowed segment and byte length on success.
 * @return Zero on success or -1 with errno set.
 */
int document_store_lock(struct document_store *store, uint16_t id, struct resource_view *view);

/**
 * @brief End one borrow of a document block.
 *
 * @param[in,out] store Open store.
 * @param[in] id ID with an outstanding borrow.
 * @return Zero on success or -1 with errno set.
 */
int document_store_unlock(struct document_store *store, uint16_t id);

/**
 * @brief Release the optional cached copy of an unlocked document block.
 *
 * The block remains in the working index, including any pending edits.
 *
 * @param[in,out] store Open store.
 * @param[in] id Existing ID in the working index.
 * @return Zero on success or -1 with errno set. A pinned block yields EBUSY.
 */
int document_store_evict(struct document_store *store, uint16_t id);

/**
 * @brief Stage a new or replacement block, preserving its ID.
 *
 * On failure the working version of the block remains intact.
 *
 * @param[in,out] store Open store.
 * @param[in] id Nonzero ID. The target block must be unlocked.
 * @param[in] data Near buffer holding the new contents.
 * @param[in] bytes Valid bytes in data, from 1 through DOCUMENT_BLOCK_BYTES.
 * @return Zero on success or -1 with errno set.
 */
int document_store_put(struct document_store *store, uint16_t id, const void *data, uint16_t bytes);

/**
 * @brief Stage removal of one block.
 *
 * @param[in,out] store Open store.
 * @param[in] id Existing, unlocked block ID to remove from the working index.
 * @return Zero on success or -1 with errno set.
 */
int document_store_remove(struct document_store *store, uint16_t id);

/**
 * @brief Publish the complete working document after all its data is written.
 *
 * Pending edits remain available after failure or cancellation. EAGAIN means
 * that another writer replaced or removed the opened document. EEXIST means
 * the new document's destination is now in use. A pinned view yields EBUSY.
 *
 * @param[in,out] store Open store.
 * @param[in] progress Optional callback, or null for a synchronous save without updates.
 * @param[in] context Passed through to progress.
 * @return Zero on success or -1 with errno set.
 */
int document_store_save(struct document_store *store, document_progress progress, void *context);

#endif
