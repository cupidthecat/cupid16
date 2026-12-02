/**
 * @file clipboard.c
 * @brief Check shared data formats and match offers with accepted formats.
 */
#include <sys/clipboard.h>

int clipboard_bitmap_valid(const void *data, uint16_t bytes) {
    const uint8_t *bitmap = data;
    if (bytes < CLIPBOARD_BITMAP_HEADER)
        return 0;
    unsigned width = bitmap[0], height = bitmap[1];
    if (!width || width > CLIPBOARD_BITMAP_SIDE || !height || height > CLIPBOARD_BITMAP_SIDE ||
        bytes != CLIPBOARD_BITMAP_HEADER + width * height)
        return 0;
    for (unsigned i = CLIPBOARD_BITMAP_HEADER; i < bytes; ++i)
        if (bitmap[i] > 15 && bitmap[i] != CLIPBOARD_BITMAP_CLEAR)
            return 0;
    return 1;
}

uint16_t clipboard_negotiate(uint16_t format, uint16_t offered,
                             const struct clipboard_acceptance *target, uint16_t count) {
    uint16_t matches = 0;
    for (uint16_t i = 0; i < count; ++i)
        if (target[i].format == format)
            matches |= target[i].effects;
    matches &= offered;
    if (matches & CLIPBOARD_COPY)
        return CLIPBOARD_COPY;
    return matches & CLIPBOARD_MOVE;
}
