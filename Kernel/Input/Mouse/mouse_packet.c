/**
 * @file mouse_packet.c
 * @brief Recover packet framing and expand relative movement and button levels.
 */
#include "mouse_packet.h"

void mouse_decode_ps2(const uint8_t report[3], struct video_pointer *result) {
    uint8_t status = report[0];
    int16_t x = (int16_t)report[1] - ((status & 0x10) ? 256 : 0);
    int16_t y = (int16_t)report[2] - ((status & 0x20) ? 256 : 0);
    result->dx = (status & 0x40) ? 0 : x;
    result->dy = (status & 0x80) ? 0 : -y;
    result->buttons = status & (VIDEO_BUTTON_LEFT | VIDEO_BUTTON_RIGHT | VIDEO_BUTTON_MIDDLE);
}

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
