/**
 * @file mouse_packet.h
 * @brief Decode Microsoft serial and standard PS/2 mouse reports.
 */
#ifndef CUPID16_MOUSE_PACKET_H
#define CUPID16_MOUSE_PACKET_H

#include "../../../LibC/include/sys/video.h"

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

/**
 * @brief Translate a complete PS/2 report into screen motion and button levels.
 * @param[in] report Status, X and Y bytes delivered by the BIOS.
 * @param[out] result Relative motion and button levels. An overflowing axis reports zero motion.
 */
void mouse_decode_ps2(const uint8_t report[3], struct video_pointer *result);

#endif
