/**
 * @file Kernel/arena.c
 * @brief Allocates fixed and movable blocks from conventional memory.
 */

#include "arena.h"

/**
 * @brief First allocatable paragraph above the BIOS, loader and kernel stack.
 */
#define FIRST_SEGMENT 0x2000u
/**
 * @brief Number of 16-byte paragraphs in one KiB.
 */
#define PARAGRAPHS_PER_KIB 64u
/**
 * @brief Conventional memory ceiling below video memory, in KiB.
 */
#define CONVENTIONAL_LIMIT_KIB 640u
/**
 * @brief Paragraphs in a full 64 KiB real-mode segment.
 */
#define MAX_SEGMENT_PARAGRAPHS 4096u

struct arena kernel_arena;

/**
 * @brief Move a block toward lower memory starting at offset zero in both
 * segments.
 *
 * @param[in] destination Destination segment.
 * @param[in] source Source segment.
 * @param[in] paragraphs Number of 16-byte paragraphs to copy.
 */
extern void arena_move_paragraphs(uint16_t destination, uint16_t source,
                                  uint16_t paragraphs);

void arena_init(struct arena *arena, uint16_t conventional_kib)
{
    if (conventional_kib > CONVENTIONAL_LIMIT_KIB) {
        conventional_kib = CONVENTIONAL_LIMIT_KIB;
    }
    arena->end_segment = conventional_kib * PARAGRAPHS_PER_KIB;
    if (arena->end_segment < FIRST_SEGMENT) {
        arena->end_segment = FIRST_SEGMENT;
    }
    arena->block_count = 0;
    arena->last_handle = 0;
}

/**
 * @brief Find the first free run large enough for a block.
 *
 * @param[in] arena Arena with blocks in segment order.
 * @param[in] paragraphs Required contiguous paragraphs.
 * @param[out] insertion Block index at which to insert the allocation.
 * @return Base segment, or zero when no gap fits.
 */
static uint16_t find_gap(const struct arena *arena, uint16_t paragraphs,
                         uint16_t *insertion)
{
    uint16_t segment = FIRST_SEGMENT;
    uint16_t index;

    for (index = 0; index < arena->block_count; ++index) {
        const struct arena_block *block = &arena->blocks[index];
        if (paragraphs <= block->segment - segment) {
            break;
        }
        segment = block->segment + block->paragraphs;
    }
    *insertion = index;
    return paragraphs <= arena->end_segment - segment ? segment : 0;
}

/**
 * @brief Insert a fixed or movable allocation in segment order.
 *
 * @param[in,out] arena Arena under exclusive access.
 * @param[in] paragraphs Size in paragraphs, at most 4096.
 * @param[in] owner Nonzero allocation owner.
 * @param[in] handle Zero for a fixed block, otherwise its new movable handle.
 * @return Base segment, or zero on failure.
 */
static uint16_t allocate(struct arena *arena, uint16_t paragraphs, uint16_t owner,
                         arena_handle handle)
{
    struct arena_block *blocks = arena->blocks;
    uint16_t segment;
    uint16_t index;
    uint16_t move;

    if (paragraphs == 0 || paragraphs > MAX_SEGMENT_PARAGRAPHS ||
        owner == 0 || arena->block_count == ARENA_MAX_BLOCKS) {
        return 0;
    }
    segment = find_gap(arena, paragraphs, &index);
    if (segment == 0 && handle != 0 && paragraphs <= arena_available(arena)) {
        arena_compact(arena);
        segment = find_gap(arena, paragraphs, &index);
    }
    if (segment == 0) {
        return 0;
    }
    for (move = arena->block_count; move > index; --move) {
        blocks[move] = blocks[move - 1];
    }
    blocks[index].segment = segment;
    blocks[index].paragraphs = paragraphs;
    blocks[index].owner = owner;
    blocks[index].locks = 0;
    blocks[index].handle = handle;
    ++arena->block_count;
    return segment;
}

uint16_t arena_alloc(struct arena *arena, uint16_t paragraphs, uint16_t owner)
{
    return allocate(arena, paragraphs, owner, 0);
}

