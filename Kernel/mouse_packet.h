/**
 * @file mouse_packet.h
 * @brief Decode the three-byte Microsoft serial mouse protocol.
 */
#ifndef CUPID16_MOUSE_PACKET_H
#define CUPID16_MOUSE_PACKET_H

#include "../LibC/include/sys/video.h"

/** @brief Partial serial report. A zero count waits for the first byte. */
struct mouse_packet {
    uint8_t count;  ///< Bytes collected so far.
    uint8_t header; ///< Button levels and high movement bits.
    uint8_t x;      ///< Low six bits of horizontal movement.
};

/**
 * @brief Accept a serial byte, or discard an incomplete report after a loss.
 * @param[in,out] packet State for the byte stream.
 * @param[in] byte A UART byte or a negative value after data loss.
 * @param[out] result Motion and buttons when a report is complete.
 * @return One for a complete report, zero when more bytes are needed.
 */
int mouse_decode(struct mouse_packet *packet, int16_t byte, struct video_pointer *result);

#endif
