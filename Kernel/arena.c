#include "arena.h"

/* The loader, kernel, stack, and BIOS tables occupy lower addresses. */
#define FIRST_SEGMENT 0x2000u
#define PARAGRAPHS_PER_KIB 64u
#define CONVENTIONAL_LIMIT_KIB 640u
#define MAX_SEGMENT_PARAGRAPHS 4096u

/* Live blocks are sorted by segment. Free space is represented by the gaps. */
struct arena kernel_arena;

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
}

/*
 * SYNOPSIS:    Reserve a contiguous run of fixed paragraphs.
 * PASS:        arena      - initialized arena
 *              paragraphs - count of 16-byte paragraphs, at most 4096
 *              owner      - nonzero owner identifier
 * RETURN:      Base segment, or zero if the request cannot be satisfied.
 * STRATEGY:    Use the first gap that fits. Callers serialize arena operations.
 */
uint16_t arena_alloc(struct arena *arena, uint16_t paragraphs, uint16_t owner)
{
    struct arena_block *blocks = arena->blocks;
    uint16_t segment = FIRST_SEGMENT;
    uint16_t index;
    uint16_t move;

    if (paragraphs == 0 || paragraphs > MAX_SEGMENT_PARAGRAPHS ||
        owner == 0 || arena->block_count == ARENA_MAX_BLOCKS) {
        return 0;
    }
    for (index = 0; index < arena->block_count; ++index) {
        if (paragraphs <= blocks[index].segment - segment) {
            break;
        }
        segment = blocks[index].segment + blocks[index].paragraphs;
    }
    if (paragraphs > arena->end_segment - segment) {
        return 0;
    }
    for (move = arena->block_count; move > index; --move) {
        blocks[move] = blocks[move - 1];
    }
    blocks[index].segment = segment;
    blocks[index].paragraphs = paragraphs;
    blocks[index].owner = owner;
    ++arena->block_count;
    return segment;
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
        if (blocks[index].segment == segment && blocks[index].owner == owner) {
            --arena->block_count;
            for (; index < arena->block_count; ++index) {
                blocks[index] = blocks[index + 1];
            }
            return 1;
        }
    }
    return 0;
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