/**
 * @brief Remove one entry and shift later entries down.
 *
 * @param[in,out] arena Arena containing the block.
 * @param[in] block Entry within the arena's live block array.
 */
static void remove_block(struct arena *arena, struct arena_block *block)
{
    const struct arena_block *end = arena->blocks + --arena->block_count;

    while (block < end) {
        *block = block[1];
        ++block;
    }
}

uint16_t arena_release(struct arena *arena, uint16_t segment, uint16_t owner)
{
    struct arena_block *blocks = arena->blocks;
    uint16_t index;

    for (index = 0; index < arena->block_count; ++index) {
        if (blocks[index].segment == segment && blocks[index].owner == owner &&
            blocks[index].handle == 0) {
            remove_block(arena, &blocks[index]);
            return 1;
        }
    }
    return 0;
}

arena_handle arena_alloc_movable(struct arena *arena, uint16_t paragraphs, uint16_t owner)
{
    arena_handle handle;

    if (arena->last_handle == UINT32_MAX) {
        return 0;
    }
    handle = arena->last_handle + 1;
    if (allocate(arena, paragraphs, owner, handle) == 0) {
        return 0;
    }
    arena->last_handle = handle;
    return handle;
}

/**
 * @brief Look up a movable allocation by handle and owner.
 *
 * @param[in] arena Arena to search.
 * @param[in] handle Nonzero movable handle.
 * @param[in] owner Allocation owner.
 * @return Borrowed block entry, or null if no match exists.
 */
static struct arena_block *find_handle(struct arena *arena, arena_handle handle,
                                       uint16_t owner)
{
    uint16_t index;

    if (handle != 0) {
        for (index = 0; index < arena->block_count; ++index) {
            struct arena_block *block = &arena->blocks[index];
            if (block->handle == handle && block->owner == owner) {
                return block;
            }
        }
    }
    return 0;
}

uint16_t arena_lock(struct arena *arena, arena_handle handle, uint16_t owner)
{
    struct arena_block *block = find_handle(arena, handle, owner);

    if (block == 0 || block->locks == UINT16_MAX) {
        return 0;
    }
    ++block->locks;
    return block->segment;
}

uint16_t arena_unlock(struct arena *arena, arena_handle handle, uint16_t owner)
{
    struct arena_block *block = find_handle(arena, handle, owner);

    if (block == 0 || block->locks == 0) {
        return 0;
    }
    --block->locks;
    return 1;
}

uint16_t arena_release_movable(struct arena *arena, arena_handle handle, uint16_t owner)
{
    struct arena_block *block = find_handle(arena, handle, owner);

    if (block == 0 || block->locks != 0) {
        return 0;
    }
    remove_block(arena, block);
    return 1;
}

void arena_compact(struct arena *arena)
{
    uint16_t segment = FIRST_SEGMENT;
    uint16_t index;

    for (index = 0; index < arena->block_count; ++index) {
        struct arena_block *block = &arena->blocks[index];
        if (block->segment != segment && block->handle != 0 && block->locks == 0) {
            arena_move_paragraphs(segment, block->segment, block->paragraphs);
            block->segment = segment;
        }
        segment = block->segment + block->paragraphs;
    }
}

uint16_t arena_available(const struct arena *arena)
{
    uint16_t available = arena->end_segment - FIRST_SEGMENT;
    uint16_t index;

    for (index = 0; index < arena->block_count; ++index) {
        available -= arena->blocks[index].paragraphs;
    }
    return available;
}

uint16_t arena_largest(const struct arena *arena)
{
    uint16_t segment = FIRST_SEGMENT;
    uint16_t largest = 0;
    uint16_t index;

    for (index = 0; index < arena->block_count; ++index) {
        const struct arena_block *block = &arena->blocks[index];
        uint16_t gap = block->segment - segment;
        if (gap > largest) {
            largest = gap;
        }
        segment = block->segment + block->paragraphs;
    }
    if (arena->end_segment - segment > largest) {
        largest = arena->end_segment - segment;
    }
    return largest;
}
