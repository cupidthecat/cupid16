#ifndef CUPID16_ARENA_H
#define CUPID16_ARENA_H

#include <stdint.h>

#define ARENA_MAX_BLOCKS 32u

typedef uint32_t arena_handle;

struct arena_block {
    uint16_t segment;
    uint16_t paragraphs;
    uint16_t owner;
    uint16_t locks;
    arena_handle handle;
};

struct arena {
    struct arena_block blocks[ARENA_MAX_BLOCKS];
    uint16_t block_count;
    uint16_t end_segment;
    arena_handle last_handle;
};

extern struct arena kernel_arena;

/* Callers serialize operations on each arena. A lock pins a block's address. */
void arena_init(struct arena *arena, uint16_t conventional_kib);
uint16_t arena_alloc(struct arena *arena, uint16_t paragraphs, uint16_t owner);
uint16_t arena_release(struct arena *arena, uint16_t segment, uint16_t owner);
arena_handle arena_alloc_movable(struct arena *arena, uint16_t paragraphs, uint16_t owner);
uint16_t arena_lock(struct arena *arena, arena_handle handle, uint16_t owner);
uint16_t arena_unlock(struct arena *arena, arena_handle handle, uint16_t owner);
uint16_t arena_release_movable(struct arena *arena, arena_handle handle, uint16_t owner);
void arena_compact(struct arena *arena);
uint16_t arena_available(const struct arena *arena);
uint16_t arena_largest(const struct arena *arena);

#endif
