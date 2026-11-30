#ifndef CUPID16_ARENA_H
#define CUPID16_ARENA_H

#include <stdint.h>

#define ARENA_MAX_BLOCKS 32u

struct arena_block {
    uint16_t segment;
    uint16_t paragraphs;
    uint16_t owner;
};

struct arena {
    struct arena_block blocks[ARENA_MAX_BLOCKS];
    uint16_t block_count;
    uint16_t end_segment;
};

extern struct arena kernel_arena;

void arena_init(struct arena *arena, uint16_t conventional_kib);
uint16_t arena_alloc(struct arena *arena, uint16_t paragraphs, uint16_t owner);
uint16_t arena_release(struct arena *arena, uint16_t segment, uint16_t owner);
uint16_t arena_available(const struct arena *arena);
uint16_t arena_largest(const struct arena *arena);

#endif
