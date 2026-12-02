/**
 * @file clipboard.c
 * @brief Copy clipboard data into movable conventional memory owned by the kernel.
 */
#include "clipboard.h"
#include "../../LibC/include/errno.h"
#include "../Resources/cache.h"
#include "../arena.h"

#define CLIPBOARD_OWNER 0x4342u ///< Arena owner tag for the clipboard payload.

static struct clipboard_item current;
static arena_handle payload;

/**
 * @brief Copy between different 16-bit data segments.
 * @param[in] destination Destination segment.
 * @param[in] to Writable offset in destination.
 * @param[in] source Source segment.
 * @param[in] from Readable offset in source.
 * @param[in] count Byte count in both validated spans.
 */
extern void exec_copy_between(uint16_t destination, uint16_t to, uint16_t source, uint16_t from,
                              uint16_t count);

/**
 * @brief Copy the metadata header from kernel memory to an application.
 * @param[in] segment Target segment.
 * @param[in] offset Validated output offset.
 * @param[in] data Kernel metadata record.
 * @param[in] count Byte length of the record.
 */
extern void exec_copy_to(uint16_t segment, uint16_t offset, const void *data, uint16_t count);

int16_t clipboard_store(const struct clipboard_item *offer, uint16_t segment, uint16_t data) {
    if (offer->revision && offer->revision != current.revision)
        return -EAGAIN;
    uint16_t bytes = offer->bytes, format = offer->format;
    if (format == CLIPBOARD_EMPTY) {
        if (bytes)
            return -EINVAL;
        if (payload)
            arena_release_movable(&kernel_arena, payload, CLIPBOARD_OWNER);
        payload = 0;
    } else {
        if (!bytes || bytes > CLIPBOARD_BYTES ||
            (format > CLIPBOARD_BITMAP && format < CLIPBOARD_PRIVATE))
            return -EINVAL;
        if (!payload) {
            payload = arena_alloc_movable(&kernel_arena, CLIPBOARD_BYTES / 16u, CLIPBOARD_OWNER);
            if (!payload) {
                resource_reclaim();
                payload =
                    arena_alloc_movable(&kernel_arena, CLIPBOARD_BYTES / 16u, CLIPBOARD_OWNER);
            }
            if (!payload)
                return -ENOMEM;
        }
        uint16_t pinned = arena_lock(&kernel_arena, payload, CLIPBOARD_OWNER);
        if (!pinned)
            return -EIO;
        exec_copy_between(pinned, 0, segment, data, bytes);
        arena_unlock(&kernel_arena, payload, CLIPBOARD_OWNER);
    }
    current.bytes = bytes;
    current.format = format;
    if (++current.revision == 0)
        ++current.revision;
    return 0;
}

int16_t clipboard_fetch(uint16_t segment, uint16_t item, uint16_t data, uint16_t capacity) {
    uint16_t bytes = capacity ? current.bytes : 0;
    if (bytes > capacity)
        return -ERANGE;
    if (bytes) {
        uint16_t pinned = arena_lock(&kernel_arena, payload, CLIPBOARD_OWNER);
        if (!pinned)
            return -EIO;
        exec_copy_between(segment, data, pinned, 0, bytes);
        arena_unlock(&kernel_arena, payload, CLIPBOARD_OWNER);
    }
    exec_copy_to(segment, item, &current, sizeof current);
    return bytes;
}
