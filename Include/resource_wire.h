/**
 * @file resource_wire.h
 * @brief Internal ABI for requests to the resource cache.
 */
#ifndef CUPID16_RESOURCE_WIRE_H
#define CUPID16_RESOURCE_WIRE_H

#include <stdint.h>

/** @brief One payload range from a validated bundle directory. */
struct resource_range {
    uint32_t offset;   ///< Byte offset in the backing file.
    uint32_t checksum; ///< CRC-32 of the payload.
    uint16_t bytes;    ///< Payload length, from 1 through 65535.
};

/** @brief Operations on an already-open resource handle. */
enum resource_command {
    RESOURCE_LOCK,
    RESOURCE_UNLOCK,
    RESOURCE_DISCARD,
    RESOURCE_CLOSE,
    RESOURCE_COMPACT
};

#endif
