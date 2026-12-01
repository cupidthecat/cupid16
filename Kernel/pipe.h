#ifndef CUPID16_PIPE_H
#define CUPID16_PIPE_H

#include <stdint.h>

#define PIPE_PENDING INT16_MIN

enum pipe_direction { PIPE_READ, PIPE_WRITE };

struct pipe_io {
    uint16_t segment;
    uint16_t offset;
    uint16_t count;
    uint16_t done;
    uint8_t slot;
    uint8_t direction;
};

/** Reserve a pipe with one reference to each end, or return a negative error. */
int16_t pipe_create(void);

/** Keep an endpoint alive through a descriptor copy. */
void pipe_hold(uint8_t slot, enum pipe_direction direction);

/** Drop one reference. The last reference to a direction closes that end. */
void pipe_drop(uint8_t slot, enum pipe_direction direction);

/** Transfer bytes through a validated user buffer, or report PIPE_PENDING. */
int16_t pipe_transfer(struct pipe_io *io);

#endif
