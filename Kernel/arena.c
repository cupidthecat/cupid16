#include "arena.h"

/* The loader, kernel, stack, and BIOS tables occupy lower addresses. */
#define FIRST_SEGMENT 0x2000u
#define PARAGRAPHS_PER_KIB 64u
#define CONVENTIONAL_LIMIT_KIB 640u
#define MAX_SEGMENT_PARAGRAPHS 4096u

/* Live blocks are sorted by segment. Free space is represented by the gaps. */
struct arena kernel_arena;

extern void arena_move_paragraphs(uint16_t destination, uint16_t source,
                                  uint16_t paragraphs);

/*
 * SYNOPSIS:    Set the arena limit from the BIOS conventional-memory report.
 * PASS:        arena            - arena to initialize
 *              conventional_kib - usable memory below the video range
 * STRATEGY:    Reserve everything below the end of the kernel stack segment.
 */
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

/*
 * SYNOPSIS:    Find the first gap large enough for an allocation.
 * RETURN:      Base segment and insertion index, or zero if no gap fits.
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

/*
 * SYNOPSIS:    Insert a block in segment order.
 * STRATEGY:    Retry a fragmented movable request after compacting the arena.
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

/*
 * SYNOPSIS:    Reserve a contiguous run of fixed paragraphs.
 * PASS:        paragraphs - count of 16-byte paragraphs, at most 4096
 *              owner      - nonzero owner identifier
 * RETURN:      Base segment, or zero if the request cannot be satisfied.
 */
uint16_t arena_alloc(struct arena *arena, uint16_t paragraphs, uint16_t owner)
{
    return allocate(arena, paragraphs, owner, 0);
}

static void remove_block(struct arena *arena, struct arena_block *block)
{
    const struct arena_block *end = arena->blocks + --arena->block_count;

    while (block < end) {
        *block = block[1];
        ++block;
    }
}

/*
 * SYNOPSIS:    Release an owned block at its base segment.
 * PASS:        arena   - initialized arena
 *              segment - exact base of the allocation
 *              owner   - identifier supplied during allocation
 * RETURN:      One on release, zero for an invalid base or owner.
 */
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

/*
 * SYNOPSIS:    Reserve movable paragraphs and assign an owned handle.
 * PASS:        paragraphs - count of 16-byte paragraphs, at most 4096
 *              owner      - nonzero owner identifier
 * RETURN:      Handle, or zero if the request cannot be satisfied.
 * STRATEGY:    Issue each handle once per initialized arena.
 */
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

/*
 * SYNOPSIS:    Pin a movable block and get its current address.
 * RETURN:      Base segment, or zero for an invalid handle, wrong owner, or
 *              saturated lock count.
 * STRATEGY:    Keep the address valid until the matching unlock.
 */
uint16_t arena_lock(struct arena *arena, arena_handle handle, uint16_t owner)
{
    struct arena_block *block = find_handle(arena, handle, owner);

    if (block == 0 || block->locks == UINT16_MAX) {
        return 0;
    }
    ++block->locks;
    return block->segment;
}

/*
 * SYNOPSIS:    Drop one lock on a movable block.
 * RETURN:      One if a lock was dropped, zero for an invalid request.
 */
uint16_t arena_unlock(struct arena *arena, arena_handle handle, uint16_t owner)
{
    struct arena_block *block = find_handle(arena, handle, owner);

    if (block == 0 || block->locks == 0) {
        return 0;
    }
    --block->locks;
    return 1;
}

/*
 * SYNOPSIS:    Release an unlocked movable block owned by the caller.
 * RETURN:      One on release, zero if the block is locked or the handle
 *              does not belong to the caller.
 */
uint16_t arena_release_movable(struct arena *arena, arena_handle handle, uint16_t owner)
{
    struct arena_block *block = find_handle(arena, handle, owner);

    if (block == 0 || block->locks != 0) {
        return 0;
    }
    remove_block(arena, block);
    return 1;
}

/*
 * SYNOPSIS:    Pack movable blocks toward the start of the arena.
 * STRATEGY:    Walk in segment order. Fixed and locked blocks mark the
 *              boundaries of each run. Move bytes before changing the handle's
 *              segment. Callers serialize the entire operation.
 */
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

/* RETURN: Paragraphs free across all gaps, whether or not they are adjacent. */
uint16_t arena_available(const struct arena *arena)
{
    uint16_t available = arena->end_segment - FIRST_SEGMENT;
    uint16_t index;

    for (index = 0; index < arena->block_count; ++index) {
        available -= arena->blocks[index].paragraphs;
    }
    return available;
}

/* RETURN: Paragraphs in the largest contiguous gap. */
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
