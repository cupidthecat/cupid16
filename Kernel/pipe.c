/**
 * @file pipe.c
 * @brief Buffers foreground process I/O between pipe endpoints.
 */

#include "pipe.h"

/**
 * @brief Maximum simultaneously allocated kernel pipes.
 */
#define PIPE_SLOTS 4u
/**
 * @brief Capacity of each circular pipe buffer in bytes.
 */
#define PIPE_BYTES 80u
/**
 * @brief The system has no free open-file or pipe slots.
 */
#define ENFILE 23
/**
 * @brief All read endpoints of the pipe have closed.
 */
#define EPIPE 32

/**
 * @brief Circular byte buffer shared by all references to a pipe.
 */
struct pipe {
    uint8_t bytes[PIPE_BYTES]; ///< Queued bytes, possibly wrapped.
    uint16_t tail,             ///< Index of the oldest unread byte.
    length;                ///< Number of bytes queued.
    uint8_t readers,           ///< Live references to the read end.
    writers;               ///< Live references to the write end.
    uint8_t nonblocking;   ///< One flag per end, shared by its descriptors.
};

/**
 * @brief Pipe slots shared by foreground processes.
 */
static struct pipe pipes[PIPE_SLOTS];

/**
 * @brief Copy bytes from the pipe ring into the reader buffer.
 *
 * @param[in] segment Destination segment address.
 * @param[in] offset Destination byte offset.
 * @param[in] data Kernel source buffer.
 * @param[in] count Number of bytes to copy.
 */
extern void exec_copy_to(uint16_t segment, uint16_t offset, const void *data, uint16_t count);
/**
 * @brief Copy bytes from the writer buffer into the pipe ring.
 *
 * @param[out] data Kernel destination buffer.
 * @param[in] segment Source segment.
 * @param[in] offset Source byte offset.
 * @param[in] count Number of bytes to copy.
 */
extern void exec_copy_from(void *data, uint16_t segment, uint16_t offset, uint16_t count);

int16_t pipe_create(void)
{
    uint16_t slot;

    for (slot = 0; slot < PIPE_SLOTS; ++slot) {
        if (pipes[slot].readers == 0 && pipes[slot].writers == 0) {
            pipes[slot].tail = 0;
            pipes[slot].length = 0;
            pipes[slot].readers = 1;
            pipes[slot].writers = 1;
            pipes[slot].nonblocking = 0;
            return (int16_t)slot;
        }
    }
    return -ENFILE;
}

/**
 * @brief Locate the reference count for one end of a pipe.
 *
 * @param[in] slot Allocated pipe slot.
 * @param[in] direction Read or write endpoint.
 * @return Borrowed pointer into the pipe table.
 */
static uint8_t *refcount(uint8_t slot, enum pipe_direction direction)
{
    return direction == PIPE_WRITE ? &pipes[slot].writers : &pipes[slot].readers;
}

void pipe_hold(uint8_t slot, enum pipe_direction direction)
{
    ++*refcount(slot, direction);
}

void pipe_drop(uint8_t slot, enum pipe_direction direction)
{
    --*refcount(slot, direction);
}

uint8_t pipe_nonblocking(uint8_t slot, enum pipe_direction direction) {
    return (pipes[slot].nonblocking >> direction) & 1u;
}

void pipe_set_nonblocking(uint8_t slot, enum pipe_direction direction, uint16_t enabled) {
    uint8_t mask = 1u << direction;
    pipes[slot].nonblocking &= (uint8_t)~mask;
    if (enabled)
        pipes[slot].nonblocking |= mask;
}

/**
 * @brief Map an offset from the current or next ring lap to a buffer index.
 *
 * @param[in] offset Offset below twice the ring capacity.
 * @return Index below PIPE_BYTES.
 */
static uint16_t wrap(uint16_t offset)
{
    return offset >= PIPE_BYTES ? offset - PIPE_BYTES : offset;
}

/**
 * @brief Return the available bytes, EOF, or a request to wait for the writer.
 *
 * @param[in,out] pipe Pipe ring and endpoint counts.
 * @param[in] io Transfer request and user buffer coordinates.
 * @return Bytes read, zero at EOF, or PIPE_PENDING when a writer can still
 *     supply data.
 */
static int16_t read_pipe(struct pipe *pipe, const struct pipe_io *io)
{
    uint16_t count;
    uint16_t chunk;

    if (pipe->length == 0) {
        return pipe->writers == 0 ? 0 : PIPE_PENDING;
    }
    count = io->count < pipe->length ? io->count : pipe->length;
    chunk = PIPE_BYTES - pipe->tail;
    if (chunk > count) {
        chunk = count;
    }
    exec_copy_to(io->segment, io->offset, pipe->bytes + pipe->tail, chunk);
    if (chunk < count) {
        exec_copy_to(io->segment, io->offset + chunk, pipe->bytes, count - chunk);
    }
    pipe->tail = wrap(pipe->tail + count);
    pipe->length -= count;
    return (int16_t)count;
}

/**
 * @brief Keep writes up to capacity together and remember progress on larger
 * writes.
 *
 * @param[in,out] pipe Pipe ring and endpoint counts.
 * @param[in,out] io Write request with its completed byte count.
 * @return Bytes transferred, -EPIPE with no reader, or PIPE_PENDING if more
 *     space is needed.
 */
static int16_t write_pipe(struct pipe *pipe, struct pipe_io *io)
{
    uint16_t count = io->count - io->done;
    uint16_t available = PIPE_BYTES - pipe->length;
    uint16_t head;
    uint16_t chunk;

    if (pipe->readers == 0) {
        return io->done == 0 ? -EPIPE : (int16_t)io->done;
    }
    if (available == 0 || (io->count <= PIPE_BYTES && count > available)) {
        return PIPE_PENDING;
    }
    if (count > available) {
        count = available;
    }
    head = wrap(pipe->tail + pipe->length);
    chunk = PIPE_BYTES - head;
    if (chunk > count) {
        chunk = count;
    }
    exec_copy_from(pipe->bytes + head, io->segment, io->offset + io->done, chunk);
    if (chunk < count) {
        exec_copy_from(pipe->bytes, io->segment, io->offset + io->done + chunk, count - chunk);
    }
    pipe->length += count;
    io->done += count;
    return io->done == io->count ? (int16_t)io->done : PIPE_PENDING;
}

int16_t pipe_transfer(struct pipe_io *io)
{
    struct pipe *pipe = &pipes[io->slot];

    return io->direction == PIPE_WRITE ? write_pipe(pipe, io) : read_pipe(pipe, io);
}
