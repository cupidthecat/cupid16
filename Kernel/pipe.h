/**
 * @file pipe.h
 * @brief Describes pending transfers and reference counts for pipe endpoints.
 */

#ifndef CUPID16_PIPE_H
#define CUPID16_PIPE_H

#include <stdint.h>

/**
 * @brief Internal result requesting a retry after an endpoint changes.
 */
#define PIPE_PENDING INT16_MIN

/**
 * @brief End of the pipe used by a descriptor or transfer.
 */
enum pipe_direction {
    PIPE_READ, ///< Consume buffered data.
    PIPE_WRITE ///< Produce buffered data.
};

/**
 * @brief Transfer retained by the scheduler while a pipe operation waits.
 */
struct pipe_io {
    uint16_t segment;  ///< Application data segment.
    uint16_t offset;   ///< First byte of the application buffer.
    uint16_t count;    ///< Requested transfer length in bytes.
    uint16_t done;     ///< Bytes already copied during a partial write.
    uint8_t slot;      ///< Index in the kernel pipe table.
    uint8_t direction; ///< Read or write endpoint.
};

/**
 * @brief Reserve a pipe with one reader and one writer.
 *
 * @return Pipe slot or -ENFILE if all slots are occupied.
 */
int16_t pipe_create(void);

/**
 * @brief Retain an endpoint when copying a descriptor.
 *
 * @param[in] slot Live pipe slot.
 * @param[in] direction Endpoint being retained.
 */
void pipe_hold(uint8_t slot, enum pipe_direction direction);

/**
 * @brief Release an endpoint reference. The last drop closes that end.
 *
 * @param[in] slot Live pipe slot.
 * @param[in] direction Endpoint with an outstanding reference.
 */
void pipe_drop(uint8_t slot, enum pipe_direction direction);

/**
 * @brief Read the shared nonblocking setting for a live pipe end.
 * @param[in] slot Live pipe slot.
 * @param[in] direction End whose setting is requested.
 * @return One when a new operation on that end should return without waiting.
 */
uint8_t pipe_nonblocking(uint8_t slot, enum pipe_direction direction);

/**
 * @brief Set nonblocking mode on a pipe end and all its descriptors.
 * @param[in] slot Live pipe slot.
 * @param[in] direction End receiving the setting.
 * @param[in] enabled Nonzero to make new operations return without waiting.
 */
void pipe_set_nonblocking(uint8_t slot, enum pipe_direction direction, uint16_t enabled);

/**
 * @brief Transfer bytes through a validated user buffer.
 *
 * @param[in,out] io Request with segment, offset, length and direction. A
 *     partial write records the bytes already accepted.
 * @return Byte count, zero at EOF, -EPIPE for a write with no reader and no
 *     progress, or PIPE_PENDING to wait.
 */
int16_t pipe_transfer(struct pipe_io *io);

#endif
