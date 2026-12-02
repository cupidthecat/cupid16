/**
 * @file store_internal.h
 * @brief Working directory, resource pins and file I/O for C16D documents.
 */
#ifndef CUPID16_DOCUMENT_STORE_INTERNAL_H
#define CUPID16_DOCUMENT_STORE_INTERNAL_H

#include "../../Include/resource_wire.h"
#include <document_store.h>
#include <sys/types.h>

#define STORE_HEADER_BYTES 16u ///< C16D fixed header size.
#define STORE_RECORD_BYTES 12u ///< C16D serialized index entry size.
#define STORE_STAGED 0x8000u   ///< A working block resides in the staging file.
#define STORE_TEMP_BYTES 12u   ///< Temporary leaf bytes including the terminator.

_Static_assert(DOCUMENT_BLOCK_BYTES < STORE_STAGED, "The staging flag must fit outside the length");

/** @brief One working index record, stored in ascending ID order. */
struct store_entry {
    struct resource_range range; ///< File range. STORE_STAGED in bytes selects the staging file.
    uint16_t id;                 ///< Nonzero stable block ID.
};

/** @brief A retained resource handle and its optional active borrower. */
struct store_cache {
    uint16_t id;     ///< ID represented by this cache slot.
    uint16_t handle; ///< Kernel handle, or zero for an empty slot.
    uint8_t pinned;  ///< Nonzero until the caller releases the view.
};

/** @brief Process-local state and capacity reserved for a complete index. */
struct document_store {
    struct store_entry entries[DOCUMENT_BLOCK_LIMIT]; ///< Working index.
    struct store_cache cache[DOCUMENT_CACHE_LIMIT];   ///< Bounded far-block cache.
    off_t stage_end;                                  ///< End of successful staged writes.
    int source;                                       ///< Saved snapshot descriptor, or -1.
    int stage;                                        ///< Working version descriptor, or -1.
    mode_t mode;                                      ///< Mode for the next published file.
    uint16_t count;                                   ///< Number of live index records.
    uint8_t next_slot;                                ///< Next eviction candidate.
    uint8_t changed;                                  ///< Working document is unsaved.
    uint8_t publishing;                               ///< Save or progress callback is active.
    char stage_leaf[STORE_TEMP_BYTES];                ///< Name of the staging file, if any.
    char path[];                                      ///< Absolute destination pathname.
};

/**
 * @brief Read and verify a document's full index from its backing descriptor.
 *
 * @param[in,out] store Store with the source descriptor open.
 * @param[in] length Byte size of the source file.
 * @return Zero on success or -1 with errno set.
 */
int store_read_index(struct document_store *store, off_t length);

/**
 * @brief Append an edited block before updating the working index.
 *
 * @param[in,out] store Open store.
 * @param[in] data Near source buffer.
 * @param[in] bytes Number of valid bytes in data.
 * @param[out] range Receives the staged offset, CRC and length on success.
 * @return Zero on success or -1 with errno set.
 */
int store_stage(struct document_store *store, const void *data, uint16_t bytes,
                struct resource_range *range);

/**
 * @brief Assemble and publish the working snapshot.
 *
 * @param[in,out] store Store with no active view pins.
 * @param[in] progress Optional prepublication progress callback.
 * @param[in] context Callback argument.
 * @return Zero on success or -1 with errno set.
 */
int store_publish(struct document_store *store, document_progress progress, void *context);

/**
 * @brief Retain the file version selected by a working index entry.
 *
 * @param[in] store Open store.
 * @param[in] entry Live entry in the working index.
 * @return Positive resource handle or -1 with errno set.
 */
int store_bind_block(const struct document_store *store, const struct store_entry *entry);

/**
 * @brief Release the scratch descriptor and delete its name.
 *
 * @param[in,out] store Open store with no cached staging handles.
 * @return Zero on success or -1 with errno set.
 */
int store_clear_stage(struct document_store *store);

/**
 * @brief Bind a verified range to the kernel's shared resource cache.
 *
 * @param[in] descriptor Open regular file containing the range.
 * @param[in] range Byte interval and its expected checksum.
 * @return Positive kernel handle or -1 with errno set.
 */
int __resource_bind(int descriptor, const struct resource_range *range);

#endif
