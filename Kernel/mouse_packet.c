/**
 * @file mouse_packet.c
 * @brief Recover packet framing and expand relative movement and button levels.
 */
#include "mouse_packet.h"

/** @brief Extend an eight-bit signed movement value without relying on char signedness. */
static int16_t signed_motion(uint8_t value) {
    return value < 128u ? value : (int16_t)value - 256;
}

int mouse_decode(struct mouse_packet *packet, int16_t byte, struct video_pointer *result) {
    if (byte < 0) {
        packet->count = 0;
    } else if (byte & 0x40) {
        packet->header = byte;
        packet->count = 1;
    } else if (packet->count == 1) {
        packet->x = byte & 0x3f;
        packet->count = 2;
    } else if (packet->count == 2) {
        uint8_t header = packet->header;
        result->dx = signed_motion(((header & 3u) << 6) | packet->x);
        result->dy = signed_motion(((header & 12u) << 4) | (byte & 0x3f));
        result->buttons =
            ((header >> 5) & VIDEO_BUTTON_LEFT) | ((header >> 3) & VIDEO_BUTTON_RIGHT);
        packet->count = 0;
        return 1;
    }
    return 0;
}
