#include "pipe.h"

#define PIPE_SLOTS 4u
#define PIPE_BYTES 80u
#define ENFILE 23
#define EPIPE 32

struct pipe {
    uint8_t bytes[PIPE_BYTES];
    uint16_t tail, length;
    uint8_t readers, writers;
};

static struct pipe pipes[PIPE_SLOTS];

extern void exec_copy_to(uint16_t segment, uint16_t offset, const void *data, uint16_t count);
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
            return (int16_t)slot;
        }
    }
    return -ENFILE;
}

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

static uint16_t wrap(uint16_t offset)
{
    return offset >= PIPE_BYTES ? offset - PIPE_BYTES : offset;
}

/** Return the available bytes, EOF, or a request to wait for the writer. */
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

/** Keep writes up to capacity together and remember progress on larger writes. */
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
