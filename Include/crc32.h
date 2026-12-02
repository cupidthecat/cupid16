/**
 * @file crc32.h
 * @brief Incremental CRC-32 over a near-memory span.
 */
#ifndef CUPID16_CRC32_H
#define CUPID16_CRC32_H

#include <stdint.h>

/**
 * @brief Update the reflected CRC-32 used for native files and resources.
 *
 * @param[in] crc Running state, initially UINT32_MAX.
 * @param[in] data Consecutive bytes to add.
 * @param[in] bytes Number of bytes to read.
 * @return Updated state. XOR it with UINT32_MAX after the final span.
 */
static inline uint32_t crc32_update(uint32_t crc, const uint8_t *data, uint16_t bytes) {
    static const uint32_t nibble[16] = {
        0x00000000UL, 0x1db71064UL, 0x3b6e20c8UL, 0x26d930acUL, 0x76dc4190UL, 0x6b6b51f4UL,
        0x4db26158UL, 0x5005713cUL, 0xedb88320UL, 0xf00f9344UL, 0xd6d6a3e8UL, 0xcb61b38cUL,
        0x9b64c2b0UL, 0x86d3d2d4UL, 0xa00ae278UL, 0xbdbdf21cUL,
    };
    while (bytes--) {
        crc ^= *data++;
        crc = (crc >> 4) ^ nibble[crc & 15u];
        crc = (crc >> 4) ^ nibble[crc & 15u];
    }
    return crc;
}

#endif
