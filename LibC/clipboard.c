/**
 * @file clipboard.c
 * @brief Match clipboard offers with a client's accepted formats.
 */
#include <sys/clipboard.h>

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
