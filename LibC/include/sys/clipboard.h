/**
 * @file clipboard.h
 * @brief Snapshot data shared by native applications while Cupid16 is running.
 */
#ifndef CUPID16_SYS_CLIPBOARD_H
#define CUPID16_SYS_CLIPBOARD_H

#include <stdint.h>

#define CLIPBOARD_BYTES 2048u ///< Maximum bytes in one clipboard item.

/** @brief Data formats understood by the desktop and available to native clients. */
enum clipboard_format {
    CLIPBOARD_EMPTY,        ///< Clears the item when written with zero bytes.
    CLIPBOARD_TEXT,         ///< Printable ASCII, tabs and LF line breaks, without a terminator.
    CLIPBOARD_FILES,        ///< File list of clipboard_file records with absolute paths.
    CLIPBOARD_BITMAP,       ///< Small indexed bitmap with optional transparent pixels.
    CLIPBOARD_PRIVATE = 256 ///< First format ID for an application-defined payload.
};

#define CLIPBOARD_BITMAP_SIDE 32u   ///< Maximum bitmap width and height.
#define CLIPBOARD_BITMAP_HEADER 2u  ///< Width and height precede the pixel data.
#define CLIPBOARD_BITMAP_CLEAR 255u ///< Transparent pixel value.

/** @brief Bitmap layout using the default 16-color palette. */
struct clipboard_bitmap {
    uint8_t width;  ///< Pixel columns, from 1 through CLIPBOARD_BITMAP_SIDE.
    uint8_t height; ///< Pixel rows, from 1 through CLIPBOARD_BITMAP_SIDE.
    uint8_t pixels[CLIPBOARD_BITMAP_SIDE * CLIPBOARD_BITMAP_SIDE]; ///< Top-down row-major pixels.
};

/**
 * @brief Validate bitmap dimensions, length and palette indices before use.
 * @param[in] data Bitmap bytes starting with width and height.
 * @param[in] bytes Actual buffer length, including the header.
 * @return Nonzero for a complete bitmap using only palette indices or transparency.
 */
int clipboard_bitmap_valid(const void *data, uint16_t bytes);

/** @brief Operations that a source can offer and a target can accept. */
enum clipboard_effect {
    CLIPBOARD_COPY = 1, ///< The target uses a copy and the source stays in place.
    CLIPBOARD_MOVE = 2  ///< The source is removed only after the target accepts the data.
};

/** @brief Metadata that travels with a clipboard payload. */
struct clipboard_item {
    uint16_t format;   ///< A clipboard_format or application-defined ID.
    uint16_t bytes;    ///< Payload length. Zero only for an empty clipboard.
    uint16_t revision; ///< Snapshot revision. Zero on write permits unconditional replacement.
};

/** @brief Start of a CLIPBOARD_FILES payload. Integers are little endian. */
struct clipboard_file_list {
    uint16_t effect; ///< Copy or move for all records in the list.
    uint16_t count;  ///< Number of records following this header.
};

/** @brief One file identity, followed by its absolute pathname including the NUL terminator. */
struct clipboard_file {
    uint32_t inode;      ///< File ID on device at the time of copying.
    uint32_t size;       ///< Last observed length in bytes.
    uint32_t modified;   ///< Last observed modification time in seconds since the Unix epoch.
    uint16_t device;     ///< Source volume slot.
    uint16_t mode;       ///< Source type and mode bits, without following final symbolic links.
    uint16_t path_bytes; ///< Number of bytes in the following absolute pathname.
    uint16_t reserved;   ///< Must be zero.
};

/**
 * @brief Publish a copy of the payload or clear the clipboard.
 *
 * Storage belongs to the system until a replacement, a clear or reboot.
 * Caller buffers can be reused immediately. A failed write keeps the
 * previous item. Use the revision from a read for a conditional update.
 *
 * @param[in] item Metadata and optional expected revision.
 * @param[in] data Payload to copy, or null when clearing.
 * @return Zero on success or -1 with errno set. A stale revision yields EAGAIN.
 */
int clipboard_write(const struct clipboard_item *item, const void *data);

/**
 * @brief Read one complete snapshot, or inspect its metadata.
 *
 * Metadata and payload come from the same revision. A short buffer yields
 * ERANGE and leaves both outputs intact.
 *
 * @param[out] item Receives the chosen revision, format and payload length.
 * @param[out] data Caller-owned buffer, separate from item. May be null when capacity is zero.
 * @param[in] capacity Buffer size, or zero to request only metadata.
 * @return Copied byte count, zero for metadata or an empty item, or -1 with errno set.
 */
int clipboard_read(struct clipboard_item *item, void *data, uint16_t capacity);

/** @brief One format and the effects a drop site accepts for it. */
struct clipboard_acceptance {
    uint16_t format;  ///< Accepted format ID.
    uint16_t effects; ///< Bit mask of clipboard_effect values.
};

/**
 * @brief Negotiate a safe effect between the source and a drop site.
 * @param[in] format Offered clipboard format.
 * @param[in] offered Effects the source permits.
 * @param[in] target Target's accepted formats and effects.
 * @param[in] count Number of entries in target.
 * @return Copy or move, preferring copy when both are available, or zero for a refusal.
 */
uint16_t clipboard_negotiate(uint16_t format, uint16_t offered,
                             const struct clipboard_acceptance *target, uint16_t count);

#endif
