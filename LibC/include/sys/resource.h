/**
 * @file resource.h
 * @brief Open, pin and share assets from native resource bundles.
 */
#ifndef CUPID16_SYS_RESOURCE_H
#define CUPID16_SYS_RESOURCE_H

#include <stdint.h>

/** @brief Asset types named in a version 1 bundle. */
enum resource_kind {
    RESOURCE_FONT = 1, ///< Font metrics followed by glyph scanlines.
    RESOURCE_ICON,     ///< Icon artwork.
    RESOURCE_POINTER,  ///< Pointer artwork and its hotspot.
    RESOURCE_STRING,   ///< Application text.
    RESOURCE_BITMAP,   ///< Bitmap data.
    RESOURCE_LAYOUT    ///< Application layout data.
};

/** @brief Metadata read from a bundle's directory. */
struct resource_info {
    uint16_t kind;  ///< A resource_kind value.
    uint16_t bytes; ///< Number of payload bytes.
};

/** @brief Borrowed read-only span in conventional memory. */
struct resource_view {
    uint16_t segment; ///< Segment of the first byte, at offset zero.
    uint16_t bytes;   ///< Span length. Bytes beyond this length are unspecified.
};

/**
 * @brief Open an asset by bundle path and ID without loading its payload.
 * @param[in] path Path to a native resource bundle.
 * @param[in] id Nonzero ID in that bundle.
 * @param[out] info Optional kind and size on success.
 * @return Positive process-local handle or -1 with errno set.
 */
int resource_open(const char *path, uint16_t id, struct resource_info *info);

/**
 * @brief Load the asset if needed and pin its segment.
 * @param[in] handle Handle issued to the caller.
 * @param[out] view Borrowed read-only span valid through the matching unlock.
 * @return Zero or -1 with errno set.
 * @note Real mode cannot enforce write protection on the borrowed segment.
 */
int resource_lock(uint16_t handle, struct resource_view *view);

/**
 * @brief Copy bytes from a locked far span to a near application buffer.
 * @param[in] view Borrowed span from a current lock.
 * @param[in] offset Byte offset within the span.
 * @param[out] output Near buffer for the requested bytes.
 * @param[in] bytes Number of bytes to copy.
 * @return Zero or -1 with errno set.
 */
int resource_copy(const struct resource_view *view, uint16_t offset, void *output, uint16_t bytes);

/**
 * @brief Drop one lock and end the corresponding borrow.
 * @param[in] handle Handle with an outstanding lock.
 * @return Zero or -1 with errno set.
 */
int resource_unlock(uint16_t handle);

/**
 * @brief Drop the cached payload while retaining its open backing file.
 * @param[in] handle Handle issued to the caller.
 * @return Zero or -1 with errno set. EBUSY means an owner still holds a lock.
 */
int resource_discard(uint16_t handle);

/**
 * @brief Close an unlocked handle and release backing storage after the last close.
 * @param[in] handle Handle issued to the caller.
 * @return Zero or -1 with errno set.
 */
int resource_close(uint16_t handle);

/**
 * @brief Compact movable conventional memory around fixed and pinned blocks.
 * @return Zero or -1 with errno set.
 */
int resource_compact(void);

#endif
